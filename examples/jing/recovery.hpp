#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace jing {

struct RecoveryFile {
    std::string path;
    bool exists_in_workspace = false;
};

struct RecoveryExportResult {
    std::string artifact;
    std::string instructions;
    std::string restore_script;
};

[[nodiscard]] std::expected<std::vector<RecoveryFile>, std::string>
git_changed_files(const std::filesystem::path &repository,
                  const std::filesystem::path &worktree,
                  const std::string &commit);

[[nodiscard]] std::expected<std::vector<RecoveryFile>, std::string>
snapshot_changed_files(const std::filesystem::path &snapshot,
                       const std::filesystem::path &worktree);

[[nodiscard]] std::expected<void, std::string>
restore_git_files(const std::filesystem::path &repository,
                  const std::filesystem::path &worktree,
                  const std::string &commit,
                  const std::vector<std::string> &paths, bool all);

[[nodiscard]] std::expected<void, std::string>
restore_snapshot_files(const std::filesystem::path &snapshot,
                       const std::filesystem::path &worktree,
                       const std::vector<std::string> &paths, bool all);

[[nodiscard]] std::expected<RecoveryExportResult, std::string>
export_git_bundle(const std::filesystem::path &repository,
                  const std::string &commit,
                  const std::filesystem::path &output_directory);

[[nodiscard]] std::expected<RecoveryExportResult, std::string>
export_snapshot_copy(const std::filesystem::path &snapshot,
                     const std::filesystem::path &output_directory);

} // namespace jing
