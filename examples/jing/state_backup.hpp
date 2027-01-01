#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <nlohmann/json.hpp>

namespace jing {
class SessionStore;

struct StateBackupResult {
    std::string path;
    bool reconciled = false;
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

// R12（DB-10 对账）：读取备份目录 manifest.json，与实际 SQLite 库 integrity_check、
// PRAGMA user_version、各业务表行数及 blobs 文件计数/总字节/摘要逐项对账。
[[nodiscard]] nlohmann::json reconcile_state_backup(
    const std::filesystem::path &backup_dir);

} // namespace jing
