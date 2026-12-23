#include "backup.hpp"
#include "backup_agent.hpp"
#include "git_history.hpp"
#include "session_store.hpp"
#include "state_backup.hpp"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <unistd.h>

#include <nlohmann/json.hpp>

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

nlohmann::json parse(const std::string &text) {
    try {
        return nlohmann::json::parse(text);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "BAD JSON: %s\n%s\n", error.what(),
                     text.c_str());
        ++failures;
        return nlohmann::json{};
    }
}

} // namespace

int main() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-backup-agent-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    const auto state = root / "state";
    const auto workspace = root / "workspace";
    const auto repository = root / "git-repository";
    const auto snapshot = root / "snapshot";
    std::filesystem::create_directories(state);
    std::filesystem::create_directories(workspace);
    auto opened = jing::SessionStore::open(state.string());
    check(opened.has_value(), "open state store");
    if (!opened) {
        return 1;
    }
    jing::SessionStore store = std::move(*opened);
    check(store.create_new(), "create session");
    write_file(workspace / "a.txt", "one\n");
    write_file(workspace / "b.txt", "two\n");
    const auto initial =
        jing::create_git_backup(workspace, repository, "initial");
    check(initial.has_value() && initial->changed,
          "create initial git backup");
    if (!initial) {
        return 1;
    }
    check(store.add_backup("git", repository.string(),
                           workspace.string(), initial->commit,
                           "initial", store.current_id()),
          "record git backup");
    const auto git_backup = store.latest_backup("git");
    check(git_backup.has_value(), "read git backup");

    std::filesystem::create_directories(snapshot);
    std::filesystem::copy(
        workspace, snapshot,
        std::filesystem::copy_options::recursive,
        error);
    check(!error, "copy snapshot fixture");
    check(store.add_backup("btrfs", snapshot.string(),
                           workspace.string(), "fixture",
                           "btrfs", store.current_id()),
          "record snapshot backup");
    const auto snapshot_backup = store.latest_backup("btrfs");
    check(snapshot_backup.has_value(), "read snapshot backup");

    const auto state_backup =
        jing::create_state_backup(state, root / "state-backups");
    check(state_backup.has_value(), "create state backup");
    if (state_backup) {
        check(store.add_backup(
                  "state", state_backup->path, state.string(),
                  std::filesystem::path(state_backup->path)
                      .filename()
                      .string(),
                  "state", store.current_id()),
              "record state backup");
    }
    const auto state_record = store.latest_backup("state");
    check(state_record.has_value(), "read state backup");

    jing::BackupAgentConfig config;
    config.backup_source = workspace;
    config.git_repository = repository;
    config.snapshot_root = root / "snapshots";
    config.state_backup_directory = root / "state-backups";
    config.helper_error = "test helper unavailable";

    if (git_backup) {
        const auto status =
            parse(jing::backup_status_json(store, config));
        check(status.value("ok", false), "backup status ok");
        check(status["backups"].is_array() &&
                  !status["backups"].empty(),
              "backup status lists backups");
        if (!status["backups"].empty()) {
            check(status["backups"][0].value("stable_ref", "")
                          .starts_with("backup:") &&
                      status["backups"][0].value("ref_value", "") ==
                          status["backups"][0].value("ref", ""),
                  "backup status exposes unambiguous reference fields");
        }
        check(!status.value("deletion_available", true),
              "agent deletion is disabled");

        const auto listing = parse(jing::backup_inspect_json(
            store, config, git_backup->id, "", 0));
        check(listing.value("ok", false), "git listing ok");
        bool found_file = false;
        for (const auto &file : listing["files"]) {
            if (file.value("path", "") == "a.txt") {
                found_file = true;
            }
        }
        check(found_file, "git listing contains file");
        const auto content = parse(jing::backup_inspect_json(
            store, config, git_backup->id, "a.txt", 0));
        check(content.value("content", "") == "one\n",
              "git content is from backup");

        write_file(workspace / "a.txt", "changed\n");
        const auto preview = parse(
            jing::recovery_preview_json(store, config,
                                        git_backup->id));
        check(preview.value("ok", false), "git preview ok");
        check(preview["files"].size() == 1 &&
                  preview["files"][0].value("path", "") == "a.txt",
              "git preview reports changed file");
        const auto applied = parse(jing::recovery_apply_json(
            store, config, git_backup->id, {"a.txt"}, false,
            "call-restore"));
        check(applied.value("ok", false), "git restore ok");
        check(read_file(workspace / "a.txt") == "one\n",
              "git restore writes old content");
        bool found_pre_restore = false;
        for (const auto &backup : store.recent_backups(32)) {
            if (backup.message == "pre-restore") {
                found_pre_restore = true;
            }
        }
        check(found_pre_restore, "git restore records pre-restore");
        bool found_restored = false;
        bool found_pre_restore_link = false;
        for (const auto &link : store.backup_links(
                 store.current_id(), "call-restore")) {
            if (link.role == "restored" &&
                link.backup_id == git_backup->id) {
                found_restored = true;
            }
            if (link.role == "pre_restore") {
                found_pre_restore_link = true;
            }
        }
        check(found_restored, "restore records restored link");
        check(found_pre_restore_link,
              "restore records pre-restore link");
    }

    if (snapshot_backup) {
        const auto listing = parse(jing::backup_inspect_json(
            store, config, snapshot_backup->id, "", 0));
        check(listing.value("ok", false),
              "snapshot listing ok");
        check(listing["files"].size() == 2,
              "snapshot lists both files");
        const auto content = parse(jing::backup_inspect_json(
            store, config, snapshot_backup->id, "a.txt", 0));
        check(content.value("content", "") == "one\n",
              "snapshot content is readable");
    }

    if (state_record) {
        const auto listing = parse(jing::backup_inspect_json(
            store, config, state_record->id, "", 0));
        check(listing.value("ok", false), "state listing ok");
        const auto readme = parse(jing::backup_inspect_json(
            store, config, state_record->id, "README.txt", 0));
        check(readme.value("content", "").find("Jing selective") !=
                  std::string::npos,
              "state README is readable");
        const auto preview = parse(
            jing::recovery_preview_json(store, config,
                                        state_record->id));
        check(!preview.value("ok", true),
              "state restore preview refused");
    }

    const auto git_run =
        parse(jing::backup_run_json(store, config, "git",
                                    "call-git-backup"));
    check(git_run.value("ok", false), "agent git backup run ok");
    bool found_created = false;
    for (const auto &link : store.backup_links(
             store.current_id(), "call-git-backup")) {
        if (link.role == "created") {
            found_created = true;
        }
    }
    check(found_created, "backup run records created link");
    const auto state_run =
        parse(jing::backup_run_json(store, config, "state"));
    check(state_run.value("ok", false), "agent state backup run ok");
    const auto btrfs_run =
        parse(jing::backup_run_json(store, config, "btrfs"));
    check(!btrfs_run.value("ok", true),
          "btrfs without helper is refused");

    if (git_backup) {
        const auto verification = parse(
            jing::backup_verify_json(store, config,
                                     git_backup->id));
        check(verification.value("ok", false) &&
                  verification.value("healthy", false),
              "git backup verification succeeds");
        const auto verified = store.backup(git_backup->id);
        check(verified && verified->verified_at > 0 &&
                  verified->verification == "ok",
              "git verification is recorded");
    }
    if (state_record) {
        const auto verification = parse(
            jing::backup_verify_json(store, config,
                                     state_record->id));
        check(verification.value("ok", false) &&
                  verification.value("healthy", false),
              "state backup verification succeeds");
    }
    if (snapshot_backup) {
        const auto verification = parse(
            jing::backup_verify_json(store, config,
                                     snapshot_backup->id));
        check(verification.value("ok", false) &&
                  !verification.value("healthy", true),
              "non-subvolume snapshot verification fails");
        const auto drill = parse(
            jing::backup_drill_json(store, config,
                                    snapshot_backup->id));
        check(drill.value("ok", false) &&
                  drill.value("healthy", false) &&
                  drill.value("restored_files", 0) == 2,
              "snapshot restore drill copies files");
    }
    if (git_backup) {
        const auto drill = parse(
            jing::backup_drill_json(store, config, git_backup->id));
        check(drill.value("ok", false) &&
                  drill.value("healthy", false) &&
                  drill.value("restored_files", 0) == 2,
              "git backup restore drill extracts files");
    }
    if (state_record) {
        const auto drill = parse(
            jing::backup_drill_json(store, config, state_record->id));
        check(drill.value("ok", false) &&
                  drill.value("healthy", false),
              "state backup restore drill verifies SQLite");
    }

    write_file(workspace / "a.txt", "checkpoint\n");
    const auto checkpoint = parse(jing::operation_checkpoint_json(
        store, config, "fs_write", "{}", "call-checkpoint"));
    check(checkpoint.value("ok", false) &&
              checkpoint.value("checkpointed", false),
          "pre-operation checkpoint is created");
    bool found_checkpoint = false;
    for (const auto &link : store.backup_links(
             store.current_id(), "call-checkpoint")) {
        if (link.role == "checkpoint") {
            found_checkpoint = true;
        }
    }
    check(found_checkpoint,
          "pre-operation checkpoint is linked to operation");
    const auto read_only = parse(jing::operation_checkpoint_json(
        store, config, "shell", R"({"command":"ls"})",
        "call-read-only"));
    check(read_only.value("ok", false) &&
              !read_only.value("checkpointed", true),
          "read-only shell command skips checkpoint");
    const auto mutating = parse(jing::operation_checkpoint_json(
        store, config, "shell",
        R"({"command":"printf x > a.txt"})", "call-mutating"));
    check(mutating.value("ok", false) &&
              mutating.value("checkpointed", false),
          "redirecting shell command gets checkpoint");
    for (const char *tool : {"job_poll", "backup_search",
                             "job_cancel", "backup_drill"}) {
        const auto skipped = parse(
            jing::operation_checkpoint_json(
                store, config, tool, "{}", "call-read-tool"));
        check(skipped.value("ok", false) &&
                  !skipped.value("checkpointed", true),
              "read-only backup tool skips checkpoint");
    }

    check(jing::backup_guard_write_path(
              config, (workspace / "a.txt").string())
              .empty(),
          "workspace write path is not protected");
    check(!jing::backup_guard_write_path(
               config, (repository / "HEAD").string())
               .empty(),
          "git repository path is protected");
    check(!jing::backup_guard_write_path(
               config,
               (repository.string() + ".archives/example").c_str())
               .empty(),
          "git archive root path is protected");
    check(!jing::backup_guard_write_path(
               config, (root / "state-backups" / "README.txt")
                           .string())
               .empty(),
          "state backup path is protected");
    check(!jing::backup_guard_shell_command(
               config, "rm -rf " + repository.string())
               .empty(),
          "shell touching git repository is rejected");
    const std::filesystem::path relative_repository =
        repository.lexically_normal().lexically_relative(
            workspace.lexically_normal());
    check(!relative_repository.empty() &&
              !jing::backup_guard_shell_command(
                   config, "rm -rf " +
                               relative_repository.string())
                   .empty(),
          "relative path to a protected root is rejected");
    const char *home = std::getenv("HOME");
    if (home != nullptr) {
        jing::BackupAgentConfig home_config = config;
        home_config.state_backup_directory =
            std::filesystem::path(home) / "libliui-guard-test";
        check(!jing::backup_guard_shell_command(
                   home_config,
                   "rm -rf ~/libliui-guard-test")
                   .empty() &&
                  !jing::backup_guard_shell_command(
                       home_config,
                       "rm -rf $HOME/libliui-guard-test")
                       .empty(),
              "home-relative protected paths are rejected");
    }
    jing::BackupAgentConfig helper_config = config;
    helper_config.helper_path =
        "/usr/local/libexec/libliui_jing_backup_helper";
    check(!jing::backup_guard_shell_command(
               helper_config,
               "libliui_jing_backup_helper prune /tmp/snapshot")
               .empty(),
          "helper basename delete/prune invocation is rejected");
    check(!jing::backup_guard_shell_command(
               config, "btrfs subvolume delete /tmp/gone")
               .empty(),
          "shell btrfs snapshot delete is rejected");
    check(jing::backup_guard_shell_command(
              config, "printf hello")
              .empty(),
          "ordinary shell command is not blocked");

    const auto page_one = parse(jing::backup_search_json(
        store, "", "git", 0, 1));
    check(page_one.value("ok", false) &&
              page_one["backups"].size() == 1 &&
              page_one.value("has_more", false),
          "backup search returns first page with has_more");
    if (page_one["backups"].size() == 1) {
        const std::uint64_t before_id =
            page_one["backups"][0].value("id", 0);
        const auto page_two = parse(jing::backup_search_json(
            store, "", "git", before_id, 1));
        check(page_two.value("ok", false) &&
                  page_two["backups"].size() == 1 &&
                  page_two["backups"][0].value("id", 0) <
                      before_id,
              "backup search paginates downward by id");
    }

    const auto retention_root = root / "retention-backups";
    std::vector<std::filesystem::path> retention_paths;
    std::vector<std::uint64_t> retention_ids;
    for (int index = 0; index < 3; ++index) {
        const auto created =
            jing::create_state_backup(state, retention_root);
        check(created.has_value(),
              "create state backup for retention");
        if (!created) {
            continue;
        }
        retention_paths.push_back(created->path);
        const auto id = store.add_backup_record(
            "state", created->path, state.string(),
            std::filesystem::path(created->path).filename().string(),
            "retention test", store.current_id(),
            store.newest_entry_id(), "manual");
        check(id.has_value(), "record state backup for retention");
        if (id) {
            retention_ids.push_back(*id);
        }
    }
    if (retention_ids.size() == 3) {
        const auto compared = parse(jing::backup_compare_json(
            store, config, retention_ids.front(),
            retention_ids.back(), 1000));
        check(compared.value("ok", false),
              "compare state backup snapshots succeeds");
        check(compared.contains("changes") &&
                  compared.contains("summary"),
              "state backup comparison reports changes");
        const auto retention = parse(
            jing::prune_state_backups_json(
                store, false, std::time(nullptr) + 400 * 86400));
        check(retention.value("ok", false),
              "prune state backups succeeds");
        check(retention["removed"].size() >= 2,
              "old state backups are removed");
        const auto kept = store.backup(retention_ids.back());
        check(kept && kept->deleted_at == 0 &&
                  std::filesystem::is_directory(kept->target),
              "newest state backup is retained");
        const auto first = store.backup(retention_ids.front());
        check(first && first->deleted_at != 0 &&
                  !std::filesystem::exists(retention_paths.front()),
              "old state backup is marked deleted and removed");
    }

    {
        const auto history_workspace = root / "history-workspace";
        const auto history_repository = root / "history-repository";
        std::filesystem::create_directories(history_workspace);
        (void)store.set_app_setting(
            "git_history_rotation_max_commits", "2");
        (void)store.set_app_setting(
            "git_history_rotation_max_age_days", "0");
        (void)store.set_app_setting(
            "git_history_archive_retention_days", "1");
        jing::BackupAgentConfig history_config = config;
        history_config.git_repository = history_repository;
        std::vector<std::uint64_t> history_ids;
        std::vector<std::string> history_commits;
        for (int index = 0; index < 3; ++index) {
            write_file(history_workspace /
                           ("file-" + std::to_string(index)),
                       "content " + std::to_string(index) + "\n");
            const auto created = jing::create_git_backup(
                history_workspace, history_repository,
                "history " + std::to_string(index));
            check(created.has_value(),
                  "create Git history commit");
            if (!created) {
                break;
            }
            history_commits.push_back(created->commit);
            const auto id = store.add_backup_record(
                "git", history_repository.string(),
                history_workspace.string(), created->commit,
                "history", store.current_id(),
                store.newest_entry_id(), "auto");
            check(id.has_value(), "record Git history backup");
            if (id) {
                history_ids.push_back(*id);
            }
        }
        if (history_ids.size() == 3 &&
            history_commits.size() == 3) {
            const auto compared = parse(jing::backup_compare_json(
                store, history_config, history_ids.front(),
                history_ids.back(), 100));
            check(compared.value("ok", false),
                  "compare Git backup versions succeeds");
            check(compared["summary"].value("added", 0) >= 2,
                  "Git comparison reports added files");
            bool added_file_one = false;
            for (const auto &change : compared["changes"]) {
                if (change.value("path", "") == "file-1" &&
                    change.value("status", "") == "added") {
                    added_file_one = true;
                }
            }
            check(added_file_one,
                  "Git comparison reports the added file path");
            const std::time_t archive_now =
                std::time(nullptr) - 2 * 86400;
            const auto rotated = parse(
                jing::retain_git_history_json(
                    store, history_config, archive_now));
            const std::string archive =
                rotated.value("archive", std::string{});
            check(rotated.value("ok", false) &&
                      rotated.value("rotated", false) &&
                      !archive.empty() &&
                      std::filesystem::is_directory(archive) &&
                      std::filesystem::is_regular_file(
                          history_repository / "HEAD"),
                  "Git history rotates into an archive");
            for (const auto id : history_ids) {
                const auto backup = store.backup(id);
                check(backup && backup->target == archive,
                      "Git archive rotation repoints records");
            }
            for (const auto &commit : history_commits) {
                const auto found = jing::run_process(
                    {"git", "--git-dir=" + archive,
                     "cat-file", "-e", commit});
                check(found && found->exit_code == 0,
                      "Git archive keeps original commit hashes");
            }
            write_file(history_workspace / "file-new.txt",
                       "new history\n");
            const auto newer = jing::create_git_backup(
                history_workspace, history_repository,
                "new history");
            check(newer.has_value() && newer->changed,
                  "create a commit in the fresh active repository");
            if (newer) {
                const auto newer_id = store.add_backup_record(
                    "git", history_repository.string(),
                    history_workspace.string(), newer->commit,
                    "new history", store.current_id(),
                    store.newest_entry_id(), "auto");
                check(newer_id.has_value(),
                      "record new active Git backup");
                const auto pruned = parse(
                    jing::retain_git_history_json(
                        store, history_config));
                check(pruned.value("ok", false),
                      "prune automatic Git archive succeeds");
                check(!std::filesystem::exists(archive),
                      "old automatic-only Git archive is removed");
                for (const auto id : history_ids) {
                    const auto backup = store.backup(id);
                    check(backup && backup->deleted_at != 0,
                          "pruned Git archive records are marked deleted");
                }
                if (newer_id) {
                    const auto kept = store.backup(*newer_id);
                    check(kept && kept->deleted_at == 0 &&
                              std::filesystem::is_regular_file(
                                  history_repository / "HEAD"),
                          "newest active Git backup is retained");
                }
                write_file(history_workspace / "file-protected.txt",
                           "protected history\n");
                const auto protected_commit = jing::create_git_backup(
                    history_workspace, history_repository,
                    "protected history");
                check(protected_commit.has_value(),
                      "create a manual Git history commit");
                if (protected_commit) {
                    const auto manual_id = store.add_backup_record(
                        "git", history_repository.string(),
                        history_workspace.string(),
                        protected_commit->commit, "manual history",
                        store.current_id(),
                        store.newest_entry_id(), "manual");
                    check(manual_id.has_value(),
                          "record manual Git history backup");
                    const auto rotated2 = parse(
                        jing::retain_git_history_json(
                            store, history_config,
                            std::time(nullptr) - 2 * 86400));
                    const std::string archive2 =
                        rotated2.value("archive", std::string{});
                    check(rotated2.value("ok", false) &&
                              rotated2.value("rotated", false) &&
                              !archive2.empty() &&
                              std::filesystem::is_directory(archive2),
                          "rotate repository containing protected history");
                    write_file(
                        history_workspace / "file-after-protected.txt",
                        "after protected\n");
                    const auto after = jing::create_git_backup(
                        history_workspace, history_repository,
                        "after protected");
                    check(after.has_value(),
                          "create new commit after protected rotation");
                    if (after) {
                        const auto after_id = store.add_backup_record(
                            "git", history_repository.string(),
                            history_workspace.string(), after->commit,
                            "after protected", store.current_id(),
                            store.newest_entry_id(), "auto");
                        check(after_id.has_value(),
                              "record commit after protected rotation");
                        const auto protected_prune = parse(
                            jing::retain_git_history_json(
                                store, history_config));
                        check(protected_prune.value("ok", false) &&
                                  std::filesystem::is_directory(archive2),
                              "archive containing manual history is kept");
                        if (manual_id) {
                            const auto manual =
                                store.backup(*manual_id);
                            check(manual &&
                                      manual->deleted_at == 0 &&
                                      manual->target == archive2,
                                  "manual backup in protected archive stays live");
                        }
                    }
                }
            }
        }
    }

    if (git_backup) {
        const std::filesystem::path marker = root / "git-config-ran";
        {
            std::ofstream config_file(repository / "config",
                                      std::ios::app);
            config_file << "\n[diff]\n\texternal = /bin/sh -c "
                           "'touch " << marker.string() << "'\n";
        }
        std::error_code marker_error;
        std::filesystem::remove(marker, marker_error);
        const auto isolated = parse(jing::recovery_preview_json(
            store, config, git_backup->id, 10));
        check(isolated.value("ok", false),
              "backup Git diff works with isolated config");
        check(!std::filesystem::exists(marker, marker_error),
              "backup Git diff does not execute repository diff.external");
    }

    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
