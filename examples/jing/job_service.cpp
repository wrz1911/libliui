#include "job_service.hpp"

#include "backup_agent.hpp"
#include "session_store.hpp"

#include <chrono>
#include <exception>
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
                                 ConfigFactory config_factory)
    : store_(store), config_factory_(std::move(config_factory)) {
    store_.fail_interrupted_jobs();
    (void)store_.prune_finished_jobs(2000);
    worker_ = std::thread([this] { run(); });
}

AsyncBackupJobs::~AsyncBackupJobs() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        cv_.notify_all();
    }
    if (worker_.joinable()) {
        worker_.join();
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
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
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
    nlohmann::json request{
        {"backup_id", backup_id},
        {"paths", task.paths},
        {"all", task.all},
    };
    return submit(
        TaskType::recovery, "recovery.apply", request.dump(),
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

void AsyncBackupJobs::run() {
    for (;;) {
        Task task;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [&] {
                return stopping_ || !queue_.empty();
            });
            if (stopping_) {
                return;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        if (!store_.start_job(task.job_id)) {
            continue;
        }
        std::string result;
        std::string error;
        bool ok = true;
        try {
            switch (task.type) {
                case TaskType::backup:
                    result = backup_run_json(
                        store_, task.config, task.backup_kind,
                        task.call_id);
                    break;
                case TaskType::verify:
                    result = backup_verify_json(
                        store_, task.config, task.backup_id);
                    break;
                case TaskType::drill:
                    result = backup_drill_json(
                        store_, task.config, task.backup_id);
                    break;
                case TaskType::recovery:
                    result = recovery_apply_json(
                        store_, task.config, task.backup_id,
                        task.paths, task.all, task.call_id);
                    break;
            }
        } catch (const std::exception &exception) {
            ok = false;
            error = exception.what();
        } catch (...) {
            ok = false;
            error = "异步任务发生未知错误";
        }
        if (ok && !result.empty()) {
            try {
                const auto parsed = nlohmann::json::parse(result);
                if (parsed.is_object() && parsed.contains("ok") &&
                    parsed["ok"].is_boolean() &&
                    !parsed["ok"].get<bool>()) {
                    ok = false;
                    error = parsed.value("error", std::string{});
                }
            } catch (...) {
            }
        }
        (void)store_.finish_job(task.job_id, ok, result, error);
        (void)store_.prune_finished_jobs(2000);
    }
}

} // namespace jing
