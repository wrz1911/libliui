#include "job_service.hpp"

#include "backup_agent.hpp"
#include "git_history.hpp"
#include "session_store.hpp"

#include <chrono>
#include <atomic>
#include <exception>
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

namespace jing {
namespace {

std::string dump_json(const nlohmann::json &value) {
    return value.dump(
        -1, ' ', false,
        nlohmann::json::error_handler_t::replace);
}

std::string error_json(std::string_view message) {
    return dump_json(
        nlohmann::json{{"ok", false}, {"error", message}});
}

std::string job_response(const JobInfo &job) {
    nlohmann::json value{
        {"id", job.id},
        {"kind", job.kind},
        {"status", job.status},
        {"session_id", job.session_id},
        {"call_id", job.call_id},
        {"created_at", job.created_at},
        {"started_at",
         job.started_at > 0 ? nlohmann::json(job.started_at)
                            : nlohmann::json(nullptr)},
        {"finished_at",
         job.finished_at > 0 ? nlohmann::json(job.finished_at)
                             : nlohmann::json(nullptr)},
        {"error", job.error},
    };
    value["cancel_requested"] = job.cancel_requested;
    if (!job.progress.empty()) {
        try {
            value["progress"] =
                nlohmann::json::parse(job.progress);
        } catch (...) {
            value["progress"] = job.progress;
        }
    } else {
        value["progress"] = nullptr;
    }
    if (!job.result.empty()) {
        try {
            value["result"] =
                nlohmann::json::parse(job.result);
        } catch (...) {
            value["result"] = job.result;
        }
    } else {
        value["result"] = nullptr;
    }
    return dump_json(
        nlohmann::json{{"ok", true}, {"job", value}});
}

} // namespace

AsyncBackupJobs::AsyncBackupJobs(SessionStore &store,
                                 ConfigFactory config_factory,
                                 std::size_t worker_count)
    : store_(store), config_factory_(std::move(config_factory)) {
    store_.fail_interrupted_jobs();
    (void)store_.prune_finished_jobs(2000);
    recover_queued_jobs();
    const std::size_t count =
        std::max<std::size_t>(1, worker_count);
    workers_.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        workers_.emplace_back([this] { run(); });
    }
}

AsyncBackupJobs::~AsyncBackupJobs() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        cv_.notify_all();
    }
    for (std::thread &worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    std::deque<Task> remaining;
    {
        std::lock_guard lock(mutex_);
        remaining.swap(queue_);
    }
    for (const auto &task : remaining) {
        (void)store_.finish_job(
            task.job_id, false, {}, "interrupted by shutdown");
    }
}

std::string AsyncBackupJobs::submit(
    TaskType type, std::string kind, std::string request,
    std::string call_id, Task task) {
    if (kind.empty()) {
        return error_json("任务队列不可用");
    }
    task.config = config_factory_();
    const std::string id = store_.create_job(
        kind, request, store_.current_id(), call_id);
    if (id.empty()) {
        return error_json("不能记录异步任务");
    }
    task.type = type;
    task.job_id = id;
    task.call_id = std::move(call_id);
    {
        std::lock_guard lock(mutex_);
        if (stopping_) {
            (void)store_.finish_job(
                id, false, {}, "任务队列已停止");
            return error_json("任务队列已停止");
        }
        tracked_jobs_.insert(id);
        queue_.push_back(std::move(task));
    }
    cv_.notify_all();
    return dump_json(nlohmann::json{
        {"ok", true},
        {"job_id", id},
        {"status", "queued"},
    });
}

std::string AsyncBackupJobs::submit_backup(
    std::string_view kind, std::string_view call_id) {
    if (kind != "git" && kind != "btrfs" && kind != "state") {
        return error_json("kind 必须是 git、btrfs 或 state");
    }
    Task task;
    task.backup_kind = std::string(kind);
    task.locks.push_back(std::string(kind));
    return submit(
        TaskType::backup, "backup." + std::string(kind),
        nlohmann::json{{"kind", kind}}.dump(),
        std::string(call_id), std::move(task));
}

std::string AsyncBackupJobs::submit_verify(
    std::uint64_t backup_id, std::string_view call_id) {
    if (backup_id == 0) {
        return error_json("backup_id 必须是正整数");
    }
    Task task;
    task.backup_id = backup_id;
    if (const auto backup = store_.backup(backup_id)) {
        task.locks.push_back(backup->kind);
    }
    return submit(
        TaskType::verify, "backup.verify",
        nlohmann::json{{"backup_id", backup_id}}.dump(),
        std::string(call_id), std::move(task));
}

std::string AsyncBackupJobs::submit_drill(
    std::uint64_t backup_id, std::string_view call_id) {
    if (backup_id == 0) {
        return error_json("backup_id 必须是正整数");
    }
    Task task;
    task.backup_id = backup_id;
    if (const auto backup = store_.backup(backup_id)) {
        task.locks.push_back(backup->kind);
    }
    return submit(
        TaskType::drill, "backup.drill",
        nlohmann::json{{"backup_id", backup_id}}.dump(),
        std::string(call_id), std::move(task));
}

std::string AsyncBackupJobs::submit_recovery(
    std::uint64_t backup_id, std::vector<std::string> paths,
    bool all, std::string_view call_id) {
    if (backup_id == 0) {
        return error_json("backup_id 必须是正整数");
    }
    if (!all && paths.empty()) {
        return error_json("需要 paths 或 all=true");
    }
    Task task;
    task.backup_id = backup_id;
    task.paths = std::move(paths);
    task.all = all;
    task.locks = {"git", "btrfs", "state"};
    nlohmann::json request{
        {"backup_id", backup_id},
        {"paths", task.paths},
        {"all", task.all},
    };
    return submit(
        TaskType::recovery, "recovery.apply", request.dump(),
        std::string(call_id), std::move(task));
}

std::string AsyncBackupJobs::submit_state_retention(
    std::string_view call_id) {
    Task task;
    task.locks = {"state"};
    return submit(
        TaskType::state_retention, "backup.state.retention", "{}",
        std::string(call_id), std::move(task));
}

std::string AsyncBackupJobs::submit_git_history_retention(
    std::string_view call_id) {
    Task task;
    task.locks = {"git"};
    return submit(
        TaskType::git_history_retention, "backup.git.history", "{}",
        std::string(call_id), std::move(task));
}

std::string AsyncBackupJobs::poll(std::string_view job_id) {
    if (job_id.empty()) {
        return error_json("job_id 不能为空");
    }
    const auto job = store_.job(job_id);
    if (!job) {
        return error_json("找不到该任务");
    }
    return job_response(*job);
}

std::string AsyncBackupJobs::cancel(std::string_view job_id) {
    if (job_id.empty()) {
        return error_json("job_id 不能为空");
    }
    const auto job = store_.job(job_id);
    if (!job) {
        return error_json("找不到该任务");
    }
    if (job->status != "queued" && job->status != "running") {
        return dump_json(nlohmann::json{
            {"ok", true},
            {"job_id", std::string(job_id)},
            {"status", job->status},
            {"cancel_requested", job->cancel_requested},
            {"already_finished", true},
        });
    }
    if (job->status == "queued") {
        bool removed = false;
        {
            std::lock_guard lock(mutex_);
            for (auto iterator = queue_.begin();
                 iterator != queue_.end(); ++iterator) {
                if (iterator->job_id == job_id) {
                    queue_.erase(iterator);
                    removed = true;
                    break;
                }
            }
        }
        if (removed) {
            (void)store_.request_job_cancel(job_id);
            (void)store_.finish_job_cancelled(
                job_id, "cancelled by request");
            return dump_json(nlohmann::json{
                {"ok", true},
                {"job_id", std::string(job_id)},
                {"status", "cancelled"},
                {"cancel_requested", true},
            });
        }
    }
    const bool requested = store_.request_job_cancel(job_id);
    cv_.notify_all();
    const auto updated = store_.job(job_id);
    const bool finished =
        updated &&
        (updated->status == "succeeded" ||
         updated->status == "failed" ||
         updated->status == "cancelled");
    return dump_json(nlohmann::json{
        {"ok", true},
        {"job_id", std::string(job_id)},
        {"status",
         updated ? updated->status : std::string(job->status)},
        {"cancel_requested",
         updated ? updated->cancel_requested : requested},
        {"already_finished", finished},
    });
}

void AsyncBackupJobs::recover_queued_jobs() {
    std::vector<JobInfo> queued;
    try {
        queued = store_.queued_jobs(32);
    } catch (...) {
        return;
    }
    for (const JobInfo &job : queued) {
        // TL-10：先去重再解析 request/查 backup/算 config——已跟踪任务直接跳过不做任何重活
        {
            std::lock_guard lock(mutex_);
            if (stopping_ || tracked_jobs_.count(job.id) > 0) {
                continue;
            }
        }
        Task task;
        task.job_id = job.id;
        task.call_id = job.call_id;
        nlohmann::json request = nlohmann::json::object();
        try {
            if (!job.request.empty()) {
                request = nlohmann::json::parse(job.request);
            }
        } catch (...) {
            continue;
        }
        if (!request.is_object()) {
            continue;
        }
        const auto read_backup_id = [&]() -> std::uint64_t {
            if (request.contains("backup_id") &&
                request["backup_id"].is_number_integer()) {
                const auto value =
                    request["backup_id"].get<std::int64_t>();
                if (value > 0) {
                    return static_cast<std::uint64_t>(value);
                }
            }
            return 0;
        };
        if (job.kind == "backup.verify" ||
            job.kind == "backup.drill") {
            task.type = job.kind == "backup.verify"
                            ? TaskType::verify
                            : TaskType::drill;
            task.backup_id = read_backup_id();
            if (task.backup_id == 0) {
                continue;
            }
            if (const auto backup = store_.backup(task.backup_id)) {
                task.locks.push_back(backup->kind);
            }
        } else if (job.kind == "recovery.apply") {
            task.type = TaskType::recovery;
            task.backup_id = read_backup_id();
            task.all = request.value("all", false);
            if (request.contains("paths") &&
                request["paths"].is_array()) {
                for (const auto &path : request["paths"]) {
                    if (path.is_string()) {
                        task.paths.push_back(path.get<std::string>());
                    }
                }
            }
            if (task.backup_id == 0 ||
                (!task.all && task.paths.empty())) {
                continue;
            }
            task.locks = {"git", "btrfs", "state"};
        } else if (job.kind == "backup.state.retention") {
            task.type = TaskType::state_retention;
            task.locks = {"state"};
        } else if (job.kind == "backup.git.history") {
            task.type = TaskType::git_history_retention;
            task.locks = {"git"};
        } else if (job.kind.starts_with("backup.")) {
            task.type = TaskType::backup;
            task.backup_kind = job.kind.substr(7);
            if (task.backup_kind != "git" &&
                task.backup_kind != "btrfs" &&
                task.backup_kind != "state") {
                continue;
            }
            task.locks.push_back(task.backup_kind);
        } else {
            continue;
        }
        bool reserved = false;
        {
            std::lock_guard lock(mutex_);
            if (stopping_) return;
            if (tracked_jobs_.insert(job.id).second) {
                reserved = true;
            }
        }
        if (!reserved) continue;
        // 去重占位成功后才计算配置（昂贵操作）
        task.config = config_factory_();
        bool added = false;
        {
            std::lock_guard lock(mutex_);
            if (!stopping_) {
                queue_.push_back(std::move(task));
                added = true;
            } else {
                tracked_jobs_.erase(job.id);
            }
        }
        if (added) {
            cv_.notify_all();
        }
    }
}

bool AsyncBackupJobs::task_from_job(const JobInfo &job, Task &task) {
    task = Task{};
    task.job_id = job.id;
    task.call_id = job.call_id;
    nlohmann::json request = nlohmann::json::object();
    try {
        if (!job.request.empty()) {
            request = nlohmann::json::parse(job.request);
        }
    } catch (...) {
        return false;
    }
    if (!request.is_object()) {
        return false;
    }
    const auto read_backup_id = [&]() -> std::uint64_t {
        if (request.contains("backup_id") &&
            request["backup_id"].is_number_integer()) {
            const auto value = request["backup_id"].get<std::int64_t>();
            if (value > 0) {
                return static_cast<std::uint64_t>(value);
            }
        }
        return 0;
    };
    if (job.kind == "backup.verify" || job.kind == "backup.drill") {
        task.type = job.kind == "backup.verify" ? TaskType::verify
                                                : TaskType::drill;
        task.backup_id = read_backup_id();
        if (task.backup_id == 0) {
            return false;
        }
        if (const auto backup = store_.backup(task.backup_id)) {
            task.locks.push_back(backup->kind);
        }
    } else if (job.kind == "recovery.apply") {
        task.type = TaskType::recovery;
        task.backup_id = read_backup_id();
        task.all = request.value("all", false);
        if (request.contains("paths") && request["paths"].is_array()) {
            for (const auto &path : request["paths"]) {
                if (path.is_string()) {
                    task.paths.push_back(path.get<std::string>());
                }
            }
        }
        if (task.backup_id == 0 || (!task.all && task.paths.empty())) {
            return false;
        }
        task.locks = {"git", "btrfs", "state"};
    } else if (job.kind == "backup.state.retention") {
        task.type = TaskType::state_retention;
        task.locks = {"state"};
    } else if (job.kind == "backup.git.history") {
        task.type = TaskType::git_history_retention;
        task.locks = {"git"};
    } else if (job.kind.starts_with("backup.")) {
        task.type = TaskType::backup;
        task.backup_kind = job.kind.substr(7);
        if (task.backup_kind != "git" &&
            task.backup_kind != "btrfs" &&
            task.backup_kind != "state") {
            return false;
        }
        task.locks.push_back(task.backup_kind);
    } else {
        return false;
    }
    return true;
}

std::string AsyncBackupJobs::retry(std::string_view job_id) {
    if (job_id.empty()) {
        return error_json("job_id 不能为空");
    }
    const auto job = store_.job(job_id);
    if (!job) {
        return error_json("找不到该任务");
    }
    if (job->status != "failed" && job->status != "cancelled") {
        return error_json("只能重试 failed 或 cancelled 任务");
    }
    Task task;
    if (!task_from_job(*job, task)) {
        return error_json("不支持重试该任务类型");
    }
    return submit(task.type, job->kind, job->request, job->call_id,
                  std::move(task));
}

void AsyncBackupJobs::run() {
    for (;;) {
        recover_queued_jobs();
        Task task;
        {
            std::unique_lock lock(mutex_);
            cv_.wait_for(lock, std::chrono::milliseconds(1500), [&] {
                if (stopping_) {
                    return true;
                }
                for (const Task &candidate : queue_) {
                    bool available = true;
                    for (const std::string &key : candidate.locks) {
                        if (busy_locks_.contains(key)) {
                            available = false;
                            break;
                        }
                    }
                    if (available) {
                        return true;
                    }
                }
                return false;
            });
            if (stopping_) {
                return;
            }
            auto selected = queue_.end();
            for (auto iterator = queue_.begin();
                 iterator != queue_.end(); ++iterator) {
                bool available = true;
                for (const std::string &key : iterator->locks) {
                    if (busy_locks_.contains(key)) {
                        available = false;
                        break;
                    }
                }
                if (available) {
                    selected = iterator;
                    break;
                }
            }
            if (selected == queue_.end()) {
                continue;
            }
            task = std::move(*selected);
            queue_.erase(selected);
            for (const std::string &key : task.locks) {
                busy_locks_.insert(key);
            }
        }
        struct Lease {
            AsyncBackupJobs *self = nullptr;
            std::vector<std::string> keys;
            ~Lease() {
                if (self == nullptr) {
                    return;
                }
                std::lock_guard lock(self->mutex_);
                for (const std::string &key : keys) {
                    self->busy_locks_.erase(key);
                }
                self->cv_.notify_all();
            }
        } lease{this, task.locks};
        if (const auto current = store_.job(task.job_id);
            current && current->cancel_requested) {
            (void)store_.finish_job_cancelled(
                task.job_id, "cancelled before start");
            continue;
        }
        if (!store_.claim_job(task.job_id)) {
            continue;
        }
        if (const auto current = store_.job(task.job_id);
            current && current->cancel_requested) {
            (void)store_.finish_job_cancelled(
                task.job_id, "cancelled before work");
            continue;
        }
        std::atomic<bool> heartbeat_stop{false};
        std::thread heartbeat([this, &task, &heartbeat_stop] {
            for (;;) {
                for (int tick = 0; tick < 100 && !heartbeat_stop.load();
                     ++tick) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(100));
                }
                if (heartbeat_stop.load()) {
                    return;
                }
                (void)store_.renew_job_lease(task.job_id, 60000);
            }
        });
        JobObserver observer;
        observer.progress =
            [this, &task](std::string_view stage, int percent) {
                nlohmann::json progress{
                    {"stage", stage},
                    {"percent", percent},
                };
                (void)store_.set_job_progress(
                    task.job_id, progress.dump());
            };
        observer.cancelled = [this, &task]() {
            const auto current = store_.job(task.job_id);
            return current && current->cancel_requested;
        };
        (void)store_.set_job_progress(
            task.job_id,
            nlohmann::json{{"stage", "running"}, {"percent", 5}}
                .dump());
        std::string result;
        std::string error;
        bool ok = true;
        try {
            switch (task.type) {
                case TaskType::backup:
                    result = backup_run_json(
                        store_, task.config, task.backup_kind,
                        task.call_id, &observer);
                    break;
                case TaskType::verify:
                    result = backup_verify_json(
                        store_, task.config, task.backup_id,
                        &observer);
                    break;
                case TaskType::drill:
                    result = backup_drill_json(
                        store_, task.config, task.backup_id,
                        &observer);
                    break;
                case TaskType::recovery:
                    result = recovery_apply_json(
                        store_, task.config, task.backup_id,
                        task.paths, task.all, task.call_id,
                        &observer);
                    break;
                case TaskType::state_retention:
                    result = prune_state_backups_json(store_);
                    break;
                case TaskType::git_history_retention:
                    result =
                        retain_git_history_json(store_, task.config);
                    break;
            }
        } catch (const std::exception &exception) {
            ok = false;
            error = exception.what();
        } catch (...) {
            ok = false;
            error = "异步任务发生未知错误";
        }
        heartbeat_stop.store(true);
        if (heartbeat.joinable()) {
            heartbeat.join();
        }
        bool cancelled = false;
        if (!result.empty()) {
            try {
                const auto parsed = nlohmann::json::parse(result);
                if (parsed.is_object()) {
                    cancelled =
                        parsed.value("cancelled", false);
                }
                if (parsed.is_object() && parsed.contains("ok") &&
                    parsed["ok"].is_boolean() &&
                    !parsed["ok"].get<bool>()) {
                    ok = false;
                    error = parsed.value("error", std::string{});
                }
            } catch (...) {
            }
        }
        constexpr std::size_t max_job_result_bytes = 8u * 1024u * 1024u;
        if (result.size() > max_job_result_bytes) {
            // TL-10：超 8MiB 结果写入 artifact blob 并在 jobs.result 存引用描述，绝不丢弃结果或误标失败
            const std::size_t orig_bytes = result.size();
            auto stored = store_.put_artifact(result, "application/json");
            if (stored) {
                result = nlohmann::json{
                    {"ok", ok},
                    {"stored_as_artifact", stored->id},
                    {"result_bytes", orig_bytes},
                    {"note", "完整结果已保存为 artifact，用 artifact_read 分段读取"}
                }.dump();
            } else {
                ok = false;
                error = "任务结果超过 8 MiB 且存 artifact 失败";
                result.clear();
            }
        }
        if (cancelled) {
            (void)store_.finish_job_cancelled(
                task.job_id,
                error.empty() ? std::string("任务已取消") : error);
        } else {
            if (!store_.finish_job(task.job_id, ok, result, error)) {
                (void)store_.finish_job(
                    task.job_id, false, {},
                    "任务结果无法持久化或被拒绝");
            }
        }
        (void)store_.prune_finished_jobs(2000);
    }
}

} // namespace jing
