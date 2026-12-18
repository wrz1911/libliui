#include "recovery.hpp"

#include "backup.hpp"

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>

namespace jing {
namespace {

bool safe_relative_path(std::string_view path) {
    if (path.empty() || path.front() == '/' ||
        path.find('\0') != std::string_view::npos) {
        return false;
    }
    for (const auto &component :
         std::filesystem::path(path)) {
        if (component == "..") {
            return false;
        }
    }
    return true;
}

bool exists_in_workspace(const std::filesystem::path &worktree,
                         std::string_view path) {
    std::error_code error;
    return std::filesystem::exists(worktree / std::filesystem::path(path),
                                   error) &&
           !error;
}

std::vector<RecoveryFile>
make_file_list(const std::filesystem::path &worktree,
               std::vector<std::string> paths) {
    std::sort(paths.begin(), paths.end());
    std::vector<RecoveryFile> files;
    files.reserve(paths.size());
    for (std::string &path : paths) {
        if (!safe_relative_path(path)) {
            continue;
        }
        const bool exists =
            exists_in_workspace(worktree, path);
        files.push_back(RecoveryFile{std::move(path), exists});
    }
    return files;
}

std::expected<std::vector<std::string>, std::string>
split_nul_list(const std::string &output) {
    std::vector<std::string> items;
    std::size_t begin = 0;
    while (begin < output.size()) {
        const std::size_t end = output.find('\0', begin);
        if (end == std::string::npos) {
            break;
        }
        if (end > begin) {
            items.emplace_back(output.substr(begin, end - begin));
        }
        begin = end + 1;
    }
    return items;
}

std::string process_failure(std::string_view operation,
                            const ProcessResult &result) {
    std::string message(operation);
    if (!result.output.empty()) {
        message += ": ";
        message += result.output;
    }
    return message;
}

std::expected<void, std::string>
run_checked(const std::vector<std::string> &arguments,
            std::string_view operation) {
    auto result = run_process(arguments);
    if (!result) {
        return std::unexpected(result.error());
    }
    if (result->exit_code != 0) {
        return std::unexpected(process_failure(operation, *result));
    }
    return {};
}

} // namespace

std::expected<std::vector<RecoveryFile>, std::string>
git_changed_files(const std::filesystem::path &repository,
                  const std::filesystem::path &worktree,
                  const std::string &commit) {
    auto result = run_process(
        {"git", "-C", worktree.string(),
         "--git-dir=" + repository.string(),
         "--work-tree=" + worktree.string(), "diff", "--name-only",
         "-z", "--no-renames", commit, "--"});
    if (!result) {
        return std::unexpected(result.error());
    }
    if (result->exit_code != 0) {
        return std::unexpected(
            process_failure("Git 比较失败", *result));
    }
    auto paths = split_nul_list(result->output);
    if (!paths) {
        return std::unexpected(paths.error());
    }
    return make_file_list(worktree, std::move(*paths));
}

std::expected<std::vector<RecoveryFile>, std::string>
snapshot_changed_files(const std::filesystem::path &snapshot,
                       const std::filesystem::path &worktree) {
    auto result = run_process(
        {"rsync", "-anc", "-i", "--out-format=%i %n",
         snapshot.string() + "/", worktree.string() + "/"});
    if (!result) {
        return std::unexpected(result.error());
    }
    if (result->exit_code != 0) {
        return std::unexpected(
            process_failure("快照比较失败", *result));
    }
    std::vector<std::string> paths;
    std::size_t begin = 0;
    while (begin < result->output.size()) {
        std::size_t end = result->output.find('\n', begin);
        if (end == std::string::npos) {
            end = result->output.size();
        }
        std::string line =
            result->output.substr(begin, end - begin);
        begin = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::size_t space = line.find(' ');
        if (space == std::string::npos || space == 0) {
            continue;
        }
        const std::string_view item(line.data(), space);
        if (item.size() >= 2 && item[1] == 'd') {
            continue;
        }
        paths.push_back(line.substr(space + 1));
    }
    return make_file_list(worktree, std::move(paths));
}

std::expected<void, std::string>
restore_git_files(const std::filesystem::path &repository,
                  const std::filesystem::path &worktree,
                  const std::string &commit,
                  const std::vector<std::string> &paths, bool all) {
    if (!all) {
        for (const std::string &path : paths) {
            if (!safe_relative_path(path)) {
                return std::unexpected("无效的恢复路径: " + path);
            }
        }
    }
    std::vector<std::string> arguments = {
        "git", "-C", worktree.string(),
        "--git-dir=" + repository.string(),
        "--work-tree=" + worktree.string(), "checkout", commit,
        "--"};
    if (all) {
        arguments.push_back(".");
    } else {
        arguments.insert(arguments.end(), paths.begin(), paths.end());
    }
    return run_checked(arguments, "Git 恢复失败");
}

std::expected<void, std::string>
restore_snapshot_files(const std::filesystem::path &snapshot,
                       const std::filesystem::path &worktree,
                       const std::vector<std::string> &paths, bool all) {
    if (!all) {
        for (const std::string &path : paths) {
            if (!safe_relative_path(path)) {
                return std::unexpected("无效的恢复路径: " + path);
            }
        }
    }
    std::vector<std::string> arguments = {"rsync", "-aI"};
    if (all) {
        arguments.push_back(snapshot.string() + "/");
        arguments.push_back(worktree.string() + "/");
    } else {
        arguments.push_back("-R");
        for (const std::string &path : paths) {
            arguments.push_back(snapshot.string() + "/./" + path);
        }
        arguments.push_back(worktree.string() + "/");
    }
    return run_checked(arguments, "快照恢复失败");
}

} // namespace jing
