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
        settings.dark = root.value("dark", true);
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
    nlohmann::json root;
    root["version"] = 1;
    root["options"] = options_to_json(options);
    return write_json(path, root);
}

std::optional<qimen::ChartDataOptions>
load_archive(const std::filesystem::path &path) {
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
        return options_from_json(root["options"]);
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
