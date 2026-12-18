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

} // namespace jing
