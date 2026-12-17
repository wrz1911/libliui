#pragma once

#include <atomic>
#include <cstdint>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "libliui/unix/unix.hpp"

namespace jing {

struct AgentSettings {
    std::string endpoint = "https://api.deepseek.com/chat/completions";
    std::string model = "deepseek-chat";
    std::string api_key;
    std::string system_prompt;
    std::uint32_t shell_timeout_ms = 30000;
    std::uint32_t http_timeout_ms = 120000;
    std::size_t max_steps = 8;
};

enum class AgentEventKind {
    assistant_message,
    tool_call,
    tool_output,
    tool_result,
    error,
    turn_finished,
};

struct AgentEvent {
    AgentEventKind kind = AgentEventKind::turn_finished;
    std::string title;
    std::string text;
};

using ApprovalFn = std::function<bool(std::string_view command)>;
using EventFn = std::function<void(const AgentEvent &event)>;
using ModelFn = std::function<std::expected<nlohmann::json, std::string>(
    const nlohmann::json &request)>;
using ShellStream = std::function<void(bool stderr,
                                       std::string_view chunk)>;
using ShellRunner =
    std::function<std::expected<libliui::native::RunResult, std::string>(
        std::string_view command, std::uint32_t timeout_ms,
        ShellStream stream)>;

/*
 * OpenAI-compatible chat-completions request. The caller owns endpoint/model/
 * key settings; this function only performs one HTTP request.
 */
[[nodiscard]] std::expected<nlohmann::json, std::string>
perform_openai(const AgentSettings &settings,
               const nlohmann::json &request);

/*
 * Synchronous minimal Agent loop. It is intended to run on a worker thread;
 * the UI must marshal events and approvals to its own thread.
 */
class Agent {
public:
    Agent(AgentSettings settings, ModelFn model, ApprovalFn approval,
          EventFn event, ShellRunner shell = {});

    Agent(const Agent &) = delete;
    Agent &operator=(const Agent &) = delete;

    [[nodiscard]] bool run_turn(std::string_view wish);

    void cancel() noexcept { cancelled_.store(true); }
    [[nodiscard]] bool cancelled() const noexcept {
        return cancelled_.load();
    }
    [[nodiscard]] const nlohmann::json &history() const noexcept {
        return history_;
    }
    bool set_history(const nlohmann::json &history) {
        if (!history.is_array()) {
            return false;
        }
        history_ = history;
        return true;
    }

private:
    void emit(AgentEventKind kind, std::string title, std::string text) const;
    [[nodiscard]] std::string run_shell_tool(std::string_view arguments);

    AgentSettings settings_;
    ModelFn model_;
    ApprovalFn approval_;
    EventFn event_;
    ShellRunner shell_;
    nlohmann::json history_ = nlohmann::json::array();
    std::atomic_bool cancelled_{false};
};

} // namespace jing
