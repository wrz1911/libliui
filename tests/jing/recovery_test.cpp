#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "backup.hpp"
#include "recovery.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

void write_file(const std::filesystem::path &path,
                const std::string &content) {
    std::ofstream output(path, std::ios::binary);
    output.write(content.data(),
                 static_cast<std::streamsize>(content.size()));
}

std::string read_file(const std::filesystem::path &path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

bool has_path(const std::vector<jing::RecoveryFile> &files,
              std::string_view path) {
    return std::any_of(
        files.begin(), files.end(),
        [&](const jing::RecoveryFile &file) {
            return file.path == path;
        });
}

} // namespace

int main() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-recovery-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    const auto source = root / "source";
    std::filesystem::create_directories(source / "sub");
    write_file(source / "a.txt", "one\n");
    write_file(source / "delete.txt", "delete\n");
    write_file(source / "sub" / "keep.txt", "keep\n");

    const auto backup = jing::create_git_backup(
        source, root / "backup.git", "initial");
    check(backup.has_value(), "create git backup for recovery");
    if (backup) {
        write_file(source / "a.txt", "two\n");
        std::filesystem::remove(source / "delete.txt");
        write_file(source / "extra.txt", "extra\n");
        const auto changed = jing::git_changed_files(
            root / "backup.git", source, backup->commit);
        check(changed.has_value(), "compare git backup");
        if (changed) {
            check(has_path(*changed, "a.txt"),
                  "git compare includes modified file");
            check(has_path(*changed, "delete.txt"),
                  "git compare includes deleted file");
            check(!has_path(*changed, "extra.txt"),
                  "git compare ignores untracked extra");
            const auto modified = std::find_if(
                changed->begin(), changed->end(),
                [](const jing::RecoveryFile &file) {
                    return file.path == "a.txt";
                });
            check(modified != changed->end() &&
                      modified->exists_in_workspace,
                  "git compare marks existing file");
        }
        const auto selected = jing::restore_git_files(
            root / "backup.git", source, backup->commit, {"a.txt"},
            false);
        check(selected.has_value(), "restore selected git file");
        check(read_file(source / "a.txt") == "one\n",
              "selected git file content restored");
        check(!std::filesystem::exists(source / "delete.txt"),
              "selected restore keeps other files untouched");
        const auto all = jing::restore_git_files(
            root / "backup.git", source, backup->commit, {}, true);
        check(all.has_value(), "restore all git files");
        check(std::filesystem::exists(source / "delete.txt"),
              "all restore restores deleted file");
        check(std::filesystem::exists(source / "extra.txt"),
              "all restore keeps current extra file");
        const auto exported = jing::export_git_bundle(
            root / "backup.git", backup->commit,
            root / "offline-git");
        check(exported.has_value(), "export git offline bundle");
        if (exported) {
            check(std::filesystem::exists(exported->artifact),
                  "git bundle exists");
            check(std::filesystem::exists(exported->restore_script),
                  "git restore script exists");
            const auto target = root / "git-offline-target";
            const auto restored = jing::run_process(
                {exported->restore_script, target.string()});
            check(restored && restored->exit_code == 0,
                  "run git offline restore script");
            check(read_file(target / "a.txt") == "one\n",
                  "git offline restore content");
        }
    }

    const auto rsync_probe =
        jing::run_process({"rsync", "--version"});
    if (!rsync_probe || rsync_probe->exit_code != 0) {
        std::fprintf(stderr,
                     "SKIP: rsync unavailable for snapshot recovery test\n");
        std::filesystem::remove_all(root, error);
        return failures == 0 ? 0 : 1;
    }

    const auto snapshot = root / "snapshot";
    const auto worktree = root / "worktree";
    std::filesystem::create_directories(snapshot / "sub");
    std::filesystem::create_directories(worktree / "sub");
    write_file(snapshot / "a.txt", "one\n");
    write_file(snapshot / "sub" / "keep.txt", "keep\n");
    write_file(worktree / "a.txt", "old\n");
    write_file(worktree / "sub" / "keep.txt", "keep\n");
    write_file(worktree / "extra.txt", "extra\n");
    const auto changed =
        jing::snapshot_changed_files(snapshot, worktree);
    check(changed.has_value(), "compare snapshot");
    if (changed) {
        check(has_path(*changed, "a.txt"),
              "snapshot compare includes modified file");
        check(!has_path(*changed, "sub/keep.txt"),
              "snapshot compare ignores equal file");
        check(!has_path(*changed, "extra.txt"),
              "snapshot compare ignores extra file");
    }
    const auto selected =
        jing::restore_snapshot_files(snapshot, worktree, {"a.txt"},
                                     false);
    check(selected.has_value(), "restore selected snapshot file");
    check(read_file(worktree / "a.txt") == "one\n",
          "selected snapshot file restored");
    write_file(worktree / "a.txt", "changed\n");
    const auto all = jing::restore_snapshot_files(
        snapshot, worktree, {}, true);
    check(all.has_value(), "restore all snapshot files");
    check(read_file(worktree / "a.txt") == "one\n",
          "all snapshot file restored");
    check(std::filesystem::exists(worktree / "extra.txt"),
          "snapshot all restore keeps extra file");

    const auto exported =
        jing::export_snapshot_copy(snapshot, root / "offline-btrfs");
    check(exported.has_value(), "export snapshot offline copy");
    if (exported) {
        check(std::filesystem::is_directory(exported->artifact),
              "snapshot export directory exists");
        const auto target = root / "btrfs-offline-target";
        const auto restored = jing::run_process(
            {exported->restore_script, target.string()});
        check(restored && restored->exit_code == 0,
              "run snapshot offline restore script");
        check(read_file(target / "a.txt") == "one\n",
              "snapshot offline restore content");
        check(std::filesystem::exists(target / "sub" / "keep.txt"),
              "snapshot offline restore keeps nested file");
    }

    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
