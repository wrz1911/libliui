#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace jing {

class SessionStore;

struct BackupAgentConfig {
    std::filesystem::path backup_source;
    std::filesystem::path git_repository;
    std::filesystem::path snapshot_root;
    std::filesystem::path state_backup_directory;
    std::string helper_path;
    std::string helper_error;
    std::string pkexec_path;
};

[[nodiscard]] std::string
backup_status_json(const SessionStore &store,
                   const BackupAgentConfig &config,
                   std::size_t limit = 50);

[[nodiscard]] std::string
backup_inspect_json(const SessionStore &store,
                    const BackupAgentConfig &config,
                    std::uint64_t backup_id,
                    std::string_view path,
                    std::size_t max_bytes = 65536);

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
                    std::string_view call_id = {});

[[nodiscard]] std::string
backup_run_json(SessionStore &store,
                const BackupAgentConfig &config,
                std::string_view kind,
                std::string_view call_id = {});

[[nodiscard]] std::string
backup_verify_json(SessionStore &store,
                   const BackupAgentConfig &config,
                   std::uint64_t backup_id);

} // namespace jing
