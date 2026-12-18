#include "backup_agent.hpp"
#include "job_service.hpp"
#include "session_store.hpp"

#include <chrono>
#include <cstdio>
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
        if (status == "succeeded" || status == "failed") {
            return response;
        }
        std::this_thread::sleep_for(
            std::chrono::milliseconds(20));
    }
    return nlohmann::json{};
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

    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
