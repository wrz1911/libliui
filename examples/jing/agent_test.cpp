#include "agent.hpp"

#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

std::string tool_content(const nlohmann::json &request) {
    const auto &messages = request.at("messages");
    if (!messages.is_array() || messages.empty()) {
        return {};
    }
    const auto &last = messages.back();
    if (!last.is_object() || last.value("role", "") != "tool") {
        return {};
    }
    return last.value("content", "");
}

nlohmann::json assistant_text_response(std::string text) {
    nlohmann::json message;
    message["role"] = "assistant";
    message["content"] = std::move(text);
    nlohmann::json response;
    response["choices"] =
        nlohmann::json::array({nlohmann::json{{"message", message}}});
    return response;
}

nlohmann::json assistant_shell_response(std::string id,
                                        std::string command) {
    nlohmann::json arguments;
    arguments["command"] = std::move(command);
    nlohmann::json function;
    function["name"] = "shell";
    function["arguments"] = arguments.dump();
    nlohmann::json call;
    call["id"] = std::move(id);
    call["type"] = "function";
    call["function"] = std::move(function);
    nlohmann::json message;
    message["role"] = "assistant";
    message["content"] = "";
    message["tool_calls"] =
        nlohmann::json::array({std::move(call)});
    nlohmann::json response;
    response["choices"] =
        nlohmann::json::array({nlohmann::json{{"message", message}}});
    return response;
}

} // namespace

int main() {
    jing::AgentSettings settings;
    settings.model = "fake-model";
    settings.system_prompt = "native test";
    settings.api_key = "test-only";

    std::vector<std::string> approved;
    std::vector<jing::AgentEvent> events;
    int calls = 0;
    auto model = [&](const nlohmann::json &request)
        -> std::expected<nlohmann::json, std::string> {
        ++calls;
        const auto &messages = request.at("messages");
        check(!messages.empty(), "request contains messages");
        if (!messages.empty()) {
            check(messages.front().value("role", "") == "system",
                  "request system message first");
            check(messages.front().value("content", "") == "native test",
                  "request uses provided system prompt");
        }
        check(request.contains("tools"), "request contains tool schema");
        if (calls == 1) {
            check(tool_content(request).empty(),
                  "first model request has no tool result");
            return assistant_shell_response("call-1",
                                            "printf 'hello'");
        }
        const std::string observation = tool_content(request);
        check(observation.find("hello") != std::string::npos,
              "second request contains real shell output");
        check(observation.find("exit_code: 0") != std::string::npos,
              "second request contains exit status");
        return assistant_text_response("已经打印 hello。");
    };
    auto approval = [&](std::string_view command) {
        approved.emplace_back(command);
        return true;
    };
    auto event = [&](const jing::AgentEvent &value) {
        events.push_back(value);
    };

    jing::Agent agent(settings, model, approval, event);
    check(agent.run_turn("打印 hello"),
          "agent turn completes");
    check(calls == 2, "agent made two model requests");
    check(approved.size() == 1 && approved.front() == "printf 'hello'",
          "agent requested approval for the shell command");
    check(agent.history().size() == 4, "agent history records tool loop");
    bool saw_tool_result = false;
    bool saw_tool_output = false;
    bool saw_assistant = false;
    bool saw_finished = false;
    for (const auto &item : events) {
        saw_tool_result =
            saw_tool_result || item.kind == jing::AgentEventKind::tool_result;
        saw_tool_output =
            saw_tool_output ||
            item.kind == jing::AgentEventKind::tool_output;
        saw_assistant =
            saw_assistant ||
            item.kind == jing::AgentEventKind::assistant_message;
        saw_finished =
            saw_finished ||
            item.kind == jing::AgentEventKind::turn_finished;
    }
    check(saw_tool_result, "agent emitted tool result");
    check(saw_tool_output, "agent emitted live tool output");
    check(saw_assistant, "agent emitted assistant text");
    check(saw_finished, "agent emitted turn completion");

    {
        std::vector<jing::AgentEvent> denial_events;
        int denial_calls = 0;
        auto denial_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++denial_calls;
            if (denial_calls == 1) {
                return assistant_shell_response("call-denied",
                                                "printf denied");
            }
            const std::string observation = tool_content(request);
            check(observation.find("拒绝") != std::string::npos,
                  "denied command is reported to the model");
            check(observation.find("denied") == std::string::npos,
                  "denied command did not run");
            return assistant_text_response("好的，不执行。");
        };
        jing::Agent denied(settings, denial_model,
                           [](std::string_view) { return false; },
                           [&](const jing::AgentEvent &value) {
                               denial_events.push_back(value);
                           });
        check(denied.run_turn("不要运行"), "denied turn still finishes");
        check(denial_calls == 2, "denial result feeds back to the model");
        check(denial_events.size() >= 3,
              "denial turn emitted observable events");
    }

    {
        jing::AgentSettings missing_key = settings;
        missing_key.api_key.clear();
        const auto result =
            jing::perform_openai(missing_key, nlohmann::json::object());
        check(!result.has_value() &&
                  result.error().find("API key") != std::string::npos,
              "missing API key is reported before a network request");
    }

    return failures == 0 ? 0 : 1;
}
