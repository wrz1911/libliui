#include "agent.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <utility>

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

nlohmann::json tools_description() {
    return nlohmann::json::array({
        {{"type", "function"},
         {"function",
          {{"name", "shell"},
           {"description",
            "Run a command with the current user's native shell on the "
            "current Linux/UNIX target. The command uses shell -c "
            "semantics, can modify files or start processes, and is "
            "subject to explicit user approval by the application."},
           {"parameters",
            {{"type", "object"},
             {"properties",
              {{"command",
                {{"type", "string"},
                 {"description",
                  "The shell command to execute."}}}}},
             {"required", nlohmann::json::array({"command"})}}}}}},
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

Agent::Agent(AgentSettings settings, ModelFn model, ApprovalFn approval,
             EventFn event, ShellRunner shell)
    : settings_(std::move(settings)), model_(std::move(model)),
      approval_(std::move(approval)), event_(std::move(event)),
      shell_(std::move(shell)) {}

void Agent::emit(AgentEventKind kind, std::string title,
                 std::string text) const {
    if (event_) {
        event_(AgentEvent{kind, std::move(title), std::move(text)});
    }
}

std::string Agent::run_shell_tool(std::string_view arguments) {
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
    if (approval_ && !approval_(command)) {
        return "用户拒绝执行此命令。";
    }
    if (cancelled_.load()) {
        return "操作已取消。";
    }
    std::expected<libliui::native::RunResult, std::string> result;
    const auto stream = [this](bool stderr, std::string_view chunk) {
        if (cancelled_.load() || chunk.empty()) {
            return;
        }
        emit(AgentEventKind::tool_output,
             stderr ? "stderr" : "stdout", std::string(chunk));
    };
    if (shell_) {
        result = shell_(command, settings_.shell_timeout_ms, stream);
    } else {
        auto local = libliui::native::shell_run_stream(
            command, settings_.shell_timeout_ms, stream);
        if (!local) {
            result = std::unexpected(
                std::string(local.error().message));
        } else {
            result = std::move(*local);
        }
    }
    if (!result) {
        return std::string("shell 执行失败: ") + result.error();
    }
    return shell_result_text(*result);
}

bool Agent::run_turn(std::string_view wish) {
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
            std::string result;
            if (name != "shell") {
                result = "不支持的工具: " +
                         (name.empty() ? std::string{"<empty>"} : name);
            } else {
                result = run_shell_tool(arguments);
            }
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
