#include <cmath>
#include <cstdio>
#include <filesystem>

#include "storage.hpp"

int main() {
    const auto directory =
        std::filesystem::temp_directory_path() /
        "libliui-qimen-storage-test";
    std::filesystem::remove_all(directory);
    const auto history_path = directory / "history.json";
    qimen_app::HistoryEntry entry;
    entry.title = "test";
    entry.created_at = "2026-12-17 14:00:00";
    entry.favorite = true;
    entry.note = "note";
    entry.options.time = qimen::CivilTime{
        .year = 2026, .month = 9, .day = 23, .hour = 0, .minute = 6,
        .second = 0};
    entry.options.pan_type = qimen::PanType::Ke;
    entry.options.custom_ju = 3;
    entry.options.custom_ju_yinyang = "阴";
    entry.options.gender = "坤造";
    entry.options.name = "测试";
    entry.options.mingli_time = qimen::CivilTime{
        .year = 1990, .month = 6, .day = 15, .hour = 8, .minute = 30,
        .second = 0};
    entry.options.degree = 45;
    entry.options.shanxiang_variant = 2;
    entry.options.shanxiang_year = 2027;
    entry.options.yong_shen = "甲";
    entry.options.gui_ren = "阳贵";
    entry.options.shi_ke = "刻家";
    entry.options.zi_ju = "阴3";
    entry.options.jinkou_jiang_mode = 0;
    entry.options.nian_ming = "乙丑";
    qimen::XinPanCell xinpan_cell;
    xinpan_cell.deity = "符";
    xinpan_cell.star = "心";
    xinpan_cell.gate = "开";
    xinpan_cell.heaven_stem = "戊";
    xinpan_cell.earth_stem = "己";
    entry.xinpan_cells[0] = xinpan_cell;
    qimen::XinPanFillResult fill;
    fill.ju_gong = 3;
    fill.cells[0] = xinpan_cell;
    fill.an_gan[0] = "戊";
    entry.xinpan_fill = fill;

    bool ok = qimen_app::save_history(history_path, {entry});
    const auto loaded = qimen_app::load_history(history_path);
    ok = ok && loaded.size() == 1 && loaded[0].title == "test" &&
         loaded[0].options.pan_type == qimen::PanType::Ke &&
         loaded[0].options.custom_ju == 3 &&
         loaded[0].options.custom_ju_yinyang == "阴" &&
         loaded[0].options.gender == "坤造" &&
         loaded[0].options.name == "测试" &&
         loaded[0].options.mingli_time &&
         loaded[0].options.mingli_time->year == 1990 &&
         loaded[0].options.degree == 45 &&
         loaded[0].options.shanxiang_variant == 2 &&
         loaded[0].options.shanxiang_year == 2027 &&
         loaded[0].options.yong_shen == "甲" &&
         loaded[0].options.gui_ren == "阳贵" &&
         loaded[0].options.shi_ke == "刻家" &&
         loaded[0].options.zi_ju == "阴3" &&
         loaded[0].options.jinkou_jiang_mode == 0 &&
         loaded[0].options.nian_ming == "乙丑" &&
         loaded[0].xinpan_fill &&
         loaded[0].xinpan_fill->ju_gong == 3 &&
         loaded[0].xinpan_cells[0] &&
         loaded[0].xinpan_cells[0]->gate == "开" &&
         loaded[0].favorite && loaded[0].note == "note";

    const auto settings_path = directory / "settings.json";
    ok = ok &&
         qimen_app::save_settings(settings_path,
                                  qimen_app::Settings{false, 0.42f,
                                                      entry.options});
    const auto settings = qimen_app::load_settings(settings_path);
    ok = ok && settings && !settings->dark &&
         std::fabs(settings->splitter_ratio - 0.42f) < 0.001f &&
         settings->chart &&
         settings->chart->pan_type == qimen::PanType::Ke &&
         settings->chart->custom_ju == 3 &&
         settings->chart->custom_ju_yinyang == "阴" &&
         settings->chart->name == "测试" &&
         settings->chart->degree == 45 &&
         settings->chart->gui_ren == "阳贵" &&
         settings->chart->mingli_time;

    const auto archive_path = directory / "chart.json";
    ok = ok && qimen_app::save_archive(archive_path, entry.options);
    const auto archive = qimen_app::load_archive(archive_path);
    ok = ok && archive && archive->pan_type == qimen::PanType::Ke &&
         archive->custom_ju == 3 && archive->custom_ju_yinyang == "阴" &&
         archive->time.year == 2026 &&
         archive->gender == "坤造" && archive->name == "测试" &&
         archive->degree == 45 && archive->shi_ke == "刻家" &&
         archive->mingli_time;
    qimen_app::ArchiveData archive_data;
    archive_data.options = entry.options;
    archive_data.xinpan_fill = entry.xinpan_fill;
    archive_data.xinpan_cells = entry.xinpan_cells;
    ok = ok && qimen_app::save_archive(archive_path, archive_data);
    const auto loaded_archive = qimen_app::load_archive_data(archive_path);
    ok = ok && loaded_archive && loaded_archive->options.degree == 45 &&
         loaded_archive->xinpan_fill &&
         loaded_archive->xinpan_fill->ju_gong == 3 &&
         loaded_archive->xinpan_cells[0] &&
         loaded_archive->xinpan_cells[0]->star == "心";

    const qimen_app::StoragePaths migration_paths{
        directory / "migrated" / "history.json",
        directory / "legacy-history.json",
        directory / "export-history.json",
        directory / "archive.json",
        directory / "settings.json"};
    ok = ok &&
         qimen_app::save_history(migration_paths.legacy_history, {entry});
    bool migrated = false;
    const auto imported =
        qimen_app::load_history_with_migration(migration_paths, &migrated);
    ok = ok && migrated && imported.size() == 1 &&
         qimen_app::load_history(migration_paths.history).size() == 1;
    std::filesystem::remove_all(directory);
    std::printf("%s\n", ok ? "storage ok" : "storage FAIL");
    return ok ? 0 : 1;
}
