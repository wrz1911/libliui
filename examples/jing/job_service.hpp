#pragma once

#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "backup_agent.hpp"

namespace jing {

class SessionStore;
struct JobInfo;

/*
 * Background worker for backup/restore/verification operations. Each
 * submission writes a persistent jobs row, returns a job_id and performs
 * the operation on a worker thread. Agent and UI callers poll the jobs
 * row; results/diagnostics remain queryable after completion.
 */
class AsyncBackupJobs {
public:
    using ConfigFactory = std::function<BackupAgentConfig()>;

    AsyncBackupJobs(SessionStore &store, ConfigFactory config_factory,
                    std::size_t worker_count = 3);
    ~AsyncBackupJobs();
    AsyncBackupJobs(const AsyncBackupJobs &) = delete;
    AsyncBackupJobs &operator=(const AsyncBackupJobs &) = delete;

    [[nodiscard]] std::string
    submit_backup(std::string_view kind, std::string_view call_id);
    [[nodiscard]] std::string
    submit_verify(std::uint64_t backup_id,
                  std::string_view call_id);
    [[nodiscard]] std::string
    submit_drill(std::uint64_t backup_id,
                 std::string_view call_id);
    [[nodiscard]] std::string
    submit_recovery(std::uint64_t backup_id,
                    std::vector<std::string> paths, bool all,
                    std::string_view call_id);
    [[nodiscard]] std::string
    submit_state_retention(std::string_view call_id = {});
    [[nodiscard]] std::string
    submit_git_history_retention(std::string_view call_id = {});
    [[nodiscard]] std::string poll(std::string_view job_id);
    [[nodiscard]] std::string cancel(std::string_view job_id);
    [[nodiscard]] std::string retry(std::string_view job_id);

private:
    enum class TaskType {
        backup,
        verify,
        drill,
        recovery,
        state_retention,
        git_history_retention,
    };
    struct Task {
        TaskType type = TaskType::backup;
        std::string job_id;
        std::string backup_kind;
        std::uint64_t backup_id = 0;
        std::vector<std::string> paths;
        bool all = false;
        std::string call_id;
        BackupAgentConfig config;
        std::vector<std::string> locks;
    };

    void run();
    void recover_queued_jobs();
    [[nodiscard]] bool task_from_job(const JobInfo &job, Task &task);
    [[nodiscard]] std::string submit(
        TaskType type, std::string kind, std::string request,
        std::string call_id, Task task);

    SessionStore &store_;
    ConfigFactory config_factory_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Task> queue_;
    std::set<std::string> busy_locks_;
    std::set<std::string> tracked_jobs_;
    bool stopping_ = false;
    std::vector<std::thread> workers_;
};

} // namespace jing
