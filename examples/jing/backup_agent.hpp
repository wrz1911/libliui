#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace jing {
// 内部公开包装：判断工具调用是否属于变更类（用于 before_tool checkpoint 合并过滤）。
bool is_mutating_tool_for_checkpoint(std::string_view tool, std::string_view arguments);


class SessionStore;

struct BackupAgentConfig {
    std::filesystem::path backup_source;
    std::filesystem::path git_repository;
    std::filesystem::path snapshot_root;
    std::filesystem::path state_backup_directory;
    std::string helper_path;
    std::string helper_error;
    std::string pkexec_path;
    bool helper_service = false;
};

struct HelperProcessResult {
    int exit_code = -1;
    std::string output;
};

/*
 * Run one whitelisted helper operation. With helper_service enabled the
 * call first uses the root helper daemon (if reachable), starting it via
 * Polkit/systemd-run once; otherwise it falls back to per-call pkexec.
 * A daemon authorization lasts kBackupHelperAuthCacheSeconds.
 */
[[nodiscard]] std::expected<HelperProcessResult, std::string>
run_backup_helper(const BackupAgentConfig &config,
                  const std::vector<std::string> &arguments);

[[nodiscard]] std::expected<void, std::string>
shutdown_backup_helper();

/*
 * Apply time-bucket retention to recorded state backups. The newest
 * state backup is always kept. Directories are removed only after their
 * path is verified as a jing-state-* directory; the backup record is marked
 * deleted only after successful removal. Respects the
 * state_retention_enabled app setting (default on).
 */
[[nodiscard]] std::string
prune_state_backups_json(SessionStore &store, bool dry_run = false,
                         std::time_t now = 0);

struct JobObserver {
    std::function<void(std::string_view stage, int percent)> progress;
    std::function<bool()> cancelled;
};

[[nodiscard]] std::string
backup_status_json(const SessionStore &store,
                   const BackupAgentConfig &config,
                   std::size_t limit = 50);

[[nodiscard]] std::string
backup_search_json(const SessionStore &store,
                   std::string_view query,
                   std::string_view kind,
                   std::uint64_t before_id,
                   std::size_t limit = 50);

[[nodiscard]] std::string
backup_inspect_json(const SessionStore &store,
                    const BackupAgentConfig &config,
                    std::uint64_t backup_id,
                    std::string_view path,
                    std::size_t max_bytes = 65536);

[[nodiscard]] std::string
backup_compare_json(const SessionStore &store,
                    const BackupAgentConfig &config,
                    std::uint64_t backup_id_a,
                    std::uint64_t backup_id_b,
                    std::size_t limit = 200);

[[nodiscard]] std::string
recovery_preview_json(const SessionStore &store,
                      const BackupAgentConfig &config,
                      std::uint64_t backup_id,
                      std::size_t limit = 200);

[[nodiscard]] std::string
recovery_apply_json(SessionStore &store,
                    const BackupAgentConfig &config,
                    std::uint64_t backup_id,
                    const std::vector<std::string> &paths, bool all,
                    std::string_view call_id = {},
                    JobObserver *observer = nullptr);

[[nodiscard]] std::string
backup_run_json(SessionStore &store,
                const BackupAgentConfig &config,
                std::string_view kind,
                std::string_view call_id = {},
                JobObserver *observer = nullptr);

[[nodiscard]] std::string
backup_verify_json(SessionStore &store,
                   const BackupAgentConfig &config,
                   std::uint64_t backup_id,
                   JobObserver *observer = nullptr);

/*
 * Restore one backup into a temporary directory, verify it there, and
 * remove the temporary copy. Never modifies the live workspace.
 */
[[nodiscard]] std::string
backup_drill_json(SessionStore &store,
                  const BackupAgentConfig &config,
                  std::uint64_t backup_id,
                  JobObserver *observer = nullptr);

/*
 * Create a pre-operation Git checkpoint for potentially mutating Agent
 * tools and link it to the operation call_id with role=checkpoint.
 * Read-only tools are skipped. Returns JSON describing what happened.
 */
[[nodiscard]] std::string
operation_checkpoint_json(SessionStore &store,
                          const BackupAgentConfig &config,
                          std::string_view tool,
                          std::string_view arguments,
                          std::string_view call_id);

/*
 * Best-effort guards that keep Agent writes/shell commands away from
 * backup repositories, snapshot roots and state backup directories.
 */
[[nodiscard]] std::string
backup_guard_write_path(const BackupAgentConfig &config,
                        std::string_view path);

[[nodiscard]] std::string
backup_guard_shell_command(const BackupAgentConfig &config,
                           std::string_view command);

} // namespace jing
