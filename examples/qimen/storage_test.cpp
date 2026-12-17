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

    bool ok = qimen_app::save_history(history_path, {entry});
    const auto loaded = qimen_app::load_history(history_path);
    ok = ok && loaded.size() == 1 && loaded[0].title == "test" &&
         loaded[0].options.pan_type == qimen::PanType::Ke &&
         loaded[0].options.custom_ju == 3 &&
         loaded[0].options.custom_ju_yinyang == "阴" &&
         loaded[0].favorite && loaded[0].note == "note";

    const auto settings_path = directory / "settings.json";
    ok = ok &&
         qimen_app::save_settings(settings_path,
                                  qimen_app::Settings{false, 0.42f});
    const auto settings = qimen_app::load_settings(settings_path);
    ok = ok && settings && !settings->dark &&
         std::fabs(settings->splitter_ratio - 0.42f) < 0.001f;
    std::filesystem::remove_all(directory);
    std::printf("%s\n", ok ? "storage ok" : "storage FAIL");
    return ok ? 0 : 1;
}
