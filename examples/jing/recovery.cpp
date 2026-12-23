#include "recovery.hpp"

#include "backup.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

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

std::string shell_quote(std::string_view value) {
    std::string quoted = "'";
    for (const char character : value) {
        if (character == '\'') {
            quoted += "'\\''";
        } else {
            quoted.push_back(character);
        }
    }
    quoted.push_back('\'');
    return quoted;
}

std::expected<void, std::string>
write_text_file(const std::filesystem::path &path,
                std::string_view content, bool executable = false) {
    static std::atomic<std::uint64_t> counter{0};
    std::filesystem::path temporary;
    int fd = -1;
    for (int attempt = 0; attempt < 8 && fd < 0; ++attempt) {
        temporary =
            path.string() + ".tmp-" +
            std::to_string(static_cast<long long>(::getpid())) + "-" +
            std::to_string(counter.fetch_add(1));
        fd = ::open(temporary.c_str(),
                    O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST) {
            return std::unexpected("不能写入 " + path.string());
        }
    }
    if (fd < 0) {
        return std::unexpected("不能创建 " + path.string() + " 的临时文件");
    }
    std::size_t offset = 0;
    bool ok = true;
    while (offset < content.size()) {
        const ssize_t count =
            ::write(fd, content.data() + offset,
                    content.size() - offset);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            ok = false;
            break;
        }
        if (count == 0) {
            ok = false;
            break;
        }
        offset += static_cast<std::size_t>(count);
    }
    const mode_t mode = executable ? 0755 : 0644;
    if (ok) {
        ok = ::fchmod(fd, mode) == 0;
    }
    if (ok) {
        ok = ::fsync(fd) == 0;
    }
    if (::close(fd) != 0) {
        ok = false;
    }
    if (!ok || ::rename(temporary.c_str(), path.c_str()) != 0) {
        (void)::unlink(temporary.c_str());
        return std::unexpected("写入失败: " + path.string());
    }
    const int dir_fd = ::open(path.parent_path().c_str(),
                              O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd >= 0) {
        (void)::fsync(dir_fd);
        (void)::close(dir_fd);
    }
    return {};
}

std::expected<std::string, std::string>
unique_stem(const std::filesystem::path &directory,
            const std::string &base,
            const std::vector<std::string> &suffixes) {
    for (int number = 0; number < 100; ++number) {
        std::string stem = base;
        if (number > 0) {
            stem += "-" + std::to_string(number);
        }
        bool used = false;
        for (const std::string &suffix : suffixes) {
            std::error_code error;
            if (std::filesystem::exists(
                    directory / (stem + suffix), error) ||
                error) {
                used = true;
                break;
            }
        }
        if (!used) {
            return stem;
        }
    }
    return std::unexpected("不能生成唯一的导出文件名");
}

std::expected<std::filesystem::path, std::string>
prepare_output_directory(const std::filesystem::path &input) {
    std::error_code error;
    std::filesystem::create_directories(input, error);
    if (error) {
        return std::unexpected("不能创建导出目录: " +
                               error.message());
    }
    const auto canonical =
        std::filesystem::weakly_canonical(input, error);
    if (error || !std::filesystem::is_directory(canonical, error)) {
        return std::unexpected("导出路径不是目录");
    }
    return canonical;
}

} // namespace

std::expected<std::vector<RecoveryFile>, std::string>
git_changed_files(const std::filesystem::path &repository,
                  const std::filesystem::path &worktree,
                  const std::string &commit) {
    auto result = run_process(
        {"git", "--no-pager",
         "-c", "core.fsmonitor=false",
         "-c", "core.hooksPath=/dev/null",
         "-c", "diff.external=",
         "-c", "credential.helper=",
         "-C", worktree.string(),
         "--git-dir=" + repository.string(),
         "--work-tree=" + worktree.string(), "diff", "--no-ext-diff",
         "--no-textconv", "--name-only",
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
        "git", "--no-pager",
        "-c", "core.fsmonitor=false",
        "-c", "core.hooksPath=/dev/null",
        "-c", "diff.external=",
        "-c", "credential.helper=",
        "-C", worktree.string(),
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

std::expected<RecoveryExportResult, std::string>
export_git_bundle(const std::filesystem::path &repository,
                  const std::string &commit,
                  const std::filesystem::path &output_directory) {
    std::error_code error;
    const auto output =
        prepare_output_directory(output_directory);
    if (!output) {
        return std::unexpected(output.error());
    }
    if (path_is_within(repository, *output)) {
        return std::unexpected(
            "离线导出目录不能位于 Git 备份库内");
    }
    const auto ancestor = run_process(
        {"git", "--git-dir=" + repository.string(),
         "merge-base", "--is-ancestor", commit, "HEAD"});
    if (!ancestor) {
        return std::unexpected(ancestor.error());
    }
    if (ancestor->exit_code == 1) {
        return std::unexpected(
            "所选提交不在 Git 备份库的 HEAD 历史中");
    }
    if (ancestor->exit_code != 0) {
        return std::unexpected(
            process_failure("Git 历史检查失败", *ancestor));
    }
    auto stem = unique_stem(*output, "jing-recovery-git-" +
                                         commit.substr(0, 12),
                            {".bundle", ".txt", ".sh"});
    if (!stem) {
        return std::unexpected(stem.error());
    }
    const std::filesystem::path bundle =
        *output / (*stem + ".bundle");
    auto created = run_process(
        {"git", "--git-dir=" + repository.string(),
         "bundle", "create", bundle.string(), "HEAD"});
    if (!created) {
        return std::unexpected(created.error());
    }
    if (created->exit_code != 0) {
        return std::unexpected(
            process_failure("Git bundle 导出失败", *created));
    }
    const std::string quoted_bundle =
        shell_quote(bundle.filename().string());
    const std::string quoted_commit = shell_quote(commit);
    const std::string script =
        "#!/bin/sh\n"
        "set -eu\n"
        "if [ \"$#\" -ne 1 ]; then\n"
        "    echo \"usage: $0 <target-dir>\" >&2\n"
        "    exit 2\n"
        "fi\n"
        "target=$1\n"
        "src=$(CDPATH= cd -- \"$(dirname -- \"$0\")\" && pwd)\n"
        "git clone --quiet \"$src/\"" +
        quoted_bundle + " \"$target\"\n"
        "git -C \"$target\" checkout --quiet " +
        quoted_commit + "\n"
        "printf '%s\\n' \"restored Git backup into $target\"\n";
    const std::filesystem::path script_path =
        *output / (*stem + ".sh");
    auto script_written =
        write_text_file(script_path, script, true);
    if (!script_written) {
        return std::unexpected(script_written.error());
    }
    const std::filesystem::path readme_path =
        *output / (*stem + ".txt");
    const std::string readme =
        "Jing offline Git recovery bundle\n"
        "Commit: " + commit + "\n"
        "Bundle: " +
        bundle.filename().string() + "\n"
        "Source repository: " + repository.string() + "\n\n"
        "Restore into a new directory:\n"
        "  ./" +
        script_path.filename().string() + " /path/to/restored-worktree\n"
        "The bundle uses the repository HEAD; the selected commit is "
        "included because it is an ancestor of HEAD.\n";
    auto readme_written =
        write_text_file(readme_path, readme, false);
    if (!readme_written) {
        return std::unexpected(readme_written.error());
    }
    return RecoveryExportResult{
        bundle.string(), readme_path.string(), script_path.string()};
}

std::expected<RecoveryExportResult, std::string>
export_snapshot_copy(const std::filesystem::path &snapshot,
                     const std::filesystem::path &output_directory) {
    std::error_code error;
    const auto source =
        std::filesystem::weakly_canonical(snapshot, error);
    if (error || !std::filesystem::is_directory(source, error)) {
        return std::unexpected("快照不存在或不是目录");
    }
    const auto output =
        prepare_output_directory(output_directory);
    if (!output) {
        return std::unexpected(output.error());
    }
    if (path_is_within(source, *output)) {
        return std::unexpected(
            "离线导出目录不能位于快照内");
    }
    auto stem = unique_stem(
        *output,
        "jing-recovery-btrfs-" + source.filename().string(),
        {"", ".txt", ".sh"});
    if (!stem) {
        return std::unexpected(stem.error());
    }
    const std::filesystem::path copy = *output / *stem;
    std::filesystem::create_directory(copy, error);
    if (error) {
        return std::unexpected("不能创建快照导出版本目录: " +
                               error.message());
    }
    auto copied = run_process(
        {"rsync", "-a", source.string() + "/",
         copy.string() + "/"});
    if (!copied) {
        std::filesystem::remove_all(copy, error);
        return std::unexpected(copied.error());
    }
    if (copied->exit_code != 0) {
        std::filesystem::remove_all(copy, error);
        return std::unexpected(
            process_failure("快照导出失败", *copied));
    }
    const std::string quoted_copy =
        shell_quote(copy.filename().string());
    const std::string script =
        "#!/bin/sh\n"
        "set -eu\n"
        "if [ \"$#\" -ne 1 ]; then\n"
        "    echo \"usage: $0 <target-dir>\" >&2\n"
        "    exit 2\n"
        "fi\n"
        "target=$1\n"
        "src=$(CDPATH= cd -- \"$(dirname -- \"$0\")\" && pwd)\n"
        "mkdir -p \"$target\"\n"
        "rsync -a \"$src/\"" + quoted_copy +
        "\"/\" \"$target/\"\n"
        "printf '%s\\n' \"restored btrfs snapshot copy into $target\"\n";
    const std::filesystem::path script_path =
        *output / (*stem + ".sh");
    auto script_written =
        write_text_file(script_path, script, true);
    if (!script_written) {
        return std::unexpected(script_written.error());
    }
    const std::filesystem::path readme_path =
        *output / (*stem + ".txt");
    const std::string readme =
        "Jing offline btrfs snapshot copy\n"
        "Snapshot: " + source.string() + "\n"
        "Exported copy: " + copy.string() + "\n\n"
        "Restore into a target directory (existing files with the same "
        "names are overwritten):\n"
        "  ./" +
        script_path.filename().string() + " /path/to/target-worktree\n";
    auto readme_written =
        write_text_file(readme_path, readme, false);
    if (!readme_written) {
        return std::unexpected(readme_written.error());
    }
    return RecoveryExportResult{
        copy.string(), readme_path.string(), script_path.string()};
}

} // namespace jing
