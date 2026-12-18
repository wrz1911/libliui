#pragma once

#include <expected>
#include <filesystem>
#include <string>

namespace jing {

struct StorageCapabilities {
    std::string fs_type;
    bool reflink = false;
    bool btrfs_subvolume = false;
    bool snapshot_supported = false;
    std::string snapshot_kind;
};

/*
 * Detect the state directory's filesystem and optional features. All
 * capabilities are probes, not assumptions: an unsupported filesystem simply
 * gets the ordinary SQLite WAL path.
 */
[[nodiscard]] std::expected<StorageCapabilities, std::string>
detect_storage_capabilities(const std::filesystem::path &directory);

[[nodiscard]] bool is_btrfs_subvolume_root(
    const std::filesystem::path &directory);

/*
 * Create a read-only snapshot of the state directory. Only available when
 * snapshot_supported is true; the caller must quiesce writes/checkpoint WAL
 * before calling.
 */
[[nodiscard]] std::expected<void, std::string>
create_storage_snapshot(const std::filesystem::path &source,
                        const std::filesystem::path &destination);

[[nodiscard]] std::expected<void, std::string>
delete_storage_snapshot(const std::filesystem::path &snapshot);

/*
 * Copy a regular file with FICLONE when available, falling back to a normal
 * copy otherwise. Returns true when the reflink path was used.
 */
[[nodiscard]] std::expected<bool, std::string>
copy_file_reflink(const std::filesystem::path &source,
                  const std::filesystem::path &destination);

} // namespace jing
