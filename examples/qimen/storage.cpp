#include "storage.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>

#include <nlohmann/json.hpp>

namespace qimen_app {

namespace {

std::filesystem::path env_path(const char *name,
                               const std::filesystem::path &fallback) {
    const char *value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return fallback;
    }
    return std::filesystem::path(value);
}

bool write_json(const std::filesystem::path &path,
                const nlohmann::json &document) {
    std::error_code error;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), error);
        if (error) {
            return false;
        }
    }
    const std::filesystem::path temporary =
        path.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            return false;
        }
        output << document.dump(2, ' ', false);
        if (!output) {
            return false;
        }
    }
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        return false;
    }
    return true;
}

nlohmann::json options_to_json(const qimen::ChartDataOptions &options) {
    nlohmann::json result;
    result["panType"] = qimen::pan_type_value(options.pan_type);
    result["year"] = options.time.year;
    result["month"] = options.time.month;
    result["day"] = options.time.day;
    result["hour"] = options.time.hour;
    result["minute"] = options.time.minute;
    result["second"] = options.time.second;
    result["customJu"] = options.custom_ju;
    if (options.custom_ju_yinyang) {
        result["customJuYinYang"] = *options.custom_ju_yinyang;
    } else {
        result["customJuYinYang"] = nullptr;
    }
    result["nowYear"] = options.now_year;
    result["degree"] = options.degree;
    result["shanxiangVariant"] = options.shanxiang_variant;
    result["shanxiangYear"] = options.shanxiang_year;
    result["guiRen"] = options.gui_ren;
    result["shiKe"] = options.shi_ke;
    result["ziJu"] = options.zi_ju;
    result["jinkouJiangMode"] = options.jinkou_jiang_mode;
    if (options.yong_shen) {
        result["yongShen"] = *options.yong_shen;
    } else {
        result["yongShen"] = nullptr;
    }
    if (options.nian_ming) {
        result["nianMing"] = *options.nian_ming;
    } else {
        result["nianMing"] = nullptr;
    }
    result["gender"] = options.gender;
    if (options.name) {
        result["name"] = *options.name;
    } else {
        result["name"] = nullptr;
    }
    if (options.mingli_time) {
        result["mingliTime"] = {
            {"year", options.mingli_time->year},
            {"month", options.mingli_time->month},
            {"day", options.mingli_time->day},
            {"hour", options.mingli_time->hour},
            {"minute", options.mingli_time->minute},
            {"second", options.mingli_time->second},
        };
    } else {
        result["mingliTime"] = nullptr;
    }
    return result;
}

nlohmann::json xinpan_cell_to_json(const qimen::XinPanCell &cell) {
    return nlohmann::json{
        {"deity", cell.deity},
        {"heavenStem", cell.heaven_stem},
        {"heavenStem2", cell.heaven_stem2},
        {"earthStem", cell.earth_stem},
        {"earthStem2", cell.earth_stem2},
        {"star", cell.star},
        {"gate", cell.gate},
    };
}

std::optional<qimen::XinPanCell>
xinpan_cell_from_json(const nlohmann::json &value) {
    if (!value.is_object()) {
        return std::nullopt;
    }
    qimen::XinPanCell cell;
    cell.deity = value.value("deity", "");
    cell.heaven_stem = value.value("heavenStem", "");
    cell.heaven_stem2 = value.value("heavenStem2", "");
    cell.earth_stem = value.value("earthStem", "");
    cell.earth_stem2 = value.value("earthStem2", "");
    cell.star = value.value("star", "");
    cell.gate = value.value("gate", "");
    return cell;
}

nlohmann::json xinpan_fill_to_json(const qimen::XinPanFillResult &fill) {
    nlohmann::json cells = nlohmann::json::array();
    nlohmann::json an_gan = nlohmann::json::array();
    for (const auto &cell : fill.cells) {
        cells.push_back(xinpan_cell_to_json(cell));
    }
    for (const auto &stem : fill.an_gan) {
        an_gan.push_back(stem);
    }
    return nlohmann::json{{"juGong", fill.ju_gong},
                          {"cells", std::move(cells)},
                          {"anGan", std::move(an_gan)}};
}

std::optional<qimen::XinPanFillResult>
xinpan_fill_from_json(const nlohmann::json &value) {
    if (!value.is_object() || !value.contains("cells") ||
        !value["cells"].is_array() || !value.contains("anGan") ||
        !value["anGan"].is_array() || value["cells"].size() != 9 ||
        value["anGan"].size() != 9) {
        return std::nullopt;
    }
    qimen::XinPanFillResult fill;
    fill.ju_gong = value.value("juGong", 0);
    if (fill.ju_gong < 0 || fill.ju_gong > 9) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < 9; ++i) {
        const auto cell = xinpan_cell_from_json(value["cells"][i]);
        if (!cell || !value["anGan"][i].is_string()) {
            return std::nullopt;
        }
        fill.cells[i] = *cell;
        fill.an_gan[i] = value["anGan"][i].get<std::string>();
    }
    return fill;
}

nlohmann::json
xinpan_cells_to_json(const std::array<std::optional<qimen::XinPanCell>, 9>
                         &cells) {
    nlohmann::json array = nlohmann::json::array();
    for (const auto &cell : cells) {
        array.push_back(cell ? xinpan_cell_to_json(*cell)
                             : nlohmann::json(nullptr));
    }
    return array;
}

bool xinpan_cells_from_json(
    const nlohmann::json &value,
    std::array<std::optional<qimen::XinPanCell>, 9> &cells) {
    if (!value.is_array() || value.size() != 9) {
        return false;
    }
    for (std::size_t i = 0; i < 9; ++i) {
        if (value[i].is_null()) {
            continue;
        }
        const auto cell = xinpan_cell_from_json(value[i]);
        if (!cell) {
            return false;
        }
        cells[i] = *cell;
    }
    return true;
}

std::optional<qimen::ChartDataOptions>
options_from_json(const nlohmann::json &object) {
    if (!object.is_object()) {
        return std::nullopt;
    }
    qimen::ChartDataOptions options;
    const int pan = object.value("panType", 1);
    if (pan < 1 || pan > 6) {
        return std::nullopt;
    }
    options.pan_type = qimen::pan_type_from_value(pan);
    options.time.year = object.value("year", 2000);
    options.time.month = object.value("month", 1);
    options.time.day = object.value("day", 1);
    options.time.hour = object.value("hour", 0);
    options.time.minute = object.value("minute", 0);
    options.time.second = object.value("second", 0);
    options.custom_ju = object.value("customJu", 0);
    if (options.custom_ju < 0 || options.custom_ju > 9) {
        return std::nullopt;
    }
    if (object.contains("customJuYinYang") &&
        object["customJuYinYang"].is_string()) {
        options.custom_ju_yinyang =
            object["customJuYinYang"].get<std::string>();
    }
    options.now_year = object.value("nowYear", 2026);
    options.degree = object.value("degree", options.degree);
    options.shanxiang_variant =
        object.value("shanxiangVariant", options.shanxiang_variant);
    options.shanxiang_year =
        object.value("shanxiangYear", options.shanxiang_year);
    options.gui_ren = object.value("guiRen", options.gui_ren);
    options.shi_ke = object.value("shiKe", options.shi_ke);
    options.zi_ju = object.value("ziJu", options.zi_ju);
    options.jinkou_jiang_mode =
        object.value("jinkouJiangMode", options.jinkou_jiang_mode);
    if (options.degree < 0 || options.degree > 359 ||
        options.shanxiang_variant < 0 ||
        options.shanxiang_variant > 12 ||
        options.shanxiang_year < 1900 ||
        options.shanxiang_year > 2200 ||
        options.jinkou_jiang_mode < 0 ||
        options.jinkou_jiang_mode > 1) {
        return std::nullopt;
    }
    if (object.contains("yongShen")) {
        if (object["yongShen"].is_string()) {
            options.yong_shen =
                object["yongShen"].get<std::string>();
        } else {
            options.yong_shen.reset();
        }
    }
    if (object.contains("nianMing")) {
        if (object["nianMing"].is_string()) {
            options.nian_ming =
                object["nianMing"].get<std::string>();
        } else {
            options.nian_ming.reset();
        }
    }
    options.gender = object.value("gender", options.gender);
    if (object.contains("name")) {
        if (object["name"].is_string()) {
            options.name = object["name"].get<std::string>();
        } else {
            options.name.reset();
        }
    }
    if (object.contains("mingliTime") &&
        object["mingliTime"].is_object()) {
        const auto &time = object["mingliTime"];
        qimen::CivilTime value{
            time.value("year", 2000),
            time.value("month", 1),
            time.value("day", 1),
            time.value("hour", 0),
            time.value("minute", 0),
            time.value("second", 0),
        };
        const std::chrono::year_month_day date{
            std::chrono::year{value.year},
            std::chrono::month{static_cast<unsigned>(value.month)},
            std::chrono::day{static_cast<unsigned>(value.day)}};
        if (value.year < 1900 || value.year > 2200 ||
            value.month < 1 || value.month > 12 ||
            value.day < 1 || value.day > 31 ||
            value.hour < 0 || value.hour > 23 ||
            value.minute < 0 || value.minute > 59 ||
            value.second < 0 || value.second > 59 || !date.ok()) {
            return std::nullopt;
        }
        options.mingli_time = value;
    } else if (object.contains("mingliTime")) {
        options.mingli_time.reset();
    }
    return options;
}

} // namespace

StoragePaths default_paths() {
    const std::filesystem::path home =
        std::filesystem::path(std::getenv("HOME") ? std::getenv("HOME") : "");
    const std::filesystem::path data =
        env_path("XDG_DATA_HOME", home / ".local" / "share");
    const std::filesystem::path config =
        env_path("XDG_CONFIG_HOME", home / ".config");
    return StoragePaths{
        data / "libliui-qimen" / "history.json",
        data / "DiTianTai" / "YinPanQiMen" / "history.json",
        data / "libliui-qimen" / "qimen-history.json",
        data / "libliui-qimen" / "chart.json",
        config / "libliui-qimen" / "settings.json"};
}

std::vector<HistoryEntry> load_history(const std::filesystem::path &path) {
    std::vector<HistoryEntry> result;
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return result;
    }
    try {
        nlohmann::json root;
        input >> root;
        if (!root.is_object() || root.value("version", 0) != 1 ||
            !root.contains("entries") || !root["entries"].is_array()) {
            return result;
        }
        for (const auto &value : root["entries"]) {
            if (!value.is_object()) {
                continue;
            }
            const auto options = options_from_json(value);
            if (!options) {
                continue;
            }
            HistoryEntry entry;
            entry.title = value.value("title", "");
            entry.created_at = value.value("createdAt", "");
            entry.note = value.value("note", "");
            entry.favorite = value.value("favorite", false);
            entry.options = *options;
            if (value.contains("xinpanFill") &&
                !value["xinpanFill"].is_null()) {
                const auto &fill_value = value["xinpanFill"];
                if (!fill_value.is_object() ||
                    !fill_value.contains("cells") ||
                    !fill_value["cells"].is_array() ||
                    !fill_value.contains("anGan") ||
                    !fill_value["anGan"].is_array() ||
                    fill_value["cells"].size() != 9 ||
                    fill_value["anGan"].size() != 9) {
                    continue;
                }
                qimen::XinPanFillResult fill;
                fill.ju_gong = fill_value.value("juGong", 0);
                if (fill.ju_gong < 0 || fill.ju_gong > 9) {
                    continue;
                }
                bool fill_ok = true;
                for (std::size_t i = 0; i < 9; ++i) {
                    const auto cell =
                        xinpan_cell_from_json(fill_value["cells"][i]);
                    if (!cell) {
                        fill_ok = false;
                        break;
                    }
                    fill.cells[i] = *cell;
                    if (!fill_value["anGan"][i].is_string()) {
                        fill_ok = false;
                        break;
                    }
                    fill.an_gan[i] =
                        fill_value["anGan"][i].get<std::string>();
                }
                if (!fill_ok) {
                    continue;
                }
                entry.xinpan_fill = std::move(fill);
            }
            if (value.contains("xinpanCells") &&
                !value["xinpanCells"].is_null()) {
                const auto &cells_value = value["xinpanCells"];
                if (!cells_value.is_array() ||
                    cells_value.size() != 9) {
                    continue;
                }
                bool cells_ok = true;
                for (std::size_t i = 0; i < 9; ++i) {
                    if (cells_value[i].is_null()) {
                        continue;
                    }
                    const auto cell = xinpan_cell_from_json(
                        cells_value[i]);
                    if (!cell) {
                        cells_ok = false;
                        break;
                    }
                    entry.xinpan_cells[i] = *cell;
                }
                if (!cells_ok) {
                    continue;
                }
            }
            result.push_back(std::move(entry));
            if (result.size() >= 50) {
                break;
            }
        }
    } catch (const std::exception &) {
        return {};
    }
    return result;
}

bool save_history(const std::filesystem::path &path,
                  const std::vector<HistoryEntry> &entries) {
    nlohmann::json root;
    root["version"] = 1;
    root["entries"] = nlohmann::json::array();
    const std::size_t begin =
        entries.size() > 50 ? entries.size() - 50 : 0;
    for (std::size_t i = begin; i < entries.size(); ++i) {
        const HistoryEntry &entry = entries[i];
        nlohmann::json value = options_to_json(entry.options);
        value["version"] = 1;
        value["title"] = entry.title;
        value["createdAt"] = entry.created_at;
        value["note"] = entry.note;
        value["favorite"] = entry.favorite;
        if (entry.xinpan_fill && entry.xinpan_fill->error.empty()) {
            nlohmann::json cells = nlohmann::json::array();
            nlohmann::json an_gan = nlohmann::json::array();
            for (const auto &cell : entry.xinpan_fill->cells) {
                cells.push_back(xinpan_cell_to_json(cell));
            }
            for (const auto &stem : entry.xinpan_fill->an_gan) {
                an_gan.push_back(stem);
            }
            value["xinpanFill"] = {
                {"juGong", entry.xinpan_fill->ju_gong},
                {"cells", std::move(cells)},
                {"anGan", std::move(an_gan)},
            };
        }
        bool has_cells = false;
        for (const auto &cell : entry.xinpan_cells) {
            has_cells = has_cells || cell.has_value();
        }
        if (has_cells) {
            nlohmann::json cells = nlohmann::json::array();
            for (const auto &cell : entry.xinpan_cells) {
                cells.push_back(cell ? xinpan_cell_to_json(*cell)
                                     : nlohmann::json(nullptr));
            }
            value["xinpanCells"] = std::move(cells);
        }
        root["entries"].push_back(std::move(value));
    }
    return write_json(path, root);
}

std::vector<HistoryEntry>
load_history_with_migration(const StoragePaths &paths, bool *migrated) {
    if (migrated != nullptr) {
        *migrated = false;
    }
    std::vector<HistoryEntry> entries = load_history(paths.history);
    if (!entries.empty()) {
        return entries;
    }
    std::vector<HistoryEntry> legacy = load_history(paths.legacy_history);
    if (legacy.empty()) {
        return entries;
    }
    if (save_history(paths.history, legacy) && migrated != nullptr) {
        *migrated = true;
    }
    return legacy;
}

std::optional<Settings> load_settings(const std::filesystem::path &path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    try {
        nlohmann::json root;
        input >> root;
        if (!root.is_object() || root.value("version", 0) != 1) {
            return std::nullopt;
        }
        Settings settings;
        settings.dark = root.value("dark", false);
        settings.splitter_ratio = root.value("splitterRatio", 0.64f);
        if (root.contains("chart") && root["chart"].is_object()) {
            const auto chart = options_from_json(root["chart"]);
            if (!chart) {
                return std::nullopt;
            }
            settings.chart = *chart;
        }
        if (!(settings.splitter_ratio >= 0.0f &&
              settings.splitter_ratio <= 1.0f)) {
            return std::nullopt;
        }
        return settings;
    } catch (const std::exception &) {
        return std::nullopt;
    }
}

bool save_settings(const std::filesystem::path &path, const Settings &settings) {
    if (!(settings.splitter_ratio >= 0.0f &&
          settings.splitter_ratio <= 1.0f)) {
        return false;
    }
    nlohmann::json root;
    root["version"] = 1;
    root["dark"] = settings.dark;
    root["splitterRatio"] = settings.splitter_ratio;
    if (settings.chart) {
        root["chart"] = options_to_json(*settings.chart);
    } else {
        root["chart"] = nullptr;
    }
    return write_json(path, root);
}

bool save_archive(const std::filesystem::path &path,
                  const qimen::ChartDataOptions &options) {
    ArchiveData archive;
    archive.options = options;
    return save_archive(path, archive);
}

bool save_archive(const std::filesystem::path &path,
                  const ArchiveData &archive) {
    nlohmann::json root;
    root["version"] = 1;
    root["options"] = options_to_json(archive.options);
    if (archive.xinpan_fill && archive.xinpan_fill->error.empty()) {
        root["xinpanFill"] = xinpan_fill_to_json(*archive.xinpan_fill);
    }
    bool has_cells = false;
    for (const auto &cell : archive.xinpan_cells) {
        has_cells = has_cells || cell.has_value();
    }
    if (has_cells) {
        root["xinpanCells"] =
            xinpan_cells_to_json(archive.xinpan_cells);
    }
    return write_json(path, root);
}

std::optional<qimen::ChartDataOptions>
load_archive(const std::filesystem::path &path) {
    const auto archive = load_archive_data(path);
    if (!archive) {
        return std::nullopt;
    }
    return archive->options;
}

std::optional<ArchiveData>
load_archive_data(const std::filesystem::path &path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    try {
        nlohmann::json root;
        input >> root;
        if (!root.is_object() || root.value("version", 0) != 1 ||
            !root.contains("options")) {
            return std::nullopt;
        }
        const auto options = options_from_json(root["options"]);
        if (!options) {
            return std::nullopt;
        }
        ArchiveData archive;
        archive.options = *options;
        if (root.contains("xinpanFill") &&
            !root["xinpanFill"].is_null()) {
            const auto fill =
                xinpan_fill_from_json(root["xinpanFill"]);
            if (!fill) {
                return std::nullopt;
            }
            archive.xinpan_fill = *fill;
        }
        if (root.contains("xinpanCells") &&
            !root["xinpanCells"].is_null()) {
            if (!xinpan_cells_from_json(root["xinpanCells"],
                                        archive.xinpan_cells)) {
                return std::nullopt;
            }
        }
        return archive;
    } catch (const std::exception &) {
        return std::nullopt;
    }
}

std::string current_timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    localtime_r(&time, &local);
    std::ostringstream output;
    output << std::put_time(&local, "%Y-%m-%d %H:%M:%S");
    return output.str();
}

} // namespace qimen_app
