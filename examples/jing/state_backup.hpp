#pragma once

#include <expected>
#include <filesystem>
#include <string>

namespace jing {
class SessionStore;

struct StateBackupResult {
    std::string path;
};

/*
 * Create a selective backup of Jing's own state: a consistent online copy
 * of jing.sqlite3 plus blobs/ and tools/. Credentials, exports and unknown
 * state files are deliberately excluded.
 */
[[nodiscard]] std::expected<StateBackupResult, std::string>
create_state_backup(const std::filesystem::path &state_root,
                    const std::filesystem::path &destination_root,
                    SessionStore *store_guard = nullptr);

} // namespace jing
