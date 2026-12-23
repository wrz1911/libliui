#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace jing {

struct ProcessResult {
    int exit_code = -1;
    std::string output;
};

[[nodiscard]] std::expected<ProcessResult, std::string>
run_process(const std::vector<std::string> &arguments,
            std::chrono::milliseconds timeout = {});

[[nodiscard]] bool path_is_within(
    const std::filesystem::path &root,
    const std::filesystem::path &candidate);

struct GitBackupResult {
    std::string commit;
    bool changed = false;
};

/*
 * Creates a commit in an external bare Git directory using the source
 * directory as its work tree. The repository must not be inside the source;
 * the source's own .git directory is not part of the backup.
 */
[[nodiscard]] std::expected<GitBackupResult, std::string>
create_git_backup(const std::filesystem::path &source,
                  const std::filesystem::path &repository,
                  const std::string &message);

} // namespace jing
