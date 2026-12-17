#include "agent.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/net/http.hpp"
#include "libliui/unix/unix.hpp"

namespace jing {
namespace {

constexpr std::size_t max_tool_output_chars = 24000;

std::string truncate_text(std::string_view text, std::size_t limit) {
    if (text.size() <= limit) {
        return std::string(text);
    }
    std::string result(text.substr(0, limit));
    result += "\n[输出已截断]";
    return result;
}

std::string shell_result_text(
    const libliui::native::RunResult &result) {
    std::string text;
    text += "exit_code: ";
    text += std::to_string(result.exit_code);
    if (result.term_signal != 0) {
        text += "\nterm_signal: ";
        text += std::to_string(result.term_signal);
    }
    text += "\ntimed_out: ";
    text += result.timed_out ? "true" : "false";
    text += "\ntruncated: ";
    text += result.truncated ? "true" : "false";
    text += "\nstdout:\n";
    text += truncate_text(result.stdout_text, max_tool_output_chars);
    text += "\nstderr:\n";
    text += truncate_text(result.stderr_text, max_tool_output_chars);
    return text;
}

std::string running_job_text(std::string_view job_id,
                             std::string_view stdout_text,
                             std::string_view stderr_text) {
    std::string text = "status: running\njob_id: ";
    text += job_id;
    text += "\nstdout:\n";
    text += truncate_text(stdout_text, max_tool_output_chars);
    text += "\nstderr:\n";
    text += truncate_text(stderr_text, max_tool_output_chars);
    text += "\nCall shell_poll with this job_id to observe new output, "
            "or shell_stop to interrupt it.";
    return text;
}

nlohmann::json tools_description() {
    nlohmann::json shell;
    shell["name"] = "shell";
    shell["description"] =
        "Start a command with the current user's native shell and "
        "observe it for a short time. If it is still running, the result "
        "contains status: running and a job_id; you MUST continue with "
        "shell_poll until it finishes, or use shell_stop if the output "
        "shows it is going off track. The command uses shell -c semantics "
        "and requires explicit user approval.";
    shell["parameters"] = {
        {"type", "object"},
        {"properties",
         {{"command",
           {{"type", "string"},
            {"description", "The shell command to execute."}}},
          {"observe_ms",
           {{"type", "integer"},
            {"description",
             "How long to wait before returning a running job; defaults "
             "to the application setting."}}}}},
        {"required", nlohmann::json::array({"command"})},
    };

    nlohmann::json poll;
    poll["name"] = "shell_poll";
    poll["description"] =
        "Poll a running shell job for new stdout/stderr and status. "
        "Returns final output once the job exits. Use this instead of "
        "waiting for a long command to finish.";
    poll["parameters"] = {
        {"type", "object"},
        {"properties",
         {{"job_id",
           {{"type", "string"},
            {"description", "The job_id returned by shell."}}},
          {"wait_ms",
           {{"type", "integer"},
            {"description",
             "Maximum time to wait for new output or exit."}}}}},
        {"required", nlohmann::json::array({"job_id"})},
    };

    nlohmann::json stop;
    stop["name"] = "shell_stop";
    stop["description"] =
        "Stop a running shell job and return its partial/final state. "
        "Use when live output shows the command is deviating from the "
        "wish.";
    stop["parameters"] = {
        {"type", "object"},
        {"properties",
         {{"job_id",
           {{"type", "string"},
            {"description", "The job_id to stop."}}}}},
        {"required", nlohmann::json::array({"job_id"})},
    };

    return nlohmann::json::array({
        {{"type", "function"}, {"function", shell}},
        {{"type", "function"}, {"function", poll}},
        {{"type", "function"}, {"function", stop}},
    });
}

std::string response_content(const nlohmann::json &message) {
    if (!message.contains("content") || message["content"].is_null() ||
        !message["content"].is_string()) {
        return {};
    }
    return message["content"].get<std::string>();
}

bool is_ok_status(std::uint32_t status) {
    return status >= 200 && status < 300;
}

} // namespace

std::expected<nlohmann::json, std::string>
perform_openai(const AgentSettings &settings,
               const nlohmann::json &request) {
    if (settings.api_key.empty()) {
        return std::unexpected(
            "未配置模型 API key：请设置 JING_API_KEY 或 "
            "DEEPSEEK_API_KEY");
    }
    if (settings.endpoint.empty() || settings.model.empty()) {
        return std::unexpected("模型 endpoint 或 model 未配置");
    }
    std::string body;
    try {
        body = request.dump();
    } catch (const std::exception &error) {
        return std::unexpected(std::string("序列化模型请求失败: ") +
                               error.what());
    }
    libliui::net::Request http;
    http.method = "POST";
    http.url = settings.endpoint;
    http.headers = "Content-Type: application/json\r\n";
    http.headers += "Authorization: Bearer ";
    http.headers += settings.api_key;
    http.headers += "\r\n";
    http.body = std::move(body);
    http.timeout_ms = settings.http_timeout_ms;
    http.follow_redirects = false;
    auto response = libliui::net::perform(http);
    if (!response) {
        return std::unexpected("模型请求失败: " +
                               std::string(response.error().message));
    }
    if (!is_ok_status(response->status_code)) {
        return std::unexpected(
            "模型 API 返回 HTTP " +
            std::to_string(response->status_code) + ": " +
            truncate_text(response->body, 2000));
    }
    try {
        return nlohmann::json::parse(response->body);
    } catch (const std::exception &error) {
        return std::unexpected(std::string("模型响应不是合法 JSON: ") +
                               error.what());
    }
}

struct Agent::ShellJob {
    std::string id;
    std::string command;
    std::mutex mutex;
    std::condition_variable cv;
    std::string pending_stdout;
    std::string pending_stderr;
    bool finished = false;
    bool stop_requested = false;
    std::expected<libliui::native::RunResult, std::string> result;
    std::jthread worker;
};

Agent::Agent(AgentSettings settings, ModelFn model, ApprovalFn approval,
             EventFn event, ShellRunner shell)
    : settings_(std::move(settings)), model_(std::move(model)),
      approval_(std::move(approval)), event_(std::move(event)),
      shell_(std::move(shell)) {}

Agent::~Agent() { cleanup_jobs(); }

void Agent::emit(AgentEventKind kind, std::string title,
                 std::string text) const {
    if (!event_) {
        return;
    }
    std::lock_guard lock(event_mutex_);
    event_(AgentEvent{kind, std::move(title), std::move(text)});
}

void Agent::stop_all_shells() {
    std::lock_guard lock(jobs_mutex_);
    for (auto &[id, job] : jobs_) {
        {
            std::lock_guard job_lock(job->mutex);
            job->stop_requested = true;
        }
        job->cv.notify_all();
    }
}

std::shared_ptr<Agent::ShellJob>
Agent::find_job(std::string_view id) {
    std::lock_guard lock(jobs_mutex_);
    const auto found = jobs_.find(std::string(id));
    return found == jobs_.end() ? nullptr : found->second;
}

std::vector<std::string> Agent::running_job_ids() {
    std::lock_guard lock(jobs_mutex_);
    std::vector<std::string> ids;
    for (const auto &entry : jobs_) {
        ids.push_back(entry.first);
    }
    return ids;
}

void Agent::cleanup_jobs() {
    std::vector<std::shared_ptr<ShellJob>> jobs;
    {
        std::lock_guard lock(jobs_mutex_);
        for (auto &[id, job] : jobs_) {
            {
                std::lock_guard job_lock(job->mutex);
                job->stop_requested = true;
            }
            job->cv.notify_all();
            jobs.push_back(job);
        }
        jobs_.clear();
    }
    for (const auto &job : jobs) {
        if (job->worker.joinable()) {
            job->worker.join();
        }
    }
}

std::string Agent::run_shell(std::string_view arguments) {
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(arguments);
    } catch (const std::exception &error) {
        return std::string("无效的 shell 工具参数: ") + error.what();
    }
    if (!parsed.is_object() || !parsed.contains("command") ||
        !parsed["command"].is_string()) {
        return "shell 工具需要字符串参数 command";
    }
    const std::string command = parsed["command"].get<std::string>();
    if (command.empty()) {
        return "拒绝执行空的 shell 命令";
    }
    std::uint32_t observe_ms = settings_.shell_observe_ms;
    if (parsed.contains("observe_ms")) {
        if (!parsed["observe_ms"].is_number_integer()) {
            return "observe_ms 必须是整数";
        }
        const auto value = parsed["observe_ms"].get<std::int64_t>();
        if (value < 0 || value > 5000) {
            return "observe_ms 超出范围";
        }
        observe_ms = static_cast<std::uint32_t>(value);
    }
    if (approval_ && !approval_(command)) {
        return "用户拒绝执行此命令。";
    }
    if (cancelled_.load()) {
        return "操作已取消。";
    }
    auto job = std::make_shared<ShellJob>();
    job->id = "shell-" + std::to_string(next_job_id_++);
    job->command = command;
    {
        std::lock_guard lock(jobs_mutex_);
        jobs_[job->id] = job;
    }
    job->worker = std::jthread([this, raw = job.get()]() {
        ShellJob *job = raw;
        const auto stream =
            [this, job](bool stderr, std::string_view chunk) -> bool {
                if (chunk.empty()) {
                    return true;
                }
                {
                    std::lock_guard lock(job->mutex);
                    if (job->stop_requested || cancelled_.load()) {
                        return false;
                    }
                    (stderr ? job->pending_stderr : job->pending_stdout)
                        .append(chunk);
                }
                job->cv.notify_all();
                emit(AgentEventKind::tool_output,
                     stderr ? "stderr" : "stdout", std::string(chunk));
                return true;
            };
        const auto continue_run = [this, job]() -> bool {
            std::lock_guard lock(job->mutex);
            return !job->stop_requested && !cancelled_.load();
        };
        std::expected<libliui::native::RunResult, std::string> result;
        if (shell_) {
            result = shell_(job->command, settings_.shell_timeout_ms,
                            stream, continue_run);
        } else {
            auto local = libliui::native::shell_run_stream(
                job->command, settings_.shell_timeout_ms, stream,
                continue_run);
            if (!local) {
                result = std::unexpected(
                    std::string(local.error().message));
            } else {
                result = std::move(*local);
            }
        }
        {
            std::lock_guard lock(job->mutex);
            job->result = std::move(result);
            job->finished = true;
        }
        job->cv.notify_all();
    });
    std::unique_lock lock(job->mutex);
    job->cv.wait_for(lock, std::chrono::milliseconds(observe_ms),
                     [&] { return job->finished; });
    if (job->finished) {
        auto result = job->result;
        lock.unlock();
        {
            std::lock_guard jobs_lock(jobs_mutex_);
            jobs_.erase(job->id);
        }
        if (!result) {
            return "shell 执行失败: " + result.error();
        }
        return shell_result_text(*result);
    }
    std::string out = std::move(job->pending_stdout);
    job->pending_stdout.clear();
    std::string err = std::move(job->pending_stderr);
    job->pending_stderr.clear();
    lock.unlock();
    return running_job_text(job->id, out, err);
}

std::string Agent::poll_shell(std::string_view arguments) {
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(arguments);
    } catch (const std::exception &error) {
        return std::string("无效的 shell_poll 参数: ") + error.what();
    }
    if (!parsed.is_object() || !parsed.contains("job_id") ||
        !parsed["job_id"].is_string()) {
        return "shell_poll 需要字符串参数 job_id";
    }
    std::uint32_t wait_ms = settings_.shell_poll_wait_ms;
    if (parsed.contains("wait_ms")) {
        if (!parsed["wait_ms"].is_number_integer()) {
            return "wait_ms 必须是整数";
        }
        const auto value = parsed["wait_ms"].get<std::int64_t>();
        if (value < 0 || value > 5000) {
            return "wait_ms 超出范围";
        }
        wait_ms = static_cast<std::uint32_t>(value);
    }
    const std::string job_id = parsed["job_id"].get<std::string>();
    auto job = find_job(job_id);
    if (!job) {
        return "未知 job_id: " + job_id;
    }
    std::unique_lock lock(job->mutex);
    job->cv.wait_for(
        lock, std::chrono::milliseconds(wait_ms), [&] {
            return job->finished || !job->pending_stdout.empty() ||
                   !job->pending_stderr.empty();
        });
    if (job->finished) {
        auto result = job->result;
        const bool stopped = job->stop_requested;
        lock.unlock();
        {
            std::lock_guard jobs_lock(jobs_mutex_);
            jobs_.erase(job->id);
        }
        if (!result) {
            return "shell 执行失败: " + result.error();
        }
        return std::string(stopped ? "cancelled: true\n" : "") +
               shell_result_text(*result);
    }
    std::string out = std::move(job->pending_stdout);
    job->pending_stdout.clear();
    std::string err = std::move(job->pending_stderr);
    job->pending_stderr.clear();
    lock.unlock();
    return running_job_text(job_id, out, err);
}

std::string Agent::stop_shell(std::string_view arguments) {
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(arguments);
    } catch (const std::exception &error) {
        return std::string("无效的 shell_stop 参数: ") + error.what();
    }
    if (!parsed.is_object() || !parsed.contains("job_id") ||
        !parsed["job_id"].is_string()) {
        return "shell_stop 需要字符串参数 job_id";
    }
    const std::string job_id = parsed["job_id"].get<std::string>();
    auto job = find_job(job_id);
    if (!job) {
        return "未知 job_id: " + job_id;
    }
    {
        std::lock_guard lock(job->mutex);
        job->stop_requested = true;
    }
    job->cv.notify_all();
    std::unique_lock lock(job->mutex);
    job->cv.wait_for(lock, std::chrono::milliseconds(2000),
                     [&] { return job->finished; });
    if (!job->finished) {
        return "status: stopping\njob_id: " + job_id;
    }
    auto result = job->result;
    lock.unlock();
    {
        std::lock_guard jobs_lock(jobs_mutex_);
        jobs_.erase(job->id);
    }
    if (!result) {
        return "shell 执行失败: " + result.error();
    }
    return std::string("cancelled: true\n") + shell_result_text(*result);
}

std::string Agent::run_tool(std::string_view name,
                            std::string_view arguments) {
    if (name == "shell") {
        return run_shell(arguments);
    }
    if (name == "shell_poll") {
        return poll_shell(arguments);
    }
    if (name == "shell_stop") {
        return stop_shell(arguments);
    }
    return "不支持的工具: " +
           (name.empty() ? std::string{"<empty>"} : std::string(name));
}

bool Agent::run_turn(std::string_view wish) {
    const bool result = run_turn_impl(wish);
    cleanup_jobs();
    return result;
}

bool Agent::run_turn_impl(std::string_view wish) {
    if (cancelled_.load()) {
        emit(AgentEventKind::error, "景", "操作已取消");
        emit(AgentEventKind::turn_finished, "景", {});
        return false;
    }
    history_.push_back({{"role", "user"},
                        {"content", std::string(wish)}});
    const nlohmann::json tools = tools_description();
    for (std::size_t step = 0; step < settings_.max_steps; ++step) {
        if (cancelled_.load()) {
            emit(AgentEventKind::error, "景", "操作已取消");
            emit(AgentEventKind::turn_finished, "景", {});
            return false;
        }
        nlohmann::json messages = nlohmann::json::array();
        messages.push_back({{"role", "system"},
                            {"content", settings_.system_prompt}});
        for (const auto &message : history_) {
            messages.push_back(message);
        }
        nlohmann::json request = {
            {"model", settings_.model},
            {"messages", std::move(messages)},
            {"tools", tools},
            {"tool_choice", "auto"},
            {"stream", false},
        };
        auto response = model_(request);
        if (!response) {
            emit(AgentEventKind::error, "景",
                 response.error().empty() ? "模型请求失败"
                                          : response.error());
            emit(AgentEventKind::turn_finished, "景", {});
            return false;
        }
        if (!response->is_object() ||
            !response->contains("choices") ||
            !(*response)["choices"].is_array() ||
            (*response)["choices"].empty() ||
            !(*response)["choices"][0].is_object() ||
            !(*response)["choices"][0].contains("message") ||
            !(*response)["choices"][0]["message"].is_object()) {
            emit(AgentEventKind::error, "景",
                 "模型响应缺少 choices[0].message");
            emit(AgentEventKind::turn_finished, "景", {});
            return false;
        }
        const nlohmann::json &message =
            (*response)["choices"][0]["message"];
        history_.push_back(message);
        const std::string content = response_content(message);
        if (!content.empty()) {
            emit(AgentEventKind::assistant_message, "景", content);
        }
        if (!message.contains("tool_calls") ||
            !message["tool_calls"].is_array() ||
            message["tool_calls"].empty()) {
            const std::vector<std::string> running = running_job_ids();
            if (!running.empty()) {
                std::string reminder =
                    "仍有运行中的 shell 任务：";
                for (const std::string &id : running) {
                    reminder += id;
                    reminder += ' ';
                }
                reminder += "。请使用 shell_poll 继续监控，直到 finished，"
                            "或者使用 shell_stop 停止后再结束本轮。";
                history_.push_back(
                    {{"role", "user"}, {"content", reminder}});
                continue;
            }
            emit(AgentEventKind::turn_finished, "景", {});
            return true;
        }
        for (const auto &call : message["tool_calls"]) {
            if (!call.is_object() || !call.contains("function") ||
                !call["function"].is_object()) {
                emit(AgentEventKind::error, "景",
                     "模型返回了无效的工具调用");
                continue;
            }
            const nlohmann::json &function = call["function"];
            const std::string name =
                function.value("name", std::string{});
            const std::string call_id =
                call.value("id", std::string{"call"});
            std::string arguments;
            if (function.contains("arguments")) {
                if (function["arguments"].is_string()) {
                    arguments =
                        function["arguments"].get<std::string>();
                } else {
                    arguments = function["arguments"].dump();
                }
            }
            emit(AgentEventKind::tool_call, name.empty() ? "tool" : name,
                 arguments);
            const std::string result = run_tool(name, arguments);
            history_.push_back({
                {"role", "tool"},
                {"tool_call_id", call_id},
                {"content", result},
            });
            emit(AgentEventKind::tool_result,
                 name.empty() ? "tool" : name, result);
            if (cancelled_.load()) {
                emit(AgentEventKind::error, "景", "操作已取消");
                emit(AgentEventKind::turn_finished, "景", {});
                return false;
            }
        }
    }
    emit(AgentEventKind::error, "景", "已达到最大工具调用步数");
    emit(AgentEventKind::turn_finished, "景", {});
    return false;
}

} // namespace jing
