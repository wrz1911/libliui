#pragma once

#include <filesystem>
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "qimen/engine/chart_data_factory.h"
#include "qimen/engine/xinpan.h"

namespace qimen_app {

struct StoragePaths {
    std::filesystem::path history;
    std::filesystem::path legacy_history;
    std::filesystem::path export_history;
    std::filesystem::path archive;
    std::filesystem::path settings;
};

struct HistoryEntry {
    std::string title;
    std::string created_at;
    std::string note;
    bool favorite = false;
    qimen::ChartDataOptions options;
    std::optional<qimen::XinPanFillResult> xinpan_fill;
    std::array<std::optional<qimen::XinPanCell>, 9> xinpan_cells{};
};

struct Settings {
    bool dark = false;
    float splitter_ratio = 0.64f;
    std::optional<qimen::ChartDataOptions> chart;
};

struct ArchiveData {
    qimen::ChartDataOptions options;
    std::optional<qimen::XinPanFillResult> xinpan_fill;
    std::array<std::optional<qimen::XinPanCell>, 9> xinpan_cells{};
};

StoragePaths default_paths();

std::vector<HistoryEntry> load_history(const std::filesystem::path &path);
bool save_history(const std::filesystem::path &path,
                  const std::vector<HistoryEntry> &entries);
std::vector<HistoryEntry>
load_history_with_migration(const StoragePaths &paths, bool *migrated = nullptr);

std::optional<Settings> load_settings(const std::filesystem::path &path);
bool save_settings(const std::filesystem::path &path, const Settings &settings);

bool save_archive(const std::filesystem::path &path,
                  const qimen::ChartDataOptions &options);
bool save_archive(const std::filesystem::path &path,
                  const ArchiveData &archive);
std::optional<qimen::ChartDataOptions>
load_archive(const std::filesystem::path &path);
std::optional<ArchiveData>
load_archive_data(const std::filesystem::path &path);

std::string current_timestamp();

} // namespace qimen_app
