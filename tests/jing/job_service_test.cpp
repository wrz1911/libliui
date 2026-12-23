#include "backup_agent.hpp"
#include "job_service.hpp"
#include "session_store.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>
#include <unistd.h>

#include <nlohmann/json.hpp>
#include <sqlite3.h>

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

bool exec_sql(const std::filesystem::path &database,
              const std::string &sql) {
    sqlite3 *db = nullptr;
    if (::sqlite3_open(database.c_str(), &db) != SQLITE_OK ||
        db == nullptr) {
        if (db != nullptr) {
            ::sqlite3_close(db);
        }
        return false;
    }
    char *message = nullptr;
    const int result = ::sqlite3_exec(
        db, sql.c_str(), nullptr, nullptr, &message);
    if (message != nullptr) {
        ::sqlite3_free(message);
    }
    ::sqlite3_close(db);
    return result == SQLITE_OK;
}

nlohmann::json wait_job(jing::AsyncBackupJobs &jobs,
                        const std::string &job_id) {
    for (int attempt = 0; attempt < 200; ++attempt) {
        const auto response = parse(jobs.poll(job_id));
        const auto &job = response["job"];
        const std::string status = job.value("status", "");
        if (status == "succeeded" || status == "failed" ||
            status == "cancelled") {
            return response;
        }
        std::this_thread::sleep_for(
            std::chrono::milliseconds(20));
    }
    return nlohmann::json{};
}

std::string find_in_path(std::string_view name) {
    const char *path = std::getenv("PATH");
    if (path == nullptr) {
        return {};
    }
    std::string_view remaining(path);
    while (!remaining.empty()) {
        const auto separator = remaining.find(':');
        const auto part = remaining.substr(0, separator);
        if (!part.empty()) {
            const auto candidate =
                std::filesystem::path(part) / name;
            if (::access(candidate.c_str(), X_OK) == 0) {
                return candidate.string();
            }
        }
        if (separator == std::string_view::npos) {
            break;
        }
        remaining.remove_prefix(separator + 1);
    }
    return {};
}

} // namespace

int main() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-job-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    const auto state = root / "state";
    const auto workspace = root / "workspace";
    const auto repository = root / "git-repository";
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

    jing::BackupAgentConfig config;
    config.backup_source = workspace;
    config.git_repository = repository;
    config.snapshot_root = root / "snapshots";
    config.state_backup_directory = root / "state-backups";
    config.helper_error = "test helper unavailable";

    jing::AsyncBackupJobs jobs(
        store, [&] { return config; });
    const auto submitted = parse(
        jobs.submit_backup("git", "call-job-git"));
    check(submitted.value("ok", false), "submit git backup job");
    const std::string backup_job =
        submitted.value("job_id", "");
    check(backup_job.starts_with("job-"),
          "backup job id is returned");
    const auto backup_result = wait_job(jobs, backup_job);
    check(backup_result["job"].value("status", "") ==
              "succeeded",
          "git backup job succeeds");
    const auto latest = store.latest_backup("git");
    check(latest.has_value(), "async git backup is recorded");

    if (latest) {
        write_file(workspace / "a.txt", "two\n");
        const auto restore_submitted = parse(
            jobs.submit_recovery(latest->id, {"a.txt"}, false,
                                 "call-job-restore"));
        const auto restore_result = wait_job(
            jobs, restore_submitted.value("job_id", ""));
        check(restore_result["job"].value("status", "") ==
                  "succeeded",
              "async restore job succeeds");
        check(read_file(workspace / "a.txt") == "one\n",
              "async restore writes backup content");
        bool restored = false;
        bool pre_restore = false;
        for (const auto &link : store.backup_links(
                 store.current_id(), "call-job-restore")) {
            if (link.role == "restored") {
                restored = true;
            } else if (link.role == "pre_restore") {
                pre_restore = true;
            }
        }
        check(restored && pre_restore,
              "async restore records backup links");

        const auto verify_submitted = parse(
            jobs.submit_verify(latest->id, "call-job-verify"));
        const auto verify_result = wait_job(
            jobs, verify_submitted.value("job_id", ""));
        check(verify_result["job"].value("status", "") ==
                  "succeeded" &&
                  verify_result["job"]["result"].value(
                      "healthy", false),
              "async verification job succeeds");
        const auto drill_submitted = parse(
            jobs.submit_drill(latest->id, "call-job-drill"));
        const auto drill_result = wait_job(
            jobs, drill_submitted.value("job_id", ""));
        check(drill_result["job"].value("status", "") ==
                  "succeeded" &&
                  drill_result["job"]["result"].value(
                      "restored_files", 0) == 1,
              "async restore drill job succeeds");
    }

    const auto missing = parse(
        jobs.poll("job-does-not-exist"));
    check(!missing.value("ok", true),
          "unknown job id is rejected");

    {
        const std::string real_git = find_in_path("git");
        const char *old_path_value = std::getenv("PATH");
        const std::string old_path =
            old_path_value != nullptr ? old_path_value : "";
        const auto fake_bin = root / "fake-bin";
        std::filesystem::create_directories(fake_bin);
        const auto fake_git = fake_bin / "git";
        write_file(
            fake_git,
            "#!/bin/sh\nsleep 0.4\nexec " + real_git +
                " \"$@\"\n");
        std::filesystem::permissions(
            fake_git,
            std::filesystem::perms::owner_exec |
                std::filesystem::perms::owner_write |
                std::filesystem::perms::owner_read,
            std::filesystem::perm_options::add, error);
        check(!real_git.empty() &&
                  !error,
              "prepare slow git wrapper");
        const std::string path =
            fake_bin.string() + ":" + old_path;
        (void)::setenv("PATH", path.c_str(), 1);

        const auto slow = parse(
            jobs.submit_backup("git", "call-slow-git"));
        const std::string slow_id = slow.value("job_id", "");
        bool saw_progress = false;
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto job_response = parse(jobs.poll(slow_id));
            const auto &job = job_response["job"];
            if (job.is_object() &&
                job.value("status", "") == "running") {
                const auto progress = job.value(
                    "progress", nlohmann::json{});
                if (progress.is_object() &&
                    progress.contains("stage") &&
                    progress.contains("percent")) {
                    saw_progress = true;
                    break;
                }
            }
            std::this_thread::sleep_for(
                std::chrono::milliseconds(10));
        }
        check(saw_progress,
              "running job exposes stage progress");

        const auto parallel = parse(
            jobs.submit_backup("state", "call-parallel-state"));
        const auto queued = parse(
            jobs.submit_backup("git", "call-queued-cancel"));
        const auto cancel_response = parse(
            jobs.cancel(queued.value("job_id", "")));
        check(cancel_response.value("ok", false) &&
                  cancel_response.value("status", "") ==
                      "cancelled",
              "queued git job cancels immediately");

        const auto parallel_result = wait_job(
            jobs, parallel.value("job_id", ""));
        check(parallel_result["job"].value("status", "") ==
                  "succeeded",
              "state backup job runs while git job is active");
        const auto slow_after = parse(jobs.poll(slow_id));
        check(slow_after["job"].is_object() &&
                  slow_after["job"].value("status", "") ==
                      "running",
              "slow git job is still running after state completion");
        const auto slow_result = wait_job(jobs, slow_id);
        check(slow_result["job"].value("status", "") ==
                  "succeeded",
              "slow git job eventually completes");

        if (latest) {
            write_file(workspace / "a.txt", "changed\n");
            const auto recovery = parse(jobs.submit_recovery(
                latest->id, {"a.txt"}, false,
                "call-cancel-recovery"));
            const std::string recovery_id =
                recovery.value("job_id", "");
            bool saw_pre_restore = false;
            for (int attempt = 0; attempt < 200; ++attempt) {
                const auto response =
                    parse(jobs.poll(recovery_id));
                const auto &job = response["job"];
                if (job.is_object()) {
                    const auto progress = job.value(
                        "progress", nlohmann::json{});
                    if (progress.is_object() &&
                        progress.value("stage", "") ==
                            "pre-restore") {
                        saw_pre_restore = true;
                        break;
                    }
                    if (job.value("status", "") != "running" &&
                        job.value("status", "") != "queued") {
                        break;
                    }
                }
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(10));
            }
            check(saw_pre_restore,
                  "recovery exposes pre-restore progress");
            const auto cancel = parse(
                jobs.cancel(recovery_id));
            check(cancel.value("ok", false) &&
                      cancel.value("cancel_requested", false),
                  "running recovery accepts cancellation request");
            const auto stopped = wait_job(jobs, recovery_id);
            check(stopped["job"].value("status", "") ==
                      "cancelled",
                  "running recovery stops at a safe stage");
            check(read_file(workspace / "a.txt") == "changed\n",
                  "cancelled recovery does not overwrite workspace");
        }
        (void)::setenv("PATH", old_path.c_str(), 1);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto old_job = store.create_job(
        "test", "{}", store.current_id(), "call-prune-old");
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const auto new_job = store.create_job(
        "test", "{}", store.current_id(), "call-prune-new");
    check(!old_job.empty() && !new_job.empty(),
          "create job records for pruning");
    const bool started_old = store.start_job(old_job);
    const bool finished_old = started_old &&
        store.finish_job(old_job, true, "{}");
    const bool started_new = store.start_job(new_job);
    const bool finished_new = started_new &&
        store.finish_job(new_job, true, "{}");
    check(finished_old && finished_new,
          "finish jobs before pruning");
    check(store.prune_finished_jobs(1),
          "prune finished jobs");
    check(store.job(new_job).has_value() &&
              !store.job(old_job).has_value(),
          "pruning retains only the newest finished job");

    {
        const std::string oversized_id = store.create_job(
            "test", "{}", store.current_id(), "call-oversized");
        check(store.start_job(oversized_id),
              "start job for oversized result");
        check(!store.finish_job(
                  oversized_id, true,
                  std::string(8u * 1024u * 1024u + 1, 'x')),
              "job result over limit is rejected");
        const auto still_running = store.job(oversized_id);
        check(still_running && still_running->status == "running",
              "oversized result leaves job running");
        check(store.finish_job(oversized_id, false, {},
                               "result too large"),
              "failed job can still finish without result");
    }

    const std::string live_id = store.create_job(
        "test", "{}", store.current_id(), "call-live-owner");
    const std::string stale_id = store.create_job(
        "test", "{}", store.current_id(), "call-stale-owner");
    check(store.start_job(live_id) && store.start_job(stale_id),
          "create running jobs with different owners");
    check(exec_sql(state / "jing.sqlite3",
                   "UPDATE jobs SET owner_boot_id = 'stale-boot', "
                   "owner_pid = 999999, owner_started_at = 1 "
                   "WHERE id = '" +
                       stale_id + "';"),
          "mark one job as owned by a stale process");
    {
        jing::AsyncBackupJobs restarted(
            store, [&] { return config; });
        std::this_thread::sleep_for(
            std::chrono::milliseconds(20));
        const auto live = store.job(live_id);
        const auto stale = store.job(stale_id);
        check(live.has_value() &&
                  live->status == "running",
              "a live owner's job survives another instance startup");
        check(stale.has_value() &&
                  stale->status == "failed" &&
                  stale->error.find("interrupted") !=
                      std::string::npos,
              "a stale owner's unfinished job is failed");
        check(store.finish_job(live_id, true, "{}"),
              "finish the live owner's job");
    }

    {
        jing::AsyncBackupJobs retention_jobs(
            store, [&] { return config; });
        const auto submitted = parse(
            retention_jobs.submit_state_retention(
                "call-state-retention"));
        check(submitted.value("ok", false),
              "submit state retention job");
        if (submitted.value("ok", false)) {
            const auto retained = wait_job(
                retention_jobs,
                submitted.value("job_id", std::string{}));
            check(retained["job"].value("status", "") ==
                      "succeeded",
                  "state retention job succeeds");
        }
    }
    {
        jing::AsyncBackupJobs retention_jobs(
            store, [&] { return config; });
        const auto submitted = parse(
            retention_jobs.submit_git_history_retention(
                "call-git-history-retention"));
        check(submitted.value("ok", false),
              "submit Git history retention job");
        if (submitted.value("ok", false)) {
            const auto retained = wait_job(
                retention_jobs,
                submitted.value("job_id", std::string{}));
            check(retained["job"].value("status", "") ==
                      "succeeded",
                  "Git history retention job succeeds");
        }
    }

    {
        const auto recent = store.recent_jobs(10);
        check(!recent.empty(), "recent jobs summary is available");
        if (!recent.empty()) {
            check(recent.front().created_at > 0 &&
                      !recent.front().id.empty(),
                  "recent jobs summary carries job identity");
        }
    }

    {
        const std::string claim_id = store.create_job(
            "test", "{}", store.current_id(), "call-claim-owner");
        check(!claim_id.empty(), "create claimable job");
        check(exec_sql(
                  state / "jing.sqlite3",
                  "UPDATE jobs SET owner_boot_id = 'other-boot', "
                  "owner_pid = 999999, owner_started_at = 1 "
                  "WHERE id = '" +
                      claim_id + "';"),
              "mark job as owned by another process");
        check(store.claim_job(claim_id, 60000),
              "claim job from another owner");
        const auto claimed = store.job(claim_id);
        check(claimed && claimed->status == "running" &&
                  claimed->lease_expires_at > 0,
              "claim records lease and running state");
        check(store.renew_job_lease(claim_id, 60000),
              "renew job lease");
        check(store.finish_job(claim_id, true, "{}"),
              "finish claimed job");
    }

    {
        const std::string recovered_id = store.create_job(
            "backup.state.retention", "{}", store.current_id(),
            "call-recovered-job");
        check(!recovered_id.empty(), "create persisted queued job");
        jing::AsyncBackupJobs recovered_jobs(
            store, [&] { return config; });
        const auto result = wait_job(recovered_jobs, recovered_id);
        check(result["job"].value("status", "") == "succeeded",
              "worker recovers and claims a queued DB job");
    }

    {
        const std::string failed_id = store.create_job(
            "backup.state.retention", "{}", store.current_id(),
            "call-retryable-job");
        check(!failed_id.empty() && store.claim_job(failed_id) &&
                  store.finish_job(failed_id, false, {}, "forced failure"),
              "create failed job for retry");
        jing::AsyncBackupJobs retry_jobs(
            store, [&] { return config; });
        const auto retried = parse(retry_jobs.retry(failed_id));
        check(retried.value("ok", false) &&
                  !retried.value("job_id", "").empty() &&
                  retried.value("job_id", "") != failed_id,
              "retry creates a new queued job");
        const auto result = wait_job(
            retry_jobs, retried.value("job_id", std::string{}));
        check(result["job"].value("status", "") == "succeeded",
              "retried job succeeds");
    }

    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
