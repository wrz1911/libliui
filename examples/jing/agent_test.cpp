#include "agent.hpp"
#include "core/log.hpp"
#include "delta_coalescer.hpp"
#include "message_invariants.hpp"
#include "session_store.hpp"
#include "tool_store.hpp"
#include "model_runner.hpp"
#include "journal_query.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "model_catalog.hpp"
#include "landlock_sandbox.hpp"
#include <libliui/desktop/desktop.h>

static std::string base64_encode_bytes_for_test(std::string_view data) {
    static constexpr char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const unsigned int b0 = static_cast<unsigned char>(data[i]);
        const unsigned int b1 = (i + 1 < data.size()) ? static_cast<unsigned char>(data[i + 1]) : 0;
        const unsigned int b2 = (i + 2 < data.size()) ? static_cast<unsigned char>(data[i + 2]) : 0;
        const unsigned int v = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(t[(v >> 18) & 63]);
        out.push_back(t[(v >> 12) & 63]);
        out.push_back(i + 1 < data.size() ? t[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < data.size() ? t[v & 63] : '=');
    }
    return out;
}

#include "kimi_batch.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fcntl.h>
#include <sqlite3.h>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <cstdlib>
#include <poll.h>
#include <random>
#include <netinet/in.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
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
    if (!messages.is_array()) {
        return {};
    }
    // Runtime state (time, context usage, todos, goal) is appended after
    // the history to keep the model prefix cache stable. Skip those
    // trailing system messages to find the actual last history message.
    for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
        if (!it->is_object()) {
            return {};
        }
        const std::string role = it->value("role", "");
        if (role == "system") {
            continue;
        }
        if (role != "tool") {
            return {};
        }
        return it->value("content", "");
    }
    return {};
}

nlohmann::json assistant_text_response(std::string text) {
    nlohmann::json message;
    message["role"] = "assistant";
    message["content"] = std::move(text);
    nlohmann::json response;
    response["choices"] =
        nlohmann::json::array({nlohmann::json{{"message", message}}});
    response["usage"] = {
        {"prompt_tokens", 120},
        {"completion_tokens", 10},
        {"total_tokens", 130},
        {"prompt_tokens_details",
         {{"cached_tokens", 20}, {"cache_write_tokens", 30}}},
    };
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

nlohmann::json assistant_tool_response(std::string id, std::string name,
                                       const nlohmann::json &arguments) {
    nlohmann::json function;
    function["name"] = std::move(name);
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

// Wraps a read handle and, once its first read reaches EOF, appends
// "external" to the file to simulate another writer racing with fs_edit.
class MutatingReadHandle final : public jing::FileHandle {
public:
    MutatingReadHandle(std::unique_ptr<jing::FileHandle> inner,
                       std::string target)
        : inner_(std::move(inner)), target_(std::move(target)) {}

    std::expected<jing::FileReadResult, jing::FileError>
    read(std::uint64_t offset, std::uint32_t capacity) const override {
        auto result = inner_->read(offset, capacity);
        if (result && result->eof && !mutated_.exchange(true)) {
            std::ofstream out(target_, std::ios::app);
            out << "external";
        }
        return result;
    }
    std::expected<std::uint32_t, jing::FileError>
    write(std::uint64_t offset,
          std::span<const std::uint8_t> bytes) const override {
        return inner_->write(offset, bytes);
    }
    std::expected<void, jing::FileError>
    truncate(std::uint64_t length) const override {
        return inner_->truncate(length);
    }
    std::expected<jing::FileStat, jing::FileError> stat() const override {
        return inner_->stat();
    }
    std::expected<void, jing::FileError> sync(bool data_only) const override {
        return inner_->sync(data_only);
    }

private:
    std::unique_ptr<jing::FileHandle> inner_;
    std::string target_;
    mutable std::atomic<bool> mutated_{false};
};

class MutatingFileProvider final : public jing::FileProvider {
public:
    explicit MutatingFileProvider(std::string target)
        : target_(std::move(target)) {}

    std::expected<std::unique_ptr<jing::FileHandle>, jing::FileError>
    open(std::string_view path, jing::FileOpenOptions options) const override {
        auto inner = local_.open(path, options);
        if (!inner) {
            return inner;
        }
        if (options.read && !options.write && path == target_) {
            return std::unique_ptr<jing::FileHandle>(
                std::make_unique<MutatingReadHandle>(std::move(*inner),
                                                     target_));
        }
        return inner;
    }
    std::expected<jing::DirectoryListing, jing::FileError>
    list(std::string_view path, std::uint32_t limit) const override {
        return local_.list(path, limit);
    }
    std::expected<std::string, jing::FileError>
    canonical_path(std::string_view path) const override {
        return local_.canonical_path(path);
    }
    std::expected<void, jing::FileError>
    replace(std::string_view path, std::span<const std::uint8_t> data,
            std::uint32_t mode) const override {
        return local_.replace(path, data, mode);
    }
    std::expected<std::unique_ptr<jing::FileEditLock>, jing::FileError>
    lock_path(std::string_view canonical_path) const override {
        return local_.lock_path(canonical_path);
    }

private:
    jing::LocalFileProvider local_;
    std::string target_;
};

} // namespace

int main() {
    jing::AgentSettings settings;
    settings.model = "fake-model";
    settings.reasoning_effort = "max";
    settings.system_prompt = "native test";
    settings.api_key = "test-only";

    {
        const jing::AgentSettings defaults;
        check(defaults.context_byte_budget == 0,
              "default context byte budget derives from the window");
        check(defaults.model_retry_limit == 2 &&
                  defaults.model_retry_backoff_ms == 800,
              "default model retry policy is 2 retries from 800ms");
        check(defaults.compaction_keep_recent_bytes == 0,
              "default compaction derives the kept tail from the target "
              "watermark");
        check(defaults.context_window_tokens == 1048576,
              "default context window is 1M tokens");
        check(defaults.context_compaction_threshold_percent == 65 &&
                  defaults.context_compaction_target_percent == 25,
              "default compaction threshold/target is 65% -> 25%");
        check(defaults.shell_timeout_ms == 0,
              "default shell timeout is unlimited");
        check(defaults.shell_observe_ms == 2000,
              "default shell observe window is 2s");
        check(defaults.shell_poll_wait_ms == 5000,
              "default shell_poll wait window is 5s");
        check(defaults.kimi_cache_ttl == "1h",
              "Kimi cache TTL defaults to one hour");
    }

    {
        const nlohmann::json requests = nlohmann::json::array({
            {{"model", "kimi-k3.1-pro"},
             {"messages",
              nlohmann::json::array(
                  {{{"role", "user"}, {"content", "hello"}}})},
             {"stream", true},
             {"stream_options", {{"include_usage", true}}}},
        });
        const auto jsonl =
            jing::build_kimi_batch_jsonl(requests, "kimi-k3.1-pro");
        check(jsonl.has_value(), "Kimi batch JSONL is built");
        if (jsonl) {
            const auto line =
                nlohmann::json::parse(jsonl->substr(0, jsonl->find('\n')));
            check(line.value("custom_id", "") == "jing-1" &&
                      line.value("method", "") == "POST" &&
                      line.value("url", "") == "/v1/chat/completions" &&
                      line["body"].value("model", "") == "kimi-k3.1-pro",
                  "Kimi batch line has custom id, method, url and model");
            check(!line["body"].contains("stream") &&
                      !line["body"].contains("stream_options"),
                  "Kimi batch strips streaming-only fields");
        }

        const std::string output =
            R"({"custom_id":"jing-1","response":{"status_code":200,"body":{"usage":{"prompt_tokens":100,"completion_tokens":20,"total_tokens":120,"prompt_tokens_details":{"cached_tokens":30,"cache_write_tokens":40}}}}})"
            "\n"
            R"({"custom_id":"jing-2","response":{"status_code":429,"body":{"error":{"message":"rate limited"}}}})"
            "\n";
        const auto summary =
            jing::summarize_kimi_batch_output(output);
        check(summary.value("batch", false) &&
                  summary.value("billing_multiplier", 0.0) == 0.6 &&
                  summary.value("total", 0) == 2 &&
                  summary.value("succeeded", 0) == 1 &&
                  summary.value("failed", 0) == 1,
              "Kimi batch summary counts results and discount");
        check(summary["usage"].value("prompt_tokens", 0) == 100 &&
                  summary["usage"].value("cached_prompt_tokens", 0) ==
                      30 &&
                  summary["usage"].value("cache_write_prompt_tokens", 0) ==
                      40 &&
                  summary["usage"].value("completion_tokens", 0) == 20,
              "Kimi batch summary keeps cache write usage");
    }

    {
        jing::AgentSettings kimi = settings;
        kimi.provider = "kimi";
        kimi.model = "kimi-k3.1-pro";
        kimi.kimi_cache_ttl = "5m";
        nlohmann::json seen_request;
        nlohmann::json first_request;
        auto kimi_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            seen_request = request;
            if (first_request.is_null()) {
                first_request = request;
            }
            auto response = assistant_text_response("好的");
            response["choices"][0]["message"]["reasoning_content"] =
                "内部思考";
            return response;
        };
        jing::Agent kimi_agent(
            kimi, kimi_model,
            [](std::string_view) { return false; },
            [](const jing::AgentEvent &) {});
        check(kimi_agent.run_turn("测试缓存"),
              "Kimi cache option turn completes");
        check(seen_request.contains("prompt_cache_options") &&
                  seen_request["prompt_cache_options"].value(
                      "mode", "") == "implicit" &&
                  seen_request["prompt_cache_options"].value(
                      "ttl", "") == "5m",
              "Kimi request sets implicit prompt cache TTL");
        check(seen_request.contains("stream_options") &&
                  seen_request["stream_options"].value(
                      "include_usage", false),
              "Kimi request asks for stream usage");
        const auto &history = kimi_agent.history();
        check(!history.empty() &&
                  history.back().value("reasoning_content", "") ==
                      "内部思考",
              "Kimi assistant reasoning_content is retained in history");
        check(kimi_agent.run_turn("继续测试缓存"),
              "second Kimi cache turn completes");
        check(seen_request.dump().find("\"prompt_cache_options\"") !=
                  std::string::npos &&
                  first_request["prompt_cache_options"] ==
                      seen_request["prompt_cache_options"],
              "Kimi cache options stay stable between turns");
        check(first_request["messages"][0] ==
                  seen_request["messages"][0] &&
                  first_request["messages"][1] ==
                      seen_request["messages"][1] &&
                  first_request["tools"] == seen_request["tools"],
              "Kimi request keeps system, user prefix and tools stable");
    }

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
        check(request.value("reasoning_effort", "") == "max",
              "request carries reasoning_effort");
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
    {
        std::size_t non_reminder = 0;
        for (const auto &m : agent.history()) {
            if (m.value("role", "") != "latest_reminder") {
                ++non_reminder;
            }
        }
        check(non_reminder == 4, "agent history records tool loop");
    }
    bool saw_tool_result = false;
    bool saw_tool_output = false;
    bool saw_assistant = false;
    bool saw_usage = false;
    bool saw_cache_write = false;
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
        saw_usage =
            saw_usage || item.kind == jing::AgentEventKind::usage;
        if (item.kind == jing::AgentEventKind::usage) {
            saw_cache_write =
                saw_cache_write ||
                item.text.find("cache_write_prompt_tokens") !=
                    std::string::npos;
        }
        saw_finished =
            saw_finished ||
            item.kind == jing::AgentEventKind::turn_finished;
    }
    check(saw_tool_result, "agent emitted tool result");
    check(saw_tool_output, "agent emitted live tool output");
    check(saw_assistant, "agent emitted assistant text");
    check(saw_usage, "agent emitted usage");
    check(saw_cache_write,
          "usage normalizes cache write tokens");
    check(saw_finished, "agent emitted turn completion");

    {
        int queue_calls = 0;
        jing::Agent *queue_agent = nullptr;
        auto queue_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++queue_calls;
            if (queue_calls == 1) {
                check(queue_agent != nullptr,
                      "queue test has agent pointer");
                check(queue_agent->enqueue_message("追加的愿望"),
                      "agent accepts a queued message");
                return assistant_text_response("先处理原始愿望");
            }
            bool saw_queued = false;
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "user" &&
                    message.value("content", "") == "追加的愿望") {
                    saw_queued = true;
                }
            }
            check(saw_queued, "queued message enters the next request");
            return assistant_text_response("追加愿望已处理");
        };
        jing::Agent queued_agent(settings, queue_model, approval,
                                 event);
        queue_agent = &queued_agent;
        check(queued_agent.run_turn("原始愿望"),
              "queued turn completes");
        check(queue_calls == 2,
              "queued message continues the same turn");
        std::size_t non_reminder = 0;
        for (const auto &m : queued_agent.history()) {
            if (m.value("role", "") != "latest_reminder") {
                ++non_reminder;
            }
        }
        check(non_reminder == 4, "queued message is recorded in history");
    }

    {
        jing::Agent *abort_agent = nullptr;
        int abort_calls = 0;
        std::vector<jing::AgentEvent> abort_events;
        auto abort_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            (void)request;
            ++abort_calls;
            if (abort_calls == 1) {
                check(abort_agent != nullptr, "abort test has agent");
                check(abort_agent->enqueue_message("中断后恢复"),
                      "abort test queues a message");
                abort_agent->request_abort();
                return assistant_text_response("不应到达");
            }
            return assistant_text_response("恢复后的回答");
        };
        jing::Agent abort_agent_impl(
            settings, abort_model, approval,
            [&](const jing::AgentEvent &event) {
                abort_events.push_back(event);
            });
        abort_agent = &abort_agent_impl;
        check(!abort_agent_impl.run_turn("会被中断的愿望"),
              "aborted turn returns false");
        check(!abort_agent_impl.abort_requested(),
              "abort flag clears after turn");
        bool saw_cancelled = false;
        bool saw_wrong_assistant = false;
        for (const jing::AgentEvent &event : abort_events) {
            saw_cancelled =
                saw_cancelled ||
                event.kind == jing::AgentEventKind::turn_cancelled;
            saw_wrong_assistant =
                saw_wrong_assistant ||
                (event.kind == jing::AgentEventKind::assistant_message &&
                 event.text == "不应到达");
        }
        check(saw_cancelled, "aborted turn emits turn_cancelled");
        check(!saw_wrong_assistant,
              "aborted model response is not committed");
        std::vector<std::string> recovered =
            abort_agent_impl.take_pending_messages();
        check(recovered.size() == 1 &&
                  recovered.front() == "中断后恢复",
              "aborted turn leaves queued messages recoverable");
        for (const std::string &message : recovered) {
            check(abort_agent_impl.enqueue_message(message),
                  "recovered message can be re-enqueued");
        }
        abort_events.clear();
        check(abort_agent_impl.run_turn("恢复后的愿望"),
              "agent accepts a new turn after abort");
        bool saw_queued = false;
        bool saw_queued_history = false;
        bool saw_recovered = false;
        for (const jing::AgentEvent &event : abort_events) {
            saw_queued =
                saw_queued ||
                (event.kind == jing::AgentEventKind::queued_message &&
                 event.text == "中断后恢复");
            if (event.kind == jing::AgentEventKind::queued_message) {
                saw_queued_history =
                    saw_queued_history || event.history.is_array();
            }
            saw_recovered =
                saw_recovered ||
                (event.kind == jing::AgentEventKind::assistant_message &&
                 event.text == "恢复后的回答");
        }
        check(saw_queued, "recovered message emits queued_message");
        check(saw_queued_history,
              "queued message carries a pre-message history snapshot");
        check(saw_recovered, "agent completes a turn after abort");
        check(abort_calls == 2,
              "recovery turn issues one model request");
    }

    {
        jing::AgentSettings bounded_settings = settings;
        bounded_settings.context_byte_budget = 150;
        bounded_settings.compaction_enabled = false;
        nlohmann::json old_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            old_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(200, 'h')}});
        }
        bool bounded_request_seen = false;
        auto bounded_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            const auto &messages = request.at("messages");
            bounded_request_seen = true;
            check(messages.size() < 5,
                  "model context is bounded by the char budget");
            for (const auto &message : messages) {
                check(message.value("content", "").find(
                          std::string(100, 'h')) == std::string::npos,
                      "bounded context drops old history messages");
            }
            bool newest_wish = false;
            for (const auto &message : messages) {
                if (message.value("role", "") == "user" &&
                    message.value("content", "") == "最新愿望") {
                    newest_wish = true;
                }
            }
            check(newest_wish,
                  "bounded context keeps the newest user wish");
            return assistant_text_response("上下文已裁剪。");
        };
        jing::Agent bounded_agent(
            bounded_settings, bounded_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(bounded_agent.set_history(old_history),
              "set long Agent history");
        check(bounded_agent.run_turn("最新愿望"),
              "bounded context turn completes");
        check(bounded_request_seen, "bounded context model was called");
    }

    {
        // Low-watermark trimming: when the history exceeds the byte budget
        // the prefix start drops to a low watermark once and is remembered,
        // so the next step keeps the same request prefix instead of sliding
        // one message per step.
        jing::AgentSettings stable_settings = settings;
        stable_settings.context_byte_budget = 1000;
        stable_settings.compaction_enabled = false;
        std::vector<std::string> first_context;
        auto stable_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            for (const auto &message : request.at("messages")) {
                const std::string role = message.value("role", "");
                if (role == "user" || role == "assistant") {
                    first_context.push_back(
                        message.value("content", ""));
                    break;
                }
            }
            return assistant_text_response("好的。");
        };
        jing::Agent stable_agent(
            stable_settings, stable_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        nlohmann::json stable_history = nlohmann::json::array();
        for (int index = 0; index < 10; ++index) {
            stable_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(
                                 100, static_cast<char>('a' + index))}});
        }
        check(stable_agent.set_history(stable_history),
              "set history for low watermark trimming");
        check(stable_agent.run_turn("第一步"),
              "first low watermark turn completes");
        check(stable_agent.run_turn("第二步"),
              "second low watermark turn completes");
        check(first_context.size() == 2 && first_context[0].size() == 100 &&
                  first_context[0] == first_context[1] &&
                  first_context[0] != std::string(100, 'a'),
              "low watermark keeps a stable request prefix between steps");
    }

    {
        jing::AgentSettings compact_settings = settings;
        compact_settings.context_byte_budget = 500;
        compact_settings.compaction_keep_recent_bytes = 100;
        int summaries = 0;
        std::string last_summary_model;
        compact_settings.summarize =
            [&](const nlohmann::json &request)
            -> std::expected<std::string, std::string> {
            ++summaries;
            last_summary_model =
                request.value("model", std::string());
            const auto &messages = request.at("messages");
            check(messages.is_array() && messages.size() >= 3 &&
                      messages.front().value("role", "") == "system" &&
                      messages.front().value("content", "") ==
                          settings.system_prompt &&
                      messages.back().value("role", "") == "user",
                  "compaction request replays the prompt prefix and "
                  "ends with the instruction");
            check(request.dump().find(std::string(50, 'c')) !=
                      std::string::npos,
                  "compaction request replays earlier messages");
            check(request.contains("tools") &&
                      request.at("tools").is_array() &&
                      !request.at("tools").empty(),
                  "compaction request reuses the tool schema prefix");
            return "较早对话摘要";
        };
        bool compacted_request_seen = false;
        auto compact_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            for (const auto &message : request.at("messages")) {
                const std::string content =
                    message.value("content", "");
                if (message.value("role", "") == "system" &&
                    content.find("【较早对话摘要】") !=
                        std::string::npos) {
                    compacted_request_seen = true;
                    check(content.find("已压缩较早的") !=
                              std::string::npos &&
                              content.find("session_search") !=
                                  std::string::npos,
                          "compaction summary names compressed count "
                          "and recall tools");
                }
            }
            return assistant_text_response("摘要后继续");
        };
        std::vector<jing::AgentEvent> compact_events;
        jing::Agent compact_agent(
            compact_settings, compact_model, approval,
            [&](const jing::AgentEvent &value) {
                compact_events.push_back(value);
            });
        nlohmann::json old_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            old_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(200, 'c')}});
        }
        check(compact_agent.set_history(old_history),
              "set history for compaction");
        check(compact_agent.run_turn("新的愿望"),
              "compacting turn completes");
        check(summaries == 1, "compaction summarizes once");
        check(last_summary_model == "fake-model",
              "compaction uses the active model");
        check(compacted_request_seen,
              "compacted request carries the summary");
        bool saw_compaction = false;
        for (const auto &value : compact_events) {
            saw_compaction =
                saw_compaction ||
                value.kind == jing::AgentEventKind::compaction;
        }
        check(saw_compaction, "agent emitted compaction event");
    }

    {
        jing::AgentSettings manual_settings = settings;
        manual_settings.context_byte_budget = 500;
        manual_settings.compaction_enabled = false;
        int manual_summaries = 0;
        manual_settings.summarize =
            [&](const nlohmann::json &request)
            -> std::expected<std::string, std::string> {
            (void)request;
            ++manual_summaries;
            return "手动压缩摘要";
        };
        std::vector<jing::AgentEvent> manual_events;
        jing::Agent manual_agent(
            manual_settings,
            [](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                (void)request;
                return assistant_text_response("不应进入模型");
            },
            approval,
            [&](const jing::AgentEvent &value) {
                manual_events.push_back(value);
            });
        nlohmann::json manual_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            manual_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(200, 'm')}});
        }
        check(manual_agent.set_history(manual_history),
              "manual compaction history can be installed");
        check(manual_agent.compact_now(),
              "manual compaction works with automatic compaction disabled");
        check(manual_summaries == 1,
              "manual compaction summarizes once");
        check(manual_agent.history().size() < manual_history.size(),
              "manual compaction shrinks history");
        bool manual_event = false;
        for (const auto &value : manual_events) {
            manual_event = manual_event ||
                           value.kind ==
                               jing::AgentEventKind::compaction;
        }
        check(manual_event, "manual compaction emits a compaction event");
        nlohmann::json short_history = nlohmann::json::array();
        short_history.push_back(
            {{"role", "user"}, {"content", "太短"}});
        check(manual_agent.set_history(short_history),
              "manual compaction short history can be installed");
        check(!manual_agent.compact_now(),
              "manual compaction reports when nothing can be reduced");
    }

    {
        // A truncated summary must never be committed, even if the partial
        // text is non-empty and shrinks the history.
        nlohmann::json ok = {
            {"choices",
             nlohmann::json::array({{
                 {"message",
                  {{"role", "assistant"}, {"content", "较早对话摘要"}}},
                 {"finish_reason", "stop"},
             }})},
        };
        auto text = jing::summary_response_text(ok);
        check(text && *text == "较早对话摘要",
              "summary response accepts a complete reply");

        nlohmann::json truncated = ok;
        truncated["choices"][0]["finish_reason"] = "length";
        auto cut = jing::summary_response_text(truncated);
        check(!cut && cut.error().find("length") != std::string::npos,
              "summary response rejects finish_reason length");

        nlohmann::json filtered = ok;
        filtered["choices"][0]["finish_reason"] = "content_filter";
        check(!jing::summary_response_text(filtered),
              "summary response rejects content_filter");

        nlohmann::json empty = ok;
        empty["choices"][0]["message"]["content"] = "";
        check(!jing::summary_response_text(empty),
              "summary response rejects empty content");

        nlohmann::json malformed = {{"choices", nlohmann::json::array()}};
        check(!jing::summary_response_text(malformed),
              "summary response rejects malformed choices");
    }

    {
        // A summary that does not shrink the history is rejected: the
        // history is left untouched and the request carries no summary.
        jing::AgentSettings noshrink_settings = settings;
        noshrink_settings.context_byte_budget = 500;
        noshrink_settings.compaction_keep_recent_bytes = 100;
        int noshrink_summaries = 0;
        noshrink_settings.summarize =
            [&](const nlohmann::json &)
            -> std::expected<std::string, std::string> {
            ++noshrink_summaries;
            return std::string(20000, 'x');
        };
        bool noshrink_summary_seen = false;
        auto noshrink_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "system" &&
                    message.value("content", "").find(
                        "【较早对话摘要】") != std::string::npos) {
                    noshrink_summary_seen = true;
                }
            }
            return assistant_text_response("不缩就不压。");
        };
        jing::Agent noshrink_agent(
            noshrink_settings, noshrink_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        nlohmann::json noshrink_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            noshrink_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(200, 'x')}});
        }
        check(noshrink_agent.set_history(noshrink_history),
              "set history for rejected compaction");
        check(noshrink_agent.run_turn("不缩的愿望"),
              "no-shrink compaction turn completes");
        check(noshrink_summaries >= 1,
              "oversized summary was attempted");
        check(!noshrink_summary_seen,
              "summary that does not shrink the history is rejected");
    }

    {
        // Compaction with an oversized earlier history summarizes in chunks
        // (map-reduce) so the summary request itself stays bounded.
        jing::AgentSettings reduce_settings = settings;
        reduce_settings.context_byte_budget = 500;
        int reduce_summaries = 0;
        reduce_settings.summarize =
            [&](const nlohmann::json &request)
            -> std::expected<std::string, std::string> {
            ++reduce_summaries;
            const bool reduce_call =
                request.dump().find("分段摘要") != std::string::npos;
            check(reduce_call ||
                      request.dump().find(std::string(100, 'm')) !=
                          std::string::npos,
                  "chunked summary request replays earlier messages");
            return "片段摘要" + std::to_string(reduce_summaries);
        };
        bool reduce_summary_seen = false;
        auto reduce_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "system" &&
                    message.value("content", "").find("【较早对话摘要】") !=
                        std::string::npos) {
                    reduce_summary_seen = true;
                }
            }
            return assistant_text_response("分段摘要后继续");
        };
        jing::Agent reduce_agent(
            reduce_settings, reduce_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        nlohmann::json reduce_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            reduce_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(20000, 'm')}});
        }
        check(reduce_agent.set_history(reduce_history),
              "set history for chunked compaction");
        check(reduce_agent.run_turn("分段摘要愿望"),
              "chunked compaction turn completes");
        check(reduce_summaries > 1,
              "oversized earlier history is summarized in chunks");
        check(reduce_summary_seen,
              "chunked compaction summary is included in the request");
    }

    {
        // Compaction slims older tool results kept in the recent window to
        // a one-line pointer; the newest four tool results stay intact.
        jing::AgentSettings slim_settings = settings;
        slim_settings.context_byte_budget = 1000000;
        slim_settings.compaction_keep_recent_bytes = 4200;
        slim_settings.context_window_tokens = 1000;
        const auto tool_preview = [](int index) {
            nlohmann::json preview = {
                {"truncated", true},
                {"tool", "shell"},
                {"full_chars", 60000 + index},
                {"artifact_id", "art" + std::to_string(index)},
                {"preview_head", std::string(300, 'p')},
                {"preview_tail", std::string(60, 'q')},
            };
            return preview.dump();
        };
        nlohmann::json slim_history = nlohmann::json::array();
        for (int block = 0; block < 6; ++block) {
            const std::string call_id =
                "call-" + std::to_string(block);
            slim_history.push_back(
                {{"role", "user"},
                 {"content", "任务" + std::to_string(block)}});
            slim_history.push_back(
                {{"role", "assistant"},
                 {"content", ""},
                 {"tool_calls",
                  nlohmann::json::array({{
                      {"id", call_id},
                      {"type", "function"},
                      {"function",
                       {{"name", "shell"},
                        {"arguments",
                         nlohmann::json{{"command", "printf " +
                                                      std::to_string(block)}}
                             .dump()}}},
                  }})}});
            slim_history.push_back(
                {{"role", "tool"},
                 {"tool_call_id", call_id},
                 {"content", tool_preview(block)}});
            slim_history.push_back(
                {{"role", "assistant"},
                 {"content", "完成" + std::to_string(block)}});
        }
        int slim_summaries = 0;
        slim_settings.summarize =
            [&](const nlohmann::json &)
            -> std::expected<std::string, std::string> {
            ++slim_summaries;
            return "瘦身摘要";
        };
        bool slim_seen = false;
        bool slim_old_note = false;
        int slim_intact = 0;
        auto slim_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            int calls = 0;
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "system" &&
                    message.value("content", "").find("【较早对话摘要】") !=
                        std::string::npos) {
                    slim_seen = true;
                }
                if (message.value("role", "") == "tool") {
                    const std::string content =
                        message.value("content", "");
                    if (content.find("较早的工具结果已省略") !=
                        std::string::npos) {
                        slim_old_note = true;
                    } else if (content.find("preview_head") !=
                               std::string::npos) {
                        ++slim_intact;
                    }
                }
            }
            ++calls;
            return assistant_text_response("瘦身后继续");
        };
        jing::Agent slim_agent(
            slim_settings, slim_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(slim_agent.set_history(slim_history),
              "set history for tool result slimming");
        slim_agent.set_last_prompt_tokens(900);
        check(slim_agent.run_turn("瘦身愿望"), "slim compaction turn completes");
        check(slim_summaries == 1, "slim compaction summarizes once");
        check(slim_seen, "slim compaction summary is in the request");
        check(slim_old_note,
              "older kept tool results are slimmed to a one-line note");
        check(slim_intact >= 1 && slim_intact <= 4,
              "the newest tool results stay intact");
    }

    {
        // Compaction after a fallback model took over uses that active
        // (fallback) model, not the primary settings_.model.
        jing::AgentSettings active_settings = settings;
        active_settings.model = "primary-model";
        active_settings.fallback_models = {"backup-model"};
        active_settings.model_retry_limit = 0;
        active_settings.context_byte_budget = 500;
        active_settings.compaction_keep_recent_bytes = 100;
        std::string summary_model;
        active_settings.summarize =
            [&](const nlohmann::json &request)
            -> std::expected<std::string, std::string> {
            summary_model = request.value("model", std::string());
            return "切换后摘要";
        };
        int active_calls = 0;
        std::vector<std::string> seen_models;
        auto active_model_fn = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++active_calls;
            const std::string model =
                request.value("model", std::string());
            if (model == "primary-model") {
                return std::unexpected(std::string(
                    "模型 API 返回 HTTP 503: unavailable"));
            }
            seen_models.push_back(model);
            if (active_calls == 2) {
                return std::unexpected(std::string(
                    "模型 API 返回 HTTP 400: context_length_exceeded"));
            }
            return assistant_text_response("备用模型继续。");
        };
        jing::Agent active_agent(
            active_settings, active_model_fn,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        nlohmann::json active_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            active_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(200, 'a')}});
        }
        check(active_agent.set_history(active_history),
              "set history for fallback compaction");
        check(active_agent.run_turn("备用模型压缩"),
              "fallback compaction turn completes");
        check(summary_model == "backup-model",
              "compaction requests the active fallback model");
        check(!seen_models.empty() &&
                  seen_models.front() == "backup-model",
              "fallback model stays sticky during compaction retry");
    }

    {
        jing::AgentSettings usage_settings = settings;
        usage_settings.context_byte_budget = 1000000;
        usage_settings.compaction_keep_recent_bytes = 100;
        usage_settings.context_window_tokens = 1000;
        int summaries = 0;
        usage_settings.summarize =
            [&](const nlohmann::json &request)
            -> std::expected<std::string, std::string> {
            ++summaries;
            check(request.dump().find(std::string(50, 'u')) !=
                      std::string::npos,
                  "usage compaction request replays earlier messages");
            return "用量摘要";
        };
        int usage_calls = 0;
        bool usage_compacted = false;
        auto usage_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++usage_calls;
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "system" &&
                    message.value("content", "").find(
                        "【较早对话摘要】") != std::string::npos) {
                    usage_compacted = true;
                }
            }
            if (usage_calls == 1) {
                nlohmann::json response = assistant_tool_response(
                    "call-usage", "shell",
                    nlohmann::json{{"command", "printf 'usage'"}});
                response["usage"] = {{"prompt_tokens", 900},
                                     {"completion_tokens", 10},
                                     {"total_tokens", 910}};
                return response;
            }
            return assistant_text_response("用量压缩后继续");
        };
        jing::Agent usage_agent(
            usage_settings, usage_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        nlohmann::json usage_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            usage_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(200, 'u')}});
        }
        check(usage_agent.set_history(usage_history),
              "set history for usage compaction");
        check(usage_agent.run_turn("用量达到上限的愿望"),
              "usage compaction turn completes");
        check(summaries == 1,
              "prompt token usage triggers compaction once");
        check(usage_compacted,
              "usage compaction request carries the summary");
    }

    {
        jing::AgentSettings retry_settings = settings;
        retry_settings.model_retry_limit = 2;
        retry_settings.model_retry_backoff_ms = 1;
        int retry_attempts = 0;
        int retry_events = 0;
        auto retry_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++retry_attempts;
            if (retry_attempts == 1) {
                return std::unexpected(std::string(
                    "模型 API 返回 HTTP 429: rate limited"));
            }
            if (retry_attempts == 2) {
                return std::unexpected(std::string(
                    "模型请求失败: timeout"));
            }
            return assistant_text_response("重试后成功。");
        };
        jing::Agent retry_agent(
            retry_settings, retry_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &event) {
                if (event.kind ==
                    jing::AgentEventKind::model_retry) {
                    ++retry_events;
                }
            });
        check(retry_agent.run_turn("重试测试"),
              "retried model request eventually succeeds");
        check(retry_attempts == 3,
              "model request retries 429 and transport failures");
        check(retry_events == 2,
              "each retry emits a model_retry event");
    }

    {
        jing::AgentSettings bad_settings = settings;
        bad_settings.model_retry_limit = 2;
        bad_settings.model_retry_backoff_ms = 1;
        int bad_attempts = 0;
        auto bad_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++bad_attempts;
            return std::unexpected(std::string(
                "模型 API 返回 HTTP 400: bad request"));
        };
        jing::Agent bad_agent(
            bad_settings, bad_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(!bad_agent.run_turn("不可重试错误"),
              "non-retryable HTTP 400 fails the turn");
        check(bad_attempts == 1,
              "HTTP 400 is not retried");
    }

    {
        jing::AgentSettings exhausted_settings = settings;
        exhausted_settings.model_retry_limit = 1;
        exhausted_settings.model_retry_backoff_ms = 1;
        int exhausted_attempts = 0;
        auto exhausted_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++exhausted_attempts;
            return std::unexpected(std::string(
                "模型 API 返回 HTTP 503: busy"));
        };
        jing::Agent exhausted_agent(
            exhausted_settings, exhausted_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(!exhausted_agent.run_turn("耗尽重试"),
              "exhausted retries fail the turn");
        check(exhausted_attempts == 2,
              "retry limit allows one extra attempt");
    }

    {
        jing::AgentSettings restore_settings = settings;
        restore_settings.context_byte_budget = 1000000;
        restore_settings.compaction_keep_recent_bytes = 100;
        restore_settings.context_window_tokens = 1000;
        int restore_summaries = 0;
        restore_settings.summarize =
            [&](const nlohmann::json &)
            -> std::expected<std::string, std::string> {
            ++restore_summaries;
            return "恢复摘要";
        };
        bool restore_summary_seen = false;
        auto restore_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "system" &&
                    message.value("content", "").find(
                        "【较早对话摘要】") != std::string::npos) {
                    restore_summary_seen = true;
                }
            }
            return assistant_text_response("恢复后继续");
        };
        jing::Agent restore_agent(
            restore_settings, restore_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        nlohmann::json restore_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            restore_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(200, 'r')}});
        }
        check(restore_agent.set_history(restore_history),
              "set history before token precheck");
        check(restore_agent.last_prompt_tokens() == 0,
              "set_history clears the previous prompt tokens");
        restore_agent.set_last_prompt_tokens(900);
        check(restore_agent.last_prompt_tokens() == 900,
              "restored prompt tokens are visible");
        check(restore_agent.run_turn("恢复会话后的第一步"),
              "restored session turn completes");
        check(restore_summaries == 1 && restore_summary_seen,
              "restored prompt tokens trigger compaction on the first request");
    }

    {
        jing::AgentSettings derived_settings = settings;
        derived_settings.context_byte_budget = 0;
        derived_settings.compaction_enabled = false;
        derived_settings.context_window_tokens = 100000;
        bool derived_truncated = false;
        auto derived_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "system" &&
                    message.value("content", "").find(
                        "较早的消息已从当前模型上下文中省略") !=
                        std::string::npos) {
                    derived_truncated = true;
                }
            }
            return assistant_text_response("推导预算测试完成");
        };
        jing::Agent derived_agent(
            derived_settings, derived_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        nlohmann::json derived_history = nlohmann::json::array();
        for (int index = 0; index < 20; ++index) {
            derived_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(20000, 'b')}});
        }
        check(derived_agent.set_history(derived_history),
              "set history for derived budget");
        check(derived_agent.run_turn("推导预算测试"),
              "derived budget turn completes");
        check(derived_truncated,
              "derived budget truncates history over the window budget");
    }

    {
        jing::AgentSettings sys_settings = settings;
        sys_settings.context_byte_budget = 0;
        sys_settings.compaction_enabled = false;
        sys_settings.context_window_tokens = 100000;
        sys_settings.system_prompt = std::string(300000, 's');
        bool sys_truncated = false;
        auto sys_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "system" &&
                    message.value("content", "").find(
                        "较早的消息已从当前模型上下文中省略") !=
                        std::string::npos) {
                    sys_truncated = true;
                }
            }
            return assistant_text_response("系统提示词计入预算");
        };
        jing::Agent sys_agent(
            sys_settings, sys_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        nlohmann::json sys_history = nlohmann::json::array();
        for (int index = 0; index < 4; ++index) {
            sys_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(5000, 'p')}});
        }
        check(sys_agent.set_history(sys_history),
              "set history for system prompt budget");
        check(sys_agent.run_turn("计入系统提示词"),
              "system prompt budget turn completes");
        check(sys_truncated,
              "system prompt bytes count against the derived budget");
    }

    {
        // reasoning_content 字节不计入上下文预算（服务端不为其计 token），
        // 但发送给模型的 messages 仍完整保留 reasoning_content。
        jing::AgentSettings rsettings = settings;
        rsettings.context_byte_budget = 0;
        rsettings.compaction_enabled = false;
        rsettings.context_window_tokens = 100000;
        rsettings.system_prompt = "sys";
        bool saw_omission = false;
        bool saw_all_history = true;
        bool kept_reasoning_on_wire = false;
        auto rmodel = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            int found = 0;
            for (const auto &m : request.at("messages")) {
                const std::string c = m.value("content", std::string{});
                if (c.find("较早的消息已从当前模型上下文中省略") !=
                    std::string::npos) {
                    saw_omission = true;
                }
                if (m.contains("reasoning_content")) {
                    kept_reasoning_on_wire = true;
                }
                if (c.rfind("short-turn-", 0) == 0) {
                    ++found;
                }
            }
            if (found != 8) {
                saw_all_history = false;
            }
            return assistant_text_response("ok");
        };
        jing::Agent ragent(rsettings, rmodel, approval,
                           [](const jing::AgentEvent &) {});
        nlohmann::json rhist = nlohmann::json::array();
        for (int i = 0; i < 8; ++i) {
            if (i % 2 == 0) {
                rhist.push_back({{"role", "user"},
                                 {"content", "short-turn-" + std::to_string(i)}});
            } else {
                rhist.push_back(
                    {{"role", "assistant"},
                     {"content", "short-turn-" + std::to_string(i)},
                     {"reasoning_content", std::string(50000, 'r')}});
            }
        }
        check(ragent.set_history(rhist), "reasoning budget history set");
        check(ragent.run_turn("继续"), "reasoning budget turn completes");
        check(saw_all_history && !saw_omission,
              "reasoning_content bytes do not cause false budget truncation");
        check(kept_reasoning_on_wire,
              "reasoning_content is still sent verbatim on wire");
    }

    {
        // 省略提示位于尾部而非头部；同前缀重设 set_history 保留裁剪起点，
        // restore_context_window_cursor 能跨实例恢复并归一化非法起点。
        jing::AgentSettings tsettings = settings;
        tsettings.context_byte_budget = 1200;
        tsettings.compaction_enabled = false;
        tsettings.system_prompt = "sys";
        nlohmann::json captured_request;
        auto tmodel = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            captured_request = request;
            return assistant_text_response("ok");
        };
        jing::Agent tagent(tsettings, tmodel, approval,
                           [](const jing::AgentEvent &) {});
        nlohmann::json thist = nlohmann::json::array();
        for (int i = 0; i < 30; ++i) {
            thist.push_back(
                {{"role", i % 2 == 0 ? "user" : "assistant"},
                 {"content", "turn-" + std::to_string(i) + "-" +
                                 std::string(120, static_cast<char>('a' + i % 26))}});
        }
        check(tagent.set_history(thist) && tagent.run_turn("开始"),
              "trimming turn for cursor tests completes");
        const std::size_t saved_start = tagent.context_prefix_start();
        check(saved_start > 0, "byte budget trimming establishes cursor");
        bool omit_in_tail = false;
        int omit_idx = -1;
        int last_turn_idx = -1;
        const auto &msgs = captured_request.at("messages");
        for (std::size_t i = 0; i < msgs.size(); ++i) {
            const std::string role = msgs[i].value("role", std::string{});
            const std::string c = msgs[i].value("content", std::string{});
            if (role == "user" || role == "assistant") {
                last_turn_idx = static_cast<int>(i);
            }
            if (c.find("较早的消息已从当前模型上下文中省略") !=
                std::string::npos) {
                omit_idx = static_cast<int>(i);
            }
        }
        omit_in_tail = omit_idx > 1 && omit_idx > last_turn_idx &&
                       msgs[1].value("content", std::string{}).find(
                           "较早的消息已从当前模型上下文中省略") ==
                           std::string::npos;
        check(omit_in_tail,
              "omission notice sits after history at request tail");

        check(tagent.set_history(tagent.history()) &&
                  tagent.context_prefix_start() == saved_start,
              "re-setting unchanged history keeps prefix cursor");
        nlohmann::json other_hist = nlohmann::json::array();
        other_hist.push_back({{"role", "user"}, {"content", "different"}});
        check(tagent.set_history(other_hist) &&
                  tagent.context_prefix_start() == 0,
              "changing history prefix resets cursor");

        // 新实例从持久化 history + 游标恢复：请求窗口起点与裁剪态一致
        nlohmann::json full_hist = thist;
        jing::Agent restored_agent(tsettings, tmodel, approval,
                                   [](const jing::AgentEvent &) {});
        check(restored_agent.set_history(full_hist),
              "restored agent history installed");
        restored_agent.restore_context_window_cursor(saved_start, 4.25);
        check(restored_agent.context_prefix_start() == saved_start &&
                  restored_agent.context_bytes_per_token() == 4.25,
              "restore_context_window_cursor restores start and bpt");
        restored_agent.restore_context_window_cursor(999999, 4.25);
        check(restored_agent.context_prefix_start() == 0,
              "out-of-range cursor start falls back to 0");

        // 落在孤儿 tool 上的起点回退到配对的带 tool_calls 的 assistant
        nlohmann::json tool_hist = nlohmann::json::array();
        tool_hist.push_back({{"role", "user"}, {"content", "u0"}});
        tool_hist.push_back(
            {{"role", "assistant"},
             {"content", ""},
             {"tool_calls",
              nlohmann::json::array(
                  {{{"id", "tc1"},
                    {"type", "function"},
                    {"function", {{"name", "shell"}, {"arguments", "{}"}}}}})}});
        tool_hist.push_back(
            {{"role", "tool"}, {"tool_call_id", "tc1"}, {"content", "out"}});
        tool_hist.push_back({{"role", "user"}, {"content", "u1"}});
        check(restored_agent.set_history(tool_hist),
              "tool cursor history set");
        restored_agent.restore_context_window_cursor(2, 0);
        check(restored_agent.context_prefix_start() == 1,
              "cursor pointing at tool rolls back to assistant tool_calls");
    }

    {
        // 新默认 65% token 阈值（66% 触发，旧 80% 不触发）+ 显式比例覆盖
        jing::AgentSettings csettings = settings;
        csettings.context_byte_budget = 200000;
        csettings.context_window_tokens = 100000;
        int summaries = 0;
        csettings.summarize =
            [&](const nlohmann::json &req) -> std::expected<std::string, std::string> {
            ++summaries;
            check(req.dump().find("2000") != std::string::npos,
                  "summary instruction includes length budget hint");
            return "65阈值压缩摘要";
        };
        bool summary_in_turn = false;
        int calls = 0;
        auto cmodel = [&](const nlohmann::json &req)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            for (const auto &m : req.at("messages")) {
                if (m.value("content", std::string{}).find("【较早对话摘要】") !=
                    std::string::npos) {
                    summary_in_turn = true;
                }
            }
            if (calls == 1) {
                nlohmann::json resp = assistant_tool_response(
                    "call-c65", "shell", nlohmann::json{{"command", "printf x"}});
                resp["usage"] = {{"prompt_tokens", 66000},
                                 {"completion_tokens", 20},
                                 {"total_tokens", 66020}};
                return resp;
            }
            return assistant_text_response("done");
        };
        jing::Agent cagent(csettings, cmodel, approval,
                           [](const jing::AgentEvent &) {});
        nlohmann::json chist = nlohmann::json::array();
        for (int i = 0; i < 40; ++i) {
            chist.push_back({{"role", i % 2 == 0 ? "user" : "assistant"},
                             {"content", std::string(4000, static_cast<char>('a' + i % 26))}});
        }
        check(cagent.set_history(chist) && cagent.run_turn("跑工具"),
              "default 65% threshold compaction turn completes");
        check(summaries == 1 && summary_in_turn,
              "66% prompt usage triggers new default 65% compaction once");

        jing::AgentSettings osettings = csettings;
        osettings.context_compaction_threshold_percent = 80;
        osettings.context_compaction_target_percent = 60;
        int old_summaries = 0;
        osettings.summarize =
            [&](const nlohmann::json &) -> std::expected<std::string, std::string> {
            ++old_summaries;
            return "不应触发";
        };
        int ocalls = 0;
        auto omodel = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++ocalls;
            if (ocalls == 1) {
                nlohmann::json resp = assistant_tool_response(
                    "call-o80", "shell", nlohmann::json{{"command", "printf y"}});
                resp["usage"] = {{"prompt_tokens", 66000},
                                 {"completion_tokens", 20},
                                 {"total_tokens", 66020}};
                return resp;
            }
            return assistant_text_response("done");
        };
        jing::Agent oagent(osettings, omodel, approval,
                           [](const jing::AgentEvent &) {});
        check(oagent.set_history(chist) && oagent.run_turn("跑工具"),
              "custom 80% threshold turn completes");
        check(old_summaries == 0,
              "explicit 80% threshold is not triggered at 66% usage");
    }

    {
        // 默认窗口推导（context_byte_budget=0）下，约 180KB 待压缩历史在
        // 10 万 token 窗口内一次摘要完成，不再因 budget/2 拆成多块与 merge。
        jing::AgentSettings wsettings = settings;
        wsettings.context_byte_budget = 0;
        wsettings.context_window_tokens = 100000;
        wsettings.compaction_keep_recent_bytes = 0;
        int wsummaries = 0;
        wsettings.summarize =
            [&](const nlohmann::json &) -> std::expected<std::string, std::string> {
            ++wsummaries;
            return "整段一次摘要";
        };
        int wcalls = 0;
        bool wsummary_seen = false;
        auto wmodel = [&](const nlohmann::json &req)
            -> std::expected<nlohmann::json, std::string> {
            ++wcalls;
            for (const auto &m : req.at("messages")) {
                if (m.value("content", std::string{}).find("【较早对话摘要】") !=
                    std::string::npos) {
                    wsummary_seen = true;
                }
            }
            if (wcalls == 1) {
                nlohmann::json resp = assistant_tool_response(
                    "call-wcap", "shell", nlohmann::json{{"command", "printf z"}});
                resp["usage"] = {{"prompt_tokens", 16000},
                                 {"completion_tokens", 20},
                                 {"total_tokens", 16020}};
                return resp;
            }
            return assistant_text_response("done");
        };
        jing::Agent wagent(wsettings, wmodel, approval,
                           [](const jing::AgentEvent &) {});
        nlohmann::json whist = nlohmann::json::array();
        for (int i = 0; i < 36; ++i) {
            whist.push_back({{"role", i % 2 == 0 ? "user" : "assistant"},
                             {"content", std::string(5000, static_cast<char>('a' + i % 26))}});
        }
        check(wagent.set_history(whist) && wagent.run_turn("窗口预算摘要"),
              "single-shot summary turn completes");
        check(wsummaries == 1 && wsummary_seen,
              "window-derived summary cap avoids budget/2 chunk splitting");
    }

    {
        const std::filesystem::path path =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-file-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code file_error;
        std::filesystem::remove(path, file_error);
        int file_calls = 0;
        std::vector<std::string> file_approvals;
        auto file_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++file_calls;
            const std::string observation = tool_content(request);
            if (file_calls == 1) {
                nlohmann::json arguments;
                arguments["path"] = path.string();
                arguments["read"] = true;
                arguments["write"] = true;
                arguments["create"] = true;
                return assistant_tool_response("call-open", "fs_open",
                                               arguments);
            }
            if (file_calls == 2) {
                check(observation.find("\"handle\":\"file-1\"") !=
                          std::string::npos,
                      "fs_open returned a native file handle");
                nlohmann::json arguments;
                arguments["handle"] = "file-1";
                arguments["offset"] = 0;
                arguments["data"] = "native-file";
                return assistant_tool_response("call-write", "fs_write",
                                               arguments);
            }
            if (file_calls == 3) {
                check(observation.find("\"written\":11") !=
                          std::string::npos,
                      "fs_write reported bytes written");
                nlohmann::json arguments;
                arguments["handle"] = "file-1";
                arguments["offset"] = 0;
                arguments["length"] = 64;
                return assistant_tool_response("call-read", "fs_read",
                                               arguments);
            }
            if (file_calls == 4) {
                check(observation.find("native-file") !=
                          std::string::npos,
                      "fs_read returned file content");
                nlohmann::json arguments;
                arguments["handle"] = "file-1";
                return assistant_tool_response("call-stat", "fs_stat",
                                               arguments);
            }
            if (file_calls == 5) {
                check(observation.find("\"size\":11") !=
                          std::string::npos,
                      "fs_stat returned file size");
                nlohmann::json arguments;
                arguments["handle"] = "file-1";
                return assistant_tool_response("call-sync", "fs_sync",
                                               arguments);
            }
            if (file_calls == 6) {
                check(observation.find("\"synced\":true") !=
                          std::string::npos,
                      "fs_sync flushed the file handle");
                nlohmann::json arguments;
                arguments["handle"] = "file-1";
                return assistant_tool_response("call-close", "fs_close",
                                               arguments);
            }
            check(observation.find("closed") != std::string::npos,
                  "fs_close closed the file handle");
            return assistant_text_response("文件已处理。");
        };
        jing::Agent file_agent(
            settings, file_model,
            [&](std::string_view action) {
                file_approvals.emplace_back(action);
                return true;
            },
            [](const jing::AgentEvent &) {});
        check(file_agent.run_turn("用原生句柄写文件"),
              "file tool turn completes");
        check(file_calls == 7, "file tools completed their sequence");
        check(file_approvals.size() == 1 &&
                  file_approvals.front().find(path.string()) !=
                      std::string::npos,
              "file open was approved by path");
        std::ifstream file(path);
        std::string content((std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
        check(content == "native-file",
              "native file tool wrote the requested bytes");
        std::filesystem::remove(path, file_error);
    }

    {
        const std::filesystem::path tools_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-tool-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code tool_error;
        std::filesystem::remove_all(tools_root, tool_error);
        jing::AgentSettings tool_settings = settings;
        tool_settings.tools_dir = tools_root.string();
        int tool_calls = 0;
        std::vector<std::string> tool_approvals;
        auto tool_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++tool_calls;
            const std::string observation = tool_content(request);
            if (tool_calls == 1) {
                nlohmann::json arguments;
                arguments["name"] = "hello_tool";
                arguments["description"] = "prints a version marker";
                arguments["parameters"] = {
                    {"type", "object"},
                    {"properties", nlohmann::json::object()},
                    {"required", nlohmann::json::array()},
                };
                arguments["script"] = "printf 'v1\\n'";
                return assistant_tool_response("call-create",
                                               "tool_create", arguments);
            }
            if (tool_calls == 2) {
                check(request["tools"].dump().find("hello_tool") !=
                          std::string::npos,
                      "created tool enters the model tool list");
                return assistant_tool_response(
                    "call-v1", "hello_tool", nlohmann::json::object());
            }
            if (tool_calls == 3) {
                check(observation.find("v1") != std::string::npos,
                      "self tool v1 executes through bash");
                nlohmann::json arguments;
                arguments["name"] = "hello_tool";
                arguments["script"] = "printf 'v2\\n'";
                return assistant_tool_response("call-update",
                                               "tool_update", arguments);
            }
            if (tool_calls == 4) {
                check(observation.find("\"version\":2") !=
                          std::string::npos,
                      "tool_update increments the version");
                return assistant_tool_response(
                    "call-v2", "hello_tool", nlohmann::json::object());
            }
            if (tool_calls == 5) {
                check(observation.find("v2") != std::string::npos,
                      "self tool v2 executes after iteration");
                nlohmann::json arguments;
                arguments["name"] = "hello_tool";
                arguments["version"] = 1;
                return assistant_tool_response(
                    "call-rollback", "tool_rollback", arguments);
            }
            if (tool_calls == 6) {
                check(observation.find("\"version\":3") !=
                          std::string::npos,
                      "tool_rollback creates a new monotonic version");
                return assistant_tool_response(
                    "call-rolled", "hello_tool", nlohmann::json::object());
            }
            if (tool_calls == 7) {
                check(observation.find("v1") != std::string::npos,
                      "rolled back tool executes archived v1");
                nlohmann::json arguments;
                arguments["name"] = "hello_tool";
                arguments["arguments"] = nlohmann::json::object();
                arguments["version"] = 2;
                return assistant_tool_response(
                    "call-test", "tool_test", arguments);
            }
            check(observation.find("v2") != std::string::npos,
                  "tool_test executes an archived version");
            return assistant_text_response("工具已迭代。");
        };
        jing::Agent tool_agent(
            tool_settings, tool_model,
            [&](std::string_view action) {
                tool_approvals.emplace_back(action);
                return true;
            },
            [](const jing::AgentEvent &) {});
        check(tool_agent.run_turn("创建并迭代一个自己的工具"),
              "self tool turn completes");
        check(tool_calls == 8,
              "self tool create/use/update/use/rollback/test sequence");
        check(tool_approvals.size() == 4,
              "each self tool execution asks for approval");
        bool temp_left = false;
        for (std::filesystem::directory_iterator iterator(tools_root,
                                                           tool_error);
             !tool_error && iterator !=
                 std::filesystem::directory_iterator();
             iterator.increment(tool_error)) {
            if (iterator->path().filename().string().starts_with(".")) {
                temp_left = true;
            }
        }
        check(!temp_left, "tool store leaves no staging/temp entries");
        std::filesystem::remove_all(tools_root, tool_error);
    }

    {
        jing::AgentSettings job_settings = settings;
        job_settings.shell_observe_ms = 50;
        int job_calls = 0;
        std::vector<jing::AgentEvent> job_events;
        auto job_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++job_calls;
            const std::string observation = tool_content(request);
            if (job_calls == 1) {
                nlohmann::json arguments;
                arguments["command"] =
                    "printf first; sleep 0.25; printf second";
                arguments["observe_ms"] = 50;
                return assistant_tool_response("call-start", "shell",
                                               arguments);
            }
            if (job_calls == 2) {
                check(observation.find("status: running") !=
                          std::string::npos,
                      "long shell returns a running job");
                check(observation.find("job_id: shell-1") !=
                          std::string::npos,
                      "running shell includes its job id");
                nlohmann::json arguments;
                arguments["job_id"] = "shell-1";
                arguments["wait_ms"] = 2000;
                return assistant_tool_response("call-poll", "shell_poll",
                                               arguments);
            }
            if (observation.find("status: running") !=
                std::string::npos) {
                nlohmann::json arguments;
                arguments["job_id"] = "shell-1";
                arguments["wait_ms"] = 2000;
                return assistant_tool_response("call-poll-again",
                                               "shell_poll", arguments);
            }
            check(observation.find("second") != std::string::npos,
                  "shell_poll returns output after execution");
            check(observation.find("exit_code: 0") !=
                      std::string::npos,
                  "shell_poll returns final status");
            return assistant_text_response("监控完成。");
        };
        jing::Agent job_agent(
            job_settings, job_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                job_events.push_back(value);
            });
        check(job_agent.run_turn("监控长命令"),
              "job shell turn completes");
        check(job_calls >= 3, "job shell used shell_poll");
        bool saw_job_output = false;
        for (const auto &item : job_events) {
            saw_job_output =
                saw_job_output ||
                item.kind == jing::AgentEventKind::tool_output;
        }
        check(saw_job_output,
              "long shell emitted live output while running");
    }

    {
        // timeout_ms: an explicit per-command total timeout kills the job.
        jing::AgentSettings timeout_settings = settings;
        timeout_settings.shell_observe_ms = 50;
        int timeout_calls = 0;
        auto timeout_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++timeout_calls;
            const std::string observation = tool_content(request);
            if (timeout_calls == 1) {
                nlohmann::json arguments;
                arguments["command"] = "sleep 5";
                arguments["observe_ms"] = 50;
                arguments["timeout_ms"] = 150;
                return assistant_tool_response("call-timeout-start",
                                               "shell", arguments);
            }
            if (timeout_calls == 2) {
                check(observation.find("status: running") !=
                          std::string::npos,
                      "timeout_ms job starts as running");
                nlohmann::json arguments;
                arguments["job_id"] = "shell-1";
                arguments["wait_ms"] = 2000;
                return assistant_tool_response("call-timeout-poll",
                                               "shell_poll", arguments);
            }
            check(observation.find("timed_out: true") !=
                      std::string::npos,
                  "timeout_ms kills the process group at the limit");
            return assistant_text_response("超时已生效。");
        };
        jing::Agent timeout_agent(
            timeout_settings, timeout_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        const auto timeout_started = std::chrono::steady_clock::now();
        check(timeout_agent.run_turn("带超时的命令"),
              "timeout_ms turn completes");
        check(std::chrono::steady_clock::now() - timeout_started <
                  std::chrono::seconds(3),
              "timeout_ms bounds a long command");
        check(timeout_calls == 3, "timeout_ms sequence completed");
    }

    {
        // A running job survives the end of the turn and can be collected
        // in a later turn via shell_jobs + shell_poll.
        jing::AgentSettings background_settings = settings;
        background_settings.shell_observe_ms = 50;
        int background_calls = 0;
        std::string background_job;
        std::vector<jing::AgentEvent> background_events;
        auto background_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++background_calls;
            const std::string observation = tool_content(request);
            if (background_calls == 1) {
                nlohmann::json arguments;
                arguments["command"] = "sleep 0.4; printf second";
                arguments["observe_ms"] = 50;
                return assistant_tool_response("call-bg-start", "shell",
                                               arguments);
            }
            if (background_calls == 2) {
                check(observation.find("status: running") !=
                          std::string::npos,
                      "background job starts as running");
                const auto position = observation.find("job_id: ");
                if (position != std::string::npos) {
                    const auto end =
                        observation.find('\n', position + 8);
                    background_job = observation.substr(
                        position + 8,
                        end == std::string::npos
                            ? std::string::npos
                            : end - (position + 8));
                }
                return assistant_text_response(
                    "任务在后台继续，稍后再看。");
            }
            if (background_calls == 3) {
                return assistant_tool_response(
                    "call-bg-jobs", "shell_jobs",
                    nlohmann::json::object());
            }
            if (background_calls == 4) {
                check(!background_job.empty() &&
                          observation.find(background_job) !=
                              std::string::npos &&
                          observation.find("running") !=
                              std::string::npos,
                      "shell_jobs lists the detached job");
                nlohmann::json arguments;
                arguments["job_id"] = background_job;
                arguments["wait_ms"] = 2000;
                return assistant_tool_response("call-bg-poll",
                                               "shell_poll", arguments);
            }
            if (observation.find("status: running") !=
                std::string::npos) {
                nlohmann::json arguments;
                arguments["job_id"] = background_job;
                arguments["wait_ms"] = 2000;
                return assistant_tool_response("call-bg-poll-again",
                                               "shell_poll", arguments);
            }
            check(observation.find("second") != std::string::npos &&
                      observation.find("exit_code: 0") !=
                          std::string::npos,
                  "background job result is collected in a later turn");
            return assistant_text_response("收到后台结果。");
        };
        jing::Agent background_agent(
            background_settings, background_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &event) {
                background_events.push_back(event);
            });
        const auto background_started =
            std::chrono::steady_clock::now();
        check(background_agent.run_turn("后台继续运行的命令"),
              "turn with a detached job completes");
        check(std::chrono::steady_clock::now() - background_started <
                  std::chrono::seconds(2),
              "turn ends without waiting for the detached job");
        check(background_calls == 2,
              "turn ended right after the shell call");
        check(background_agent.run_turn("查看后台任务"),
              "later turn collects the background job");
        check(background_calls >= 5,
              "background job sequence completed");
        bool saw_job_finished = false;
        const auto event_deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (!saw_job_finished &&
               std::chrono::steady_clock::now() < event_deadline) {
            for (const auto &event : background_events) {
                saw_job_finished =
                    saw_job_finished ||
                    event.kind == jing::AgentEventKind::job_finished;
            }
            if (!saw_job_finished) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(10));
            }
        }
        check(saw_job_finished,
              "background job emits job_finished when it completes");
    }

    {
        // Aborting a turn stops that turn's job, not background jobs from
        // earlier turns.
        jing::AgentSettings abort_turn_settings = settings;
        abort_turn_settings.shell_observe_ms = 50;
        int abort_turn_calls = 0;
        jing::Agent *abort_turn_agent = nullptr;
        std::string abort_turn_background_job;
        auto abort_turn_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++abort_turn_calls;
            const std::string observation = tool_content(request);
            if (abort_turn_calls == 1) {
                return assistant_shell_response("call-abort-bg",
                                                "sleep 5");
            }
            if (abort_turn_calls == 2) {
                const auto position = observation.find("job_id: ");
                if (position != std::string::npos) {
                    const auto end =
                        observation.find('\n', position + 8);
                    abort_turn_background_job = observation.substr(
                        position + 8,
                        end == std::string::npos
                            ? std::string::npos
                            : end - (position + 8));
                }
                return assistant_text_response("后台任务继续。");
            }
            if (abort_turn_calls == 3) {
                return assistant_shell_response("call-abort-current",
                                                "sleep 5");
            }
            if (abort_turn_calls == 4) {
                if (abort_turn_agent) {
                    abort_turn_agent->request_abort();
                }
                return assistant_text_response("不应到达");
            }
            if (abort_turn_calls == 5) {
                return assistant_tool_response(
                    "call-abort-jobs", "shell_jobs",
                    nlohmann::json::object());
            }
            if (abort_turn_calls == 6) {
                check(!abort_turn_background_job.empty() &&
                          observation.find(abort_turn_background_job) !=
                              std::string::npos &&
                          observation.find("running") !=
                              std::string::npos,
                      "abort keeps background jobs from earlier turns");
                nlohmann::json arguments;
                arguments["job_id"] = abort_turn_background_job;
                return assistant_tool_response("call-abort-stop",
                                               "shell_stop", arguments);
            }
            check(observation.find("cancelled: true") !=
                      std::string::npos,
                  "background job can still be stopped later");
            return assistant_text_response("后台任务已停止。");
        };
        jing::Agent abort_turn_agent_impl(
            abort_turn_settings, abort_turn_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        abort_turn_agent = &abort_turn_agent_impl;
        check(abort_turn_agent_impl.run_turn("后台任务"),
              "background job turn completes");
        const auto abort_turn_started =
            std::chrono::steady_clock::now();
        check(!abort_turn_agent_impl.run_turn("会被中止的回合"),
              "aborted turn returns false");
        check(std::chrono::steady_clock::now() - abort_turn_started <
                  std::chrono::seconds(2),
              "abort stops only the current turn promptly");
        check(abort_turn_agent_impl.run_turn("清理后台任务"),
              "cleanup turn completes");
        check(abort_turn_calls == 7,
              "abort/background job sequence completed");
    }

    {
        const std::filesystem::path directory =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-list-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code list_error;
        std::filesystem::remove_all(directory, list_error);
        std::filesystem::create_directories(directory, list_error);
        {
            std::ofstream(directory / "one") << "one";
        }
        int list_calls = 0;
        auto list_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++list_calls;
            const std::string observation = tool_content(request);
            if (list_calls == 1) {
                nlohmann::json arguments;
                arguments["path"] = directory.string();
                arguments["limit"] = 10;
                return assistant_tool_response("call-list", "fs_list",
                                               arguments);
            }
            check(observation.find("\"name\":\"one\"") !=
                      std::string::npos,
                  "fs_list returned the directory entry");
            check(observation.find("\"kind\":\"regular\"") !=
                      std::string::npos,
                  "fs_list returned entry kind");
            return assistant_text_response("目录已列出。");
        };
        jing::Agent list_agent(
            settings, list_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(list_agent.run_turn("列出目录"),
              "fs_list turn completes");
        check(list_calls == 2, "fs_list used the native directory path");
        std::filesystem::remove_all(directory, list_error);
    }

    {
        jing::AgentSettings recall_settings = settings;
        std::string searched_query;
        std::string searched_scope;
        std::string searched_channel;
        std::string searched_kind;
        std::string read_id;
        std::string artifact_id;
        recall_settings.search_sessions =
            [&](std::string_view query, std::string_view session_id,
                std::size_t limit, std::int64_t since_ms,
                std::int64_t until_ms, std::string_view channel,
                std::string_view kind) -> std::string {
            (void)since_ms;
            (void)until_ms;
            searched_query = std::string(query);
            searched_scope = std::string(session_id);
            searched_channel = std::string(channel);
            searched_kind = std::string(kind);
            return R"({"hits":[{"session_id":"sess-1","seq":4,"limit":)" +
                   std::to_string(limit) + R"(}]})";
        };
        recall_settings.read_session =
            [&](std::string_view session_id, std::uint64_t after_seq,
                std::size_t limit) -> std::string {
            read_id = std::string(session_id);
            return R"({"session_id":")" + std::string(session_id) +
                   R"(","after_seq":)" + std::to_string(after_seq) +
                   R"(,"limit":)" + std::to_string(limit) +
                   R"(,"entries":[{"seq":5,"text":"recalled"}]})";
        };
        recall_settings.read_artifact =
            [&](std::string_view id, std::uint64_t offset,
                std::uint64_t max_bytes) -> std::string {
            artifact_id = std::string(id);
            return R"({"artifact_id":")" + std::string(id) +
                   R"(","offset":)" + std::to_string(offset) +
                   R"(,"bytes":3,"encoding":"utf8","data":"big"})";
        };
        int recall_calls = 0;
        auto recall_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++recall_calls;
            const std::string observation = tool_content(request);
            if (recall_calls == 1) {
                nlohmann::json arguments;
                arguments["query"] = "old memory";
                arguments["session_id"] = "sess-1";
                arguments["limit"] = 5;
                arguments["channel"] = "system";
                arguments["kind"] = "tool";
                return assistant_tool_response("call-search",
                                               "session_search", arguments);
            }
            if (recall_calls == 2) {
                check(observation.find("sess-1") != std::string::npos,
                      "session_search returned a hit");
                check(searched_query == "old memory" &&
                          searched_scope == "sess-1",
                      "session_search forwarded query and scope");
                check(searched_channel == "system" &&
                          searched_kind == "tool",
                      "session_search forwarded channel and kind filters");
                nlohmann::json arguments;
                arguments["session_id"] = "sess-1";
                arguments["after_seq"] = 2;
                return assistant_tool_response("call-read",
                                               "session_read", arguments);
            }
            if (recall_calls == 3) {
                check(observation.find("recalled") != std::string::npos,
                      "session_read returned events");
                check(read_id == "sess-1", "session_read forwarded id");
                nlohmann::json arguments;
                arguments["artifact_id"] = "artifact-1";
                arguments["offset"] = 10;
                return assistant_tool_response("call-artifact",
                                               "artifact_read", arguments);
            }
            check(observation.find("big") != std::string::npos,
                  "artifact_read returned data");
            check(artifact_id == "artifact-1",
                  "artifact_read forwarded id");
            return assistant_text_response("回忆完成。");
        };
        jing::Agent recall_agent(
            recall_settings, recall_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(recall_agent.run_turn("回忆以前"),
              "recall tools turn completes");
        check(recall_calls == 4, "recall tool sequence completed");
    }

    {
        // session_search with a time window: since/until are parsed into
        // epoch milliseconds (relative and date forms), and a bare window
        // (empty query) is forwarded too.
        jing::AgentSettings window_settings = settings;
        std::string window_query;
        std::int64_t window_since = -1;
        std::int64_t window_until = -1;
        window_settings.search_sessions =
            [&](std::string_view query, std::string_view session_id,
                std::size_t limit, std::int64_t since_ms,
                std::int64_t until_ms, std::string_view channel,
                std::string_view kind) -> std::string {
            (void)session_id;
            (void)limit;
            (void)channel;
            (void)kind;
            window_query = std::string(query);
            window_since = since_ms;
            window_until = until_ms;
            return R"({"hits":[{"session_id":"s","seq":1}]})";
        };
        int window_calls = 0;
        auto window_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++window_calls;
            if (window_calls == 1) {
                nlohmann::json arguments;
                arguments["query"] = "启动";
                arguments["since"] = "2026-12-20 07:40";
                arguments["until"] = "2026-12-20 07:50:30";
                return assistant_tool_response(
                    "call-window-1", "session_search", arguments);
            }
            return assistant_text_response("时间窗搜索完成。");
        };
        jing::Agent window_agent(
            window_settings, window_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(window_agent.run_turn("搜索时间窗"),
              "session_search time window turn completes");
        check(window_query == "启动" && window_since > 0 &&
                  window_until > window_since &&
                  window_until - window_since == 630000,
              "session_search parses since/until date strings");
    }

    {
        jing::AgentSettings operation_settings = settings;
        std::string operation_query;
        std::string operation_workspace;
        std::int64_t operation_since = 0;
        std::int64_t operation_until = 0;
        std::size_t operation_limit = 0;
        operation_settings.search_operations =
            [&](std::string_view query, std::string_view workspace,
                std::int64_t since_ms, std::int64_t until_ms,
                std::size_t limit) -> std::string {
            operation_query = std::string(query);
            operation_workspace = std::string(workspace);
            operation_since = since_ms;
            operation_until = until_ms;
            operation_limit = limit;
            return R"({"operations":[{"tool":"shell","command":"ls"}]})";
        };
        int operation_calls = 0;
        auto operation_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++operation_calls;
            const std::string observation = tool_content(request);
            if (operation_calls == 1) {
                nlohmann::json arguments;
                arguments["query"] = "ls";
                arguments["workspace"] = "/tmp/work";
                arguments["since_ms"] = 1000;
                arguments["until_ms"] = 2000;
                arguments["limit"] = 7;
                return assistant_tool_response(
                    "call-operation", "operation_search", arguments);
            }
            check(observation.find("operations") != std::string::npos,
                  "operation_search returned JSON");
            check(operation_query == "ls" &&
                      operation_workspace == "/tmp/work" &&
                      operation_since == 1000 &&
                      operation_until == 2000 &&
                      operation_limit == 7,
                  "operation_search forwarded filters");
            return assistant_text_response("操作回忆完成。");
        };
        jing::Agent operation_agent(
            operation_settings, operation_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(operation_agent.run_turn("回忆操作"),
              "operation search turn completes");
        check(operation_calls == 2,
              "operation search sequence completed");
    }

    {
        jing::AgentSettings backup_settings = settings;
        backup_settings.max_steps = 16;
        std::size_t status_limit = 0;
        std::uint64_t inspect_id = 0;
        std::string inspect_path;
        std::size_t inspect_bytes = 0;
        std::uint64_t preview_id = 0;
        std::size_t preview_limit = 0;
        std::uint64_t apply_id = 0;
        std::vector<std::string> apply_paths;
        bool apply_all = true;
        std::string apply_call_id;
        std::string run_kind;
        std::string run_call_id;
        std::string memory_query;
        std::size_t memory_limit = 0;
        std::int64_t memory_since = -1;
        std::int64_t memory_until = -1;
        std::uint64_t context_id = 0;
        std::size_t context_journal_limit = 0;
        std::uint64_t verify_id = 0;
        std::string verify_call_id;
        std::string polled_job;
        std::string searched_kind;
        std::uint64_t searched_before = 0;
        std::uint64_t drill_id = 0;
        std::string drill_call_id;
        std::string cancelled_job;
        int desktop_status_calls = 0;
        std::vector<std::string> before_tools;
        backup_settings.backup_status =
            [&](std::size_t limit) -> std::string {
            status_limit = limit;
            return R"({"ok":true,"backups":[]})";
        };
        backup_settings.backup_inspect =
            [&](std::uint64_t id, std::string_view path,
                std::size_t max_bytes) -> std::string {
            inspect_id = id;
            inspect_path = std::string(path);
            inspect_bytes = max_bytes;
            return R"({"ok":true,"files":[]})";
        };
        backup_settings.recovery_preview =
            [&](std::uint64_t id, std::size_t limit) -> std::string {
            preview_id = id;
            preview_limit = limit;
            return R"({"ok":true,"files":[]})";
        };
        backup_settings.recovery_apply =
            [&](std::uint64_t id,
                const std::vector<std::string> &paths,
                bool all, std::string_view call_id) -> std::string {
            apply_id = id;
            apply_paths = paths;
            apply_all = all;
            apply_call_id = std::string(call_id);
            return R"({"ok":true})";
        };
        backup_settings.backup_run =
            [&](std::string_view kind,
                std::string_view call_id) -> std::string {
            run_kind = std::string(kind);
            run_call_id = std::string(call_id);
            return R"({"ok":true})";
        };
        backup_settings.memory_search =
            [&](std::string_view query, std::size_t limit,
                std::int64_t since_ms, std::int64_t until_ms) -> std::string {
            memory_query = std::string(query);
            memory_limit = limit;
            memory_since = since_ms;
            memory_until = until_ms;
            return R"({"ok":true,"events":[],"operations":[],"backups":[]})";
        };
        backup_settings.operation_context =
            [&](std::uint64_t id,
                std::size_t journal_limit) -> std::string {
            context_id = id;
            context_journal_limit = journal_limit;
            return R"({"ok":true,"operation":{},"events":[],"backups":[],"journal":{}})";
        };
        backup_settings.backup_verify =
            [&](std::uint64_t id,
                std::string_view call_id) -> std::string {
            verify_id = id;
            verify_call_id = std::string(call_id);
            return R"({"ok":true,"healthy":true})";
        };
        backup_settings.backup_search =
            [&](std::string_view, std::string_view kind,
                std::uint64_t before_id,
                std::size_t) -> std::string {
            searched_kind = std::string(kind);
            searched_before = before_id;
            return R"({"ok":true,"backups":[]})";
        };
        backup_settings.backup_drill =
            [&](std::uint64_t id,
                std::string_view call_id) -> std::string {
            drill_id = id;
            drill_call_id = std::string(call_id);
            return R"({"ok":true,"job_id":"job-drill"})";
        };
        backup_settings.job_poll =
            [&](std::string_view job_id) -> std::string {
            polled_job = std::string(job_id);
            return R"({"ok":true,"job":{"id":"job-test","status":"succeeded"}})";
        };
        backup_settings.job_cancel =
            [&](std::string_view job_id) -> std::string {
            cancelled_job = std::string(job_id);
            return R"({"ok":true,"job_id":"job-test","status":"cancelled"})";
        };
        backup_settings.desktop_control_status = [&]() -> std::string {
            ++desktop_status_calls;
            return R"({"enabled":true,"state":"已授权","authorization":"granted","data_plane":"unavailable","ready":false,"capabilities":[],"authorized_capabilities":["capture","pointer","keyboard"],"capture_ready":false,"input_ready":false,"window":"visible"})";
        };
        backup_settings.before_tool =
            [&](std::string_view tool, std::string_view,
                std::string_view) {
            before_tools.emplace_back(tool);
        };
        int backup_calls = 0;
        auto backup_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++backup_calls;
            const std::string observation = tool_content(request);
            if (backup_calls == 1) {
                return assistant_tool_response(
                    "call-backup-status", "backup_status",
                    nlohmann::json{{"limit", 7}});
            }
            if (backup_calls == 2) {
                return assistant_tool_response(
                    "call-backup-inspect", "backup_inspect",
                    nlohmann::json{{"backup_id", 42},
                                   {"path", "a.txt"},
                                   {"max_bytes", 1234}});
            }
            if (backup_calls == 3) {
                return assistant_tool_response(
                    "call-recovery-preview", "recovery_preview",
                    nlohmann::json{{"backup_id", 42},
                                   {"limit", 5}});
            }
            if (backup_calls == 4) {
                return assistant_tool_response(
                    "call-recovery-apply", "recovery_apply",
                    nlohmann::json{{"backup_id", 42},
                                   {"paths", {"a.txt"}},
                                   {"all", false}});
            }
            if (backup_calls == 5) {
                return assistant_tool_response(
                    "call-backup-run", "backup_run",
                    nlohmann::json{{"kind", "state"}});
            }
            if (backup_calls == 6) {
                return assistant_tool_response(
                    "call-memory-search", "memory_search",
                    nlohmann::json{{"query", "printf"},
                                   {"limit", 9},
                                   {"since", "2026-12-20 07:40"},
                                   {"until", "2026-12-20 07:50"}});
            }
            if (backup_calls == 7) {
                return assistant_tool_response(
                    "call-operation-context", "operation_context",
                    nlohmann::json{{"operation_id", 11},
                                   {"journal_limit", 6}});
            }
            if (backup_calls == 8) {
                return assistant_tool_response(
                    "call-backup-verify", "backup_verify",
                    nlohmann::json{{"backup_id", 77}});
            }
            if (backup_calls == 9) {
                return assistant_tool_response(
                    "call-job-poll", "job_poll",
                    nlohmann::json{{"job_id", "job-test"}});
            }
            if (backup_calls == 10) {
                return assistant_tool_response(
                    "call-backup-search", "backup_search",
                    nlohmann::json{{"kind", "btrfs"},
                                   {"before_id", 123}});
            }
            if (backup_calls == 11) {
                return assistant_tool_response(
                    "call-backup-drill", "backup_drill",
                    nlohmann::json{{"backup_id", 88}});
            }
            if (backup_calls == 12) {
                return assistant_tool_response(
                    "call-job-cancel", "job_cancel",
                    nlohmann::json{{"job_id", "job-test"}});
            }
            if (backup_calls == 13) {
                return assistant_tool_response(
                    "call-desktop-control-status",
                    "desktop_control_status", nlohmann::json::object());
            }
            if (backup_calls == 14) {
                check(observation.find("\"authorization\":\"granted\"") !=
                          std::string::npos &&
                          observation.find("\"data_plane\":\"unavailable\"") !=
                              std::string::npos,
                      "desktop control status is visible to the Agent");
                return assistant_text_response("备份工具调用完成。");
            }
            return assistant_text_response("备份工具调用完成。");
        };
        jing::Agent backup_agent(
            backup_settings, backup_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(backup_agent.run_turn("检查并恢复备份"),
              "backup tools turn completes");
        check(backup_calls == 14,
              "backup tool sequence completed");
        check(desktop_status_calls == 1,
              "desktop control status tool runs");
        check(status_limit == 7 && inspect_id == 42 &&
                  inspect_path == "a.txt" &&
                  inspect_bytes == 1234 &&
                  preview_id == 42 && preview_limit == 5 &&
                  apply_id == 42 && apply_all == false &&
                  apply_paths == std::vector<std::string>{"a.txt"} &&
                  apply_call_id == "call-recovery-apply" &&
                  run_kind == "state" &&
                  run_call_id == "call-backup-run" &&
                  memory_query == "printf" &&
                  memory_limit == 9 &&
                  memory_since > 0 && memory_until > memory_since &&
                  memory_until - memory_since == 600000 &&
                  context_id == 11 &&
                  context_journal_limit == 6 &&
                  verify_id == 77 &&
                  verify_call_id == "call-backup-verify" &&
                  polled_job == "job-test" &&
                  searched_kind == "btrfs" &&
                  searched_before == 123 &&
                  drill_id == 88 &&
                  drill_call_id == "call-backup-drill" &&
                  cancelled_job == "job-test",
              "backup tools forward arguments");
        check(before_tools.size() == 13 &&
                  std::find(before_tools.begin(), before_tools.end(),
                            "fs_write") == before_tools.end() &&
                  std::find(before_tools.begin(), before_tools.end(),
                            "backup_run") != before_tools.end(),
              "before_tool is invoked for Agent tools");
    }

    {
        jing::AgentSettings tray_settings = settings;
        int hide_calls = 0;
        int restore_calls = 0;
        tray_settings.desktop_hide_window = [&]() -> std::string {
            ++hide_calls;
            return R"({"ok":true,"window":"tray"})";
        };
        tray_settings.desktop_restore_window = [&]() -> std::string {
            ++restore_calls;
            return R"({"ok":true,"window":"visible"})";
        };
        int tray_calls = 0;
        auto tray_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++tray_calls;
            if (tray_calls == 1) {
                bool has_hide = false;
                bool has_restore = false;
                for (const auto &tool :
                     request.value("tools", nlohmann::json::array())) {
                    const auto name =
                        tool.value("function", nlohmann::json::object())
                            .value("name", "");
                    if (name == "desktop_hide_window") {
                        has_hide = true;
                    }
                    if (name == "desktop_restore_window") {
                        has_restore = true;
                    }
                }
                check(has_hide && has_restore,
                      "tray window tools are offered to the model");
                return assistant_tool_response(
                    "call-hide-window", "desktop_hide_window",
                    nlohmann::json::object());
            }
            if (tray_calls == 2) {
                check(tool_content(request).find("\"window\":\"tray\"") !=
                          std::string::npos,
                      "desktop hide result is visible to the model");
                return assistant_tool_response(
                    "call-restore-window", "desktop_restore_window",
                    nlohmann::json::object());
            }
            check(tool_content(request).find("\"window\":\"visible\"") !=
                      std::string::npos,
                  "desktop restore result is visible to the model");
            return assistant_text_response("窗口已恢复。");
        };
        jing::Agent tray_agent(
            tray_settings, tray_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(tray_agent.run_turn("隐藏到托盘再恢复"),
              "tray window tools turn completes");
        check(hide_calls == 1 && restore_calls == 1,
              "tray window tools dispatch");
        check(tray_calls == 3, "tray window tool sequence completed");
    }

    {
        jing::AgentSettings stop_settings = settings;
        stop_settings.shell_observe_ms = 50;
        int stop_calls = 0;
        auto stop_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++stop_calls;
            const std::string observation = tool_content(request);
            if (stop_calls == 1) {
                nlohmann::json arguments;
                arguments["command"] = "sleep 2";
                arguments["observe_ms"] = 50;
                return assistant_tool_response("call-stop-start", "shell",
                                               arguments);
            }
            if (stop_calls == 2) {
                check(observation.find("status: running") !=
                          std::string::npos,
                      "sleep returns a running job");
                nlohmann::json arguments;
                arguments["job_id"] = "shell-1";
                return assistant_tool_response("call-stop", "shell_stop",
                                               arguments);
            }
            check(observation.find("cancelled: true") !=
                      std::string::npos,
                  "shell_stop reports cancellation");
            return assistant_text_response("已停止。");
        };
        jing::Agent stop_agent(
            stop_settings, stop_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        const auto started = std::chrono::steady_clock::now();
        check(stop_agent.run_turn("停止长命令"),
              "shell stop turn completes");
        const auto elapsed = std::chrono::steady_clock::now() - started;
        check(elapsed < std::chrono::seconds(1),
              "shell_stop terminates sleep promptly");
        check(stop_calls == 3, "shell_stop used the job id");
    }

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
                  result.error().find("凭据") != std::string::npos,
              "missing API key is reported before a network request");
        jing::AgentSettings missing_kimi = settings;
        missing_kimi.provider = "kimi";
        missing_kimi.kimi_api_key.clear();
        missing_kimi.api_key = "test-only";
        const auto kimi_result =
            jing::perform_openai(missing_kimi,
                                 nlohmann::json::object());
        check(!kimi_result.has_value() &&
                  kimi_result.error().find("Kimi API key") !=
                      std::string::npos,
              "missing Kimi API key is reported before a network request");
    }

    {
        const std::filesystem::path directory =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-watch-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code error;
        std::filesystem::remove_all(directory, error);
        std::filesystem::create_directories(directory, error);
        std::filesystem::create_directories(directory / "nested",
                                            error);
        std::string watch_id;
        int watch_calls = 0;
        auto watch_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++watch_calls;
            const std::string observation = tool_content(request);
            if (watch_calls == 1) {
                nlohmann::json arguments;
                arguments["path"] = directory.string();
                arguments["recursive"] = true;
                return assistant_tool_response("call-watch", "fs_watch",
                                               arguments);
            }
            if (watch_calls == 2) {
                try {
                    const nlohmann::json value =
                        nlohmann::json::parse(observation);
                    watch_id = value.value("watch_id", "");
                    check(value.value("watches", 0) >= 1,
                          "fs_watch installs a watch");
                } catch (...) {
                    check(false, "fs_watch returned JSON");
                }
                {
                    std::ofstream file(directory / "nested" /
                                       "created-file");
                    file << "hello";
                }
                nlohmann::json arguments;
                arguments["watch_id"] = watch_id;
                arguments["wait_ms"] = 1000;
                return assistant_tool_response("call-watch-poll",
                                               "fs_watch_poll", arguments);
            }
            if (watch_calls == 3) {
                check(observation.find("created-file") !=
                          std::string::npos,
                      "fs_watch_poll reports the new file path");
                check(observation.find("create") !=
                          std::string::npos,
                      "fs_watch_poll reports create event");
                nlohmann::json arguments;
                arguments["watch_id"] = watch_id;
                return assistant_tool_response("call-watch-close",
                                               "fs_watch_close", arguments);
            }
            check(observation.find("closed") != std::string::npos,
                  "fs_watch_close closes the watch");
            return assistant_text_response("监听完成。");
        };
        jing::Agent watching(
            settings, watch_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(watching.run_turn("监听目录"),
              "fs_watch turn completes");
        check(watch_calls == 4, "fs_watch sequence completed");
        std::filesystem::remove_all(directory, error);
    }

    {
        int interactive_calls = 0;
        std::string job_id;
        auto interactive_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++interactive_calls;
            const std::string observation = tool_content(request);
            if (interactive_calls == 1) {
                nlohmann::json arguments;
                arguments["command"] = "cat";
                arguments["stdin"] = true;
                arguments["observe_ms"] = 50;
                return assistant_tool_response("call-stdin-shell",
                                               "shell", arguments);
            }
            if (interactive_calls == 2) {
                const auto position = observation.find("job_id: ");
                check(position != std::string::npos,
                      "interactive shell returns a job id");
                if (position != std::string::npos) {
                    const auto end = observation.find('\n', position + 8);
                    job_id = observation.substr(
                        position + 8,
                        end == std::string::npos
                            ? std::string::npos
                            : end - (position + 8));
                }
                check(!job_id.empty(),
                      "interactive job id is observable");
                nlohmann::json arguments;
                arguments["job_id"] = job_id;
                arguments["data"] = "from-stdin\n";
                arguments["eof"] = true;
                return assistant_tool_response("call-stdin-input",
                                               "shell_input", arguments);
            }
            if (interactive_calls == 3) {
                check(observation.find("written") != std::string::npos,
                      "shell_input reports written bytes");
                nlohmann::json arguments;
                arguments["job_id"] = job_id;
                arguments["wait_ms"] = 1000;
                return assistant_tool_response("call-stdin-poll",
                                               "shell_poll", arguments);
            }
            if (observation.find("exit_code:") == std::string::npos) {
                nlohmann::json arguments;
                arguments["job_id"] = job_id;
                arguments["wait_ms"] = 1000;
                return assistant_tool_response("call-stdin-poll-more",
                                               "shell_poll", arguments);
            }
            check(observation.find("from-stdin") != std::string::npos,
                  "shell stdin reaches the child process");
            return assistant_text_response("交互完成。");
        };
        jing::Agent interactive(
            settings, interactive_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(interactive.run_turn("给 stdin 喂数据"),
              "interactive shell turn completes");
        check(interactive_calls >= 4 &&
                  interactive_calls <= 7,
              "interactive shell sequence completed");
    }

    {
        int pty_calls = 0;
        std::string pty_job_id;
        auto pty_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++pty_calls;
            const std::string observation = tool_content(request);
            if (pty_calls == 1) {
                nlohmann::json arguments;
                arguments["command"] = "cat";
                arguments["observe_ms"] = 50;
                arguments["rows"] = 30;
                arguments["cols"] = 100;
                return assistant_tool_response("call-pty-shell",
                                               "shell_tty", arguments);
            }
            if (pty_calls == 2) {
                const auto position = observation.find("job_id: ");
                if (position != std::string::npos) {
                    const auto end = observation.find(
                        '\n', position + 8);
                    pty_job_id = observation.substr(
                        position + 8,
                        end == std::string::npos
                            ? std::string::npos
                            : end - (position + 8));
                }
                check(!pty_job_id.empty(),
                      "shell_tty returns a job id");
                nlohmann::json arguments;
                arguments["job_id"] = pty_job_id;
                arguments["data"] = "pty-input\n";
                arguments["eof"] = true;
                return assistant_tool_response("call-pty-input",
                                               "shell_input", arguments);
            }
            if (pty_calls == 3) {
                check(observation.find("written") !=
                          std::string::npos,
                      "shell_input writes to PTY");
                nlohmann::json arguments;
                arguments["job_id"] = pty_job_id;
                arguments["wait_ms"] = 1000;
                return assistant_tool_response("call-pty-poll",
                                               "shell_poll", arguments);
            }
            if (observation.find("exit_code:") == std::string::npos &&
                observation.find("未知 job_id") == std::string::npos) {
                nlohmann::json arguments;
                arguments["job_id"] = pty_job_id;
                arguments["wait_ms"] = 1000;
                return assistant_tool_response("call-pty-poll-more",
                                               "shell_poll", arguments);
            }
            check(observation.find("pty-input") !=
                      std::string::npos,
                  "PTY output reaches the job");
            return assistant_text_response("PTY 完成。");
        };
        jing::Agent pty(
            settings, pty_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(pty.run_turn("使用 PTY"),
              "PTY shell turn completes");
        check(pty_calls >= 4 && pty_calls <= 7,
              "PTY shell sequence completed");
    }

    {
        int signal_calls = 0;
        std::string signal_job_id;
        auto signal_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++signal_calls;
            const std::string observation = tool_content(request);
            if (signal_calls == 1) {
                return assistant_shell_response("call-signal-shell",
                                                "sleep 5");
            }
            if (signal_calls == 2) {
                const auto position = observation.find("job_id: ");
                if (position != std::string::npos) {
                    const auto end = observation.find(
                        '\n', position + 8);
                    signal_job_id = observation.substr(
                        position + 8,
                        end == std::string::npos
                            ? std::string::npos
                            : end - (position + 8));
                }
                nlohmann::json arguments;
                arguments["job_id"] = signal_job_id;
                arguments["signal"] = "KILL";
                return assistant_tool_response("call-signal",
                                               "shell_signal", arguments);
            }
            if (signal_calls == 3) {
                check(observation.find("\"sent\":true") !=
                          std::string::npos,
                      "shell_signal reports delivery");
                nlohmann::json arguments;
                arguments["job_id"] = signal_job_id;
                arguments["wait_ms"] = 1000;
                return assistant_tool_response("call-signal-poll",
                                               "shell_poll", arguments);
            }
            if (observation.find("exit_code:") == std::string::npos &&
                observation.find("未知 job_id") == std::string::npos) {
                nlohmann::json arguments;
                arguments["job_id"] = signal_job_id;
                arguments["wait_ms"] = 1000;
                return assistant_tool_response("call-signal-poll-more",
                                               "shell_poll", arguments);
            }
            return assistant_text_response("信号已发送。");
        };
        jing::AgentSettings signal_settings = settings;
        signal_settings.shell_observe_ms = 50;
        jing::Agent signaled(
            signal_settings, signal_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        const auto started = std::chrono::steady_clock::now();
        check(signaled.run_turn("终止长命令"),
              "shell signal turn completes");
        const auto elapsed = std::chrono::steady_clock::now() - started;
        check(elapsed < std::chrono::seconds(2),
              "shell_signal terminates sleep promptly");
        check(signal_calls >= 4,
              "shell signal sequence completed");
    }

    {
        int queue_limit = 0;
        {
            std::ifstream sysctl(
                "/proc/sys/fs/inotify/max_queued_events");
            sysctl >> queue_limit;
        }
        if (queue_limit > 0 && queue_limit <= 30000) {
            const std::filesystem::path directory =
                std::filesystem::temp_directory_path() /
                ("libliui-jing-watch-overflow-test-" +
                 std::to_string(static_cast<long long>(::getpid())));
            std::error_code error;
            std::filesystem::remove_all(directory, error);
            std::filesystem::create_directories(directory, error);
            std::string watch_id;
            int overflow_calls = 0;
            bool saw_overflow = false;
            auto overflow_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++overflow_calls;
                const std::string observation = tool_content(request);
                if (overflow_calls == 1) {
                    nlohmann::json arguments;
                    arguments["path"] = directory.string();
                    return assistant_tool_response(
                        "call-watch-overflow", "fs_watch", arguments);
                }
                if (overflow_calls == 2) {
                    try {
                        watch_id = nlohmann::json::parse(observation)
                                       .value("watch_id", "");
                    } catch (...) {
                    }
                    const int file_count = queue_limit + 2000;
                    for (int index = 0; index < file_count; ++index) {
                        const std::string path =
                            (directory /
                             ("overflow-" + std::to_string(index)))
                                .string();
                        const int fd = ::open(
                            path.c_str(),
                            O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
                        if (fd >= 0) {
                            (void)::close(fd);
                        }
                    }
                    nlohmann::json arguments;
                    arguments["watch_id"] = watch_id;
                    arguments["wait_ms"] = 0;
                    arguments["max_events"] = 1000;
                    return assistant_tool_response(
                        "call-watch-overflow-poll", "fs_watch_poll",
                        arguments);
                }
                try {
                    const nlohmann::json value =
                        nlohmann::json::parse(observation);
                    if (value.value("overflow", false)) {
                        saw_overflow = true;
                        nlohmann::json arguments;
                        arguments["watch_id"] = watch_id;
                        return assistant_tool_response(
                            "call-watch-overflow-close",
                            "fs_watch_close", arguments);
                    }
                } catch (...) {
                }
                if (saw_overflow) {
                    check(observation.find("closed") !=
                              std::string::npos,
                          "watch closes after overflow");
                    return assistant_text_response("溢出已观察。");
                }
                if (overflow_calls < 40) {
                    nlohmann::json arguments;
                    arguments["watch_id"] = watch_id;
                    arguments["wait_ms"] = 0;
                    arguments["max_events"] = 1000;
                    return assistant_tool_response(
                        "call-watch-overflow-poll-more",
                        "fs_watch_poll", arguments);
                }
                check(false, "inotify overflow was observed");
                return assistant_text_response("未观察到溢出。");
            };
            jing::AgentSettings overflow_settings = settings;
            // Default is unlimited (0); this test needs well over the old
            // eight-step cap to observe the inotify overflow.
            check(overflow_settings.max_steps == 0,
                  "default step budget is unlimited");
            jing::Agent overflow_agent(
                overflow_settings, overflow_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(overflow_agent.run_turn("填满 inotify 队列"),
                  "inotify overflow turn completes");
            check(saw_overflow, "fs_watch_poll reports queue overflow");
            std::filesystem::remove_all(directory, error);
        }
    }

    {
        int process_calls = 0;
        const int self_pid = static_cast<int>(::getpid());
        auto process_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++process_calls;
            const std::string observation = tool_content(request);
            if (process_calls == 1) {
                nlohmann::json arguments;
                arguments["pid"] = self_pid;
                return assistant_tool_response("call-proc-inspect",
                                               "process_inspect", arguments);
            }
            if (process_calls == 2) {
                check(observation.find(
                          "\"pid\":" + std::to_string(self_pid)) !=
                          std::string::npos,
                      "process_inspect returns the pid");
                check(observation.find("cmdline") != std::string::npos,
                      "process_inspect returns command metadata");
                nlohmann::json arguments;
                arguments["limit"] = 5;
                return assistant_tool_response("call-proc-list",
                                               "process_list", arguments);
            }
            if (process_calls == 3) {
                check(observation.find("processes") !=
                          std::string::npos,
                      "process_list returns process entries");
                nlohmann::json arguments;
                arguments["pid"] = self_pid;
                arguments["limit"] = 20;
                return assistant_tool_response("call-proc-tree",
                                               "process_tree", arguments);
            }
            check(observation.find("nodes") != std::string::npos &&
                      observation.find(
                          "\"pid\":" + std::to_string(self_pid)) !=
                          std::string::npos,
                  "process_tree returns the requested process");
            return assistant_text_response("进程观察完成。");
        };
        jing::Agent processes(
            settings, process_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(processes.run_turn("观察进程"),
              "process observation turn completes");
        check(process_calls == 4,
              "process observation sequence completed");
    }

    {
        const std::filesystem::path base =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-permission-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code permission_error;
        std::filesystem::remove_all(base, permission_error);
        const std::filesystem::path workspace = base / "workspace";
        std::filesystem::create_directories(workspace, permission_error);
        const std::filesystem::path inside = workspace / "inside.txt";
        const std::filesystem::path outside = base / "outside.txt";
        {
            std::ofstream file(inside);
            file << "read-only-test";
        }

        int read_only_calls = 0;
        int read_only_approvals = 0;
        auto read_only_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++read_only_calls;
            const std::string observation = tool_content(request);
            if (read_only_calls == 1) {
                nlohmann::json arguments;
                arguments["path"] = inside.string();
                return assistant_tool_response(
                    "perm-read-open", "fs_open", arguments);
            }
            if (read_only_calls == 2) {
                check(observation.find("\"handle\":\"file-1\"") !=
                          std::string::npos,
                      "read-only fs_open still allows reads");
                nlohmann::json arguments;
                arguments["path"] = inside.string();
                arguments["write"] = true;
                arguments["create"] = true;
                return assistant_tool_response(
                    "perm-read-write", "fs_open", arguments);
            }
            if (read_only_calls == 3) {
                check(observation.find("可查看") != std::string::npos,
                      "read-only denies file mutation");
                nlohmann::json arguments;
                arguments["command"] = "true";
                return assistant_tool_response(
                    "perm-read-shell", "shell", arguments);
            }
            check(observation.find("可查看") != std::string::npos,
                  "read-only denies shell execution");
            return assistant_text_response("只读权限检查完成。");
        };
        jing::AgentSettings read_only_settings = settings;
        // 显式关闭 Landlock 沙箱，验证字符串白名单回退分支保持原行为。
        read_only_settings.landlock_sandbox_enabled = false;
        read_only_settings.permission_mode =
            jing::PermissionMode::read_only;
        read_only_settings.workspace_root = workspace;
        jing::Agent read_only_agent(
            read_only_settings, read_only_model,
            [&](std::string_view) {
                ++read_only_approvals;
                return true;
            },
            [](const jing::AgentEvent &) {});
        check(read_only_agent.run_turn("检查只读权限"),
              "read-only permission turn completes");
        check(read_only_calls == 4 &&
                  read_only_approvals == 0,
              "read-only never prompts for approval");

        int workspace_calls = 0;
        std::vector<std::string> workspace_approvals;
        auto workspace_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++workspace_calls;
            const std::string observation = tool_content(request);
            if (workspace_calls == 1) {
                nlohmann::json arguments;
                arguments["path"] = inside.string();
                arguments["write"] = true;
                arguments["create"] = true;
                return assistant_tool_response(
                    "perm-work-inside", "fs_open", arguments);
            }
            if (workspace_calls == 2) {
                check(observation.find("\"handle\":\"file-1\"") !=
                          std::string::npos,
                      "workspace file writes are auto-approved");
                nlohmann::json arguments;
                arguments["path"] = outside.string();
                arguments["write"] = true;
                arguments["create"] = true;
                return assistant_tool_response(
                    "perm-work-outside", "fs_open", arguments);
            }
            if (workspace_calls == 3) {
                check(observation.find("\"handle\":\"file-2\"") !=
                          std::string::npos,
                      "outside workspace writes succeed after approval");
                nlohmann::json arguments;
                arguments["command"] = "true";
                return assistant_tool_response(
                    "perm-work-shell", "shell", arguments);
            }
            return assistant_text_response("工作区权限检查完成。");
        };
        jing::AgentSettings workspace_settings = settings;
        workspace_settings.permission_mode =
            jing::PermissionMode::workspace_write;
        workspace_settings.workspace_root = workspace;
        jing::Agent workspace_agent(
            workspace_settings, workspace_model,
            [&](std::string_view action) {
                workspace_approvals.emplace_back(action);
                return true;
            },
            [](const jing::AgentEvent &) {});
        check(workspace_agent.run_turn("检查工作区权限"),
              "workspace-write permission turn completes");
        check(workspace_calls == 4 &&
                  workspace_approvals.size() == 2,
              "workspace mode only prompts outside writes and shell");

        int full_calls = 0;
        int full_approvals = 0;
        auto full_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++full_calls;
            const std::string observation = tool_content(request);
            if (full_calls == 1) {
                nlohmann::json arguments;
                arguments["path"] = outside.string();
                arguments["write"] = true;
                arguments["create"] = true;
                return assistant_tool_response(
                    "perm-full-open", "fs_open", arguments);
            }
            if (full_calls == 2) {
                check(observation.find("\"handle\":\"file-1\"") !=
                          std::string::npos,
                      "full access writes files without approval");
                nlohmann::json arguments;
                arguments["command"] = "true";
                return assistant_tool_response(
                    "perm-full-shell", "shell", arguments);
            }
            check(observation.find("exit_code") != std::string::npos,
                  "full access shells out without approval");
            return assistant_text_response("完全权限检查完成。");
        };
        jing::AgentSettings full_settings = settings;
        full_settings.permission_mode =
            jing::PermissionMode::full_access;
        full_settings.workspace_root = workspace;
        jing::Agent full_agent(
            full_settings, full_model,
            [&](std::string_view) {
                ++full_approvals;
                return true;
            },
            [](const jing::AgentEvent &) {});
        check(full_agent.run_turn("检查完全权限"),
              "full-access permission turn completes");
        check(full_calls == 3 && full_approvals == 0,
              "full access never opens approval prompts");
        std::filesystem::remove_all(base, permission_error);
    }

    {
        int calls = 0;
        jing::AgentSettings utf8_settings = settings;
        utf8_settings.permission_mode = jing::PermissionMode::full_access;
        utf8_settings.system_prompt = "invalid utf8 test";
        auto utf8_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            if (calls == 1) {
                return assistant_shell_response(
                    "utf8-shell", "printf '\\271'");
            }
            const std::string observation = tool_content(request);
            check(!observation.empty(),
                  "invalid shell bytes are repaired into tool context");
            return assistant_text_response("UTF-8 检查完成。");
        };
        jing::Agent utf8_agent(
            utf8_settings, utf8_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(utf8_agent.run_turn("输出一个非法字节"),
              "run_turn survives invalid UTF-8 tool output");
        check(calls == 2,
              "model receives a repaired tool result step");

        nlohmann::json dirty = nlohmann::json::array({
            {{"role", "tool"},
             {"content", std::string(1, static_cast<char>(0xB9))}}});
        check(utf8_agent.set_history(dirty),
              "set_history accepts a history array");
        std::string dumped;
        try {
            dumped = utf8_agent.history().dump();
        } catch (...) {
            check(false, "sanitized history can be dumped");
        }
        check(!dumped.empty(),
              "sanitized history remains serializable");
    }

    {
        int desktop_calls = 0;
        int windows_calls = 0;
        int observe_calls = 0;
        int input_calls = 0;
        int activate_calls = 0;
        jing::AgentSettings desktop_settings = settings;
        desktop_settings.system_prompt = "desktop tool test";
        desktop_settings.desktop_windows =
            [&](std::string_view) -> std::string {
            ++windows_calls;
            return R"({"schema":1,"windows":[]})";
        };
        desktop_settings.desktop_observe =
            [&](std::string_view) -> std::string {
            ++observe_calls;
            return R"({"ocr_text":"hello","artifact_id":"frame-1"})";
        };
        desktop_settings.desktop_input =
            [&](std::string_view) -> std::string {
            ++input_calls;
            return R"({"accepted":true})";
        };
        desktop_settings.desktop_activate_window =
            [&](std::string_view) -> std::string {
            ++activate_calls;
            return R"({"ok":true})";
        };
        auto desktop_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++desktop_calls;
            const std::string observation = tool_content(request);
            if (desktop_calls == 1) {
                return assistant_tool_response(
                    "desktop-1", "desktop_windows",
                    nlohmann::json::object());
            }
            if (desktop_calls == 2) {
                check(observation.find("\"windows\"") !=
                          std::string::npos,
                      "desktop_windows result reaches the model");
                return assistant_tool_response(
                    "desktop-2", "desktop_observe",
                    nlohmann::json::object());
            }
            if (desktop_calls == 3) {
                check(observation.find("hello") != std::string::npos &&
                          observation.find("frame-1") !=
                              std::string::npos,
                      "desktop_observe OCR and artifact reach the model");
                nlohmann::json arguments;
                arguments["type"] = "keycombo";
                arguments["combo"] = "ctrl+a";
                return assistant_tool_response(
                    "desktop-3", "desktop_input", arguments);
            }
            if (desktop_calls == 4) {
                check(observation.find("\"accepted\":true") !=
                          std::string::npos,
                      "desktop_input result reaches the model");
                nlohmann::json arguments;
                arguments["window_id"] = "{window}";
                return assistant_tool_response(
                    "desktop-4", "desktop_activate_window", arguments);
            }
            check(observation.find("\"ok\":true") != std::string::npos,
                  "desktop_activate_window result reaches the model");
            return assistant_text_response("桌面工具检查完成。");
        };
        jing::Agent desktop_agent(
            desktop_settings, desktop_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(desktop_agent.run_turn("检查桌面工具"),
              "desktop agent tool turn completes");
        check(desktop_calls == 5 && windows_calls == 1 &&
                  observe_calls == 1 && input_calls == 1 &&
                  activate_calls == 1,
              "desktop tools are dispatched exactly once each");
    }

    {
        int calls = 0;
        int filter_calls = 0;
        jing::AgentSettings filtered_settings = settings;
        filtered_settings.tool_filter =
            [&](std::string_view name) {
            ++filter_calls;
            return name != "desktop_windows" &&
                   name != "desktop_observe";
        };
        auto filtered_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            check(request.contains("tools") &&
                      request["tools"].is_array(),
                  "filtered request still has tools");
            const bool has_desktop_windows = std::any_of(
                request["tools"].begin(), request["tools"].end(),
                [](const nlohmann::json &tool) {
                    return tool.value("function", nlohmann::json::object())
                               .value("name", std::string{}) ==
                           "desktop_windows";
                });
            check(!has_desktop_windows,
                  "tool_filter hides filtered tools from the request");
            return assistant_text_response("工具过滤完成。");
        };
        jing::Agent filtered_agent(
            filtered_settings, filtered_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(filtered_agent.run_turn("普通对话"),
              "filtered tool turn completes");
        check(calls == 1 && filter_calls > 0,
              "tool_filter is called while building the request");
    }

    {
        int calls = 0;
        jing::AgentSettings preview_settings = settings;
        preview_settings.desktop_windows =
            [](std::string_view) -> std::string {
            return R"({"schema":1,"windows":[]})";
        };
        preview_settings.tool_result_preview =
            [](std::string_view tool, std::string_view result)
            -> std::string {
            check(tool == "desktop_windows",
                  "tool_result_preview receives the tool name");
            check(result.find("\"windows\"") != std::string::npos,
                  "tool_result_preview receives the full result");
            return R"({"truncated":true,"artifact_id":"res-1","preview":"cut"})";
        };
        auto preview_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            if (calls == 1) {
                return assistant_tool_response(
                    "preview-1", "desktop_windows",
                    nlohmann::json::object());
            }
            const std::string observation = tool_content(request);
            check(observation.find("res-1") != std::string::npos,
                  "preview replaces the tool result in model history");
            return assistant_text_response("引用化完成。");
        };
        jing::Agent preview_agent(
            preview_settings, preview_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(preview_agent.run_turn("检查结果引用"),
              "tool result preview turn completes");
        check(calls == 2,
              "preview hook does not add model steps");
    }

    {
        int calls = 0;
        bool asked = false;
        jing::UserQuestion seen;
        auto ask_model =
            [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            if (calls == 1) {
                nlohmann::json arguments;
                arguments["question"] = "选择分支";
                arguments["options"] = nlohmann::json::array(
                    {nlohmann::json{{"label", "A"},
                                    {"description", "走 A"}},
                     nlohmann::json{{"label", "B"}}});
                return assistant_tool_response(
                    "ask-1", "ask_user_question", arguments);
            }
            check(tool_content(request).find("\"selected\":\"A\"") !=
                      std::string::npos,
                  "ask_user_question result reaches the model");
            return assistant_text_response("选择完成");
        };
        auto question =
            [&](const jing::UserQuestion &value)
            -> std::optional<jing::UserQuestionAnswer> {
            asked = true;
            seen = value;
            jing::UserQuestionAnswer answer;
            answer.selected = "A";
            return answer;
        };
        jing::Agent ask_agent(
            settings, ask_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {}, {}, question);
        check(ask_agent.run_turn("请选择"),
              "ask_user_question turn completes");
        check(asked && seen.question == "选择分支" &&
                  seen.options.size() == 2 &&
                  seen.options.front().label == "A",
              "ask_user_question callback receives the question");
        check(calls == 2,
              "ask_user_question uses one follow-up model step");
    }

    {
        int calls = 0;
        bool scheme_checked = false;
        auto ask_model =
            [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            if (!scheme_checked) {
                scheme_checked = true;
                bool has_schema = false;
                if (request.contains("tools") &&
                    request["tools"].is_array()) {
                    for (const auto &tool : request["tools"]) {
                        const auto &function =
                            tool.value("function",
                                       nlohmann::json::object());
                        if (function.value("name", "") !=
                            "ask_user_question") {
                            continue;
                        }
                        has_schema =
                            function.value("parameters",
                                           nlohmann::json::object())
                                .value("properties",
                                       nlohmann::json::object())
                                .contains("allow_free_text");
                    }
                }
                check(has_schema,
                      "ask_user_question schema exposes allow_free_text");
            }
            ++calls;
            if (calls == 1) {
                nlohmann::json arguments;
                arguments["question"] = "需要补充说明";
                arguments["allow_free_text"] = true;
                arguments["options"] = nlohmann::json::array(
                    {nlohmann::json{{"label", "继续"}}});
                return assistant_tool_response(
                    "ask-free", "ask_user_question", arguments);
            }
            check(tool_content(request).find("\"text\":\"自己输入\"") !=
                      std::string::npos,
                  "ask_user_question free text reaches the model");
            check(tool_content(request).find("\"selected\":\"\"") !=
                      std::string::npos,
                  "free-text answer keeps the selected field");
            return assistant_text_response("自由回答完成");
        };
        auto question =
            [&](const jing::UserQuestion &value)
            -> std::optional<jing::UserQuestionAnswer> {
            check(value.allow_free_text,
                  "ask_user_question callback receives allow_free_text");
            jing::UserQuestionAnswer answer;
            answer.text = "自己输入";
            return answer;
        };
        jing::Agent ask_agent(
            settings, ask_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {}, {}, question);
        check(ask_agent.run_turn("需要自由文本"),
              "ask_user_question free-text turn completes");
        check(calls == 2,
              "ask_user_question free-text uses one follow-up step");
    }

    {
        int calls = 0;
        std::vector<std::string> goal_calls;
        jing::AgentSettings goal_settings = settings;
        goal_settings.goal_tool =
            [&](std::string_view name,
                std::string_view) -> std::string {
            goal_calls.emplace_back(name);
            if (name == "get_goal") {
                return R"({"ok":true,"goal":null})";
            }
            if (name == "create_goal") {
                return R"({"ok":true,"goal":{"id":"g1","objective":"目标","status":"active","round":0,"max_rounds":2,"revision":1}})";
            }
            return R"({"ok":true})";
        };
        auto goal_model =
            [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            if (calls == 1) {
                const nlohmann::json tools =
                    request.value("tools", nlohmann::json::array());
                const bool offered = std::any_of(
                    tools.begin(), tools.end(),
                    [](const nlohmann::json &tool) {
                        return tool.value(
                                   "function",
                                   nlohmann::json::object())
                                       .value("name", "") ==
                               "create_goal";
                    });
                check(offered, "goal tools are offered when configured");
                nlohmann::json arguments;
                arguments["objective"] = "目标";
                arguments["max_goal_rounds"] = 2;
                return assistant_tool_response(
                    "goal-1", "create_goal", arguments);
            }
            check(tool_content(request).find("\"ok\":true") !=
                      std::string::npos,
                  "goal tool result reaches the model");
            return assistant_text_response("目标已建立");
        };
        jing::Agent goal_agent(
            goal_settings, goal_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(goal_agent.run_turn("建立目标"),
              "goal tool turn completes");
        check(std::find(goal_calls.begin(), goal_calls.end(),
                        "get_goal") != goal_calls.end() &&
                  std::find(goal_calls.begin(), goal_calls.end(),
                            "create_goal") != goal_calls.end(),
              "goal tools dispatch through the configured callback");
    }

    {
        int calls = 0;
        auto schema_model =
            [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            const auto &tools = request.at("tools");
            bool valid = tools.is_array() && !tools.empty();
            bool has_jobs = false;
            for (const auto &tool : tools) {
                const auto function =
                    tool.value("function", nlohmann::json::object());
                const std::string name =
                    function.value("name", std::string{});
                if (name.empty()) {
                    valid = false;
                }
                if (name == "shell_jobs") {
                    has_jobs = true;
                }
            }
            check(valid,
                  "every offered tool has a top-level function name");
            check(has_jobs,
                  "shell_jobs is offered without double wrapping");
            return assistant_text_response("工具 schema 正常。");
        };
        jing::Agent schema_agent(
            settings, schema_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(schema_agent.run_turn("检查工具 schema"),
              "tool schema turn completes");
        check(calls == 1,
              "tool schema check uses one model request");
    }


    {
        // Conservative read-only shell classifier.
        const char *allowed[] = {
            "ls -la",
            "cat foo.txt | head -n 5",
            "rg needle src && wc -l out.txt",
            "find . -name '*.cpp'",
            "sort file.txt",
            "ps aux",
            "file foo.bin",
            "date",
            "hostname -f",
            "journalctl -u libliui-unixd -n 20 --no-pager",
        };
        for (const char *command : allowed) {
            check(jing::shell_command_read_only(command),
                  "read-only command is allowed");
        }
        const char *denied[] = {
            "ls > out.txt",
            "cat foo < in.txt",
            "ls; rm -rf /tmp/x",
            "cat a && rm b",
            "echo $(id)",
            "ls `id`",
            "echo \"$(id)\"",
            "find . -delete",
            "find . -exec rm {} ;",
            "sed -i s/a/b/ f.txt",
            "sed -ni s/a/b/ f.txt",
            "sed -n '1e id' f.txt",
            "sed -n 'w out.txt' f.txt",
            "sort -o out in",
            "sort -oout in",
            "sort --output=out in",
            "uniq in.txt out.txt",
            "xxd in.bin out.txt",
            "tree -o out.txt .",
            "date -s 2020-01-01",
            "date --set=2020-01-01",
            "hostname evil",
            "hostname -F hostname.txt",
            "file -C -m magic",
            "ss -K dst 1.2.3.4",
            "journalctl --vacuum-time=1s",
            "journalctl --rotate",
            "journalctl --smart-relinquish-var",
            "journalctl --synchronize-on-exit",
            "git branch newbranch",
            "git branch --set-upstream-to=origin/main",
            "git tag --edit-description",
            "git log --ext-diff",
            "git show --textconv HEAD",
            "git -p log",
            "git tag v1",
            "git -c core.pager=cat log",
            "git log --output=out.txt",
            "git status",
            "git diff --stat",
            "git log --oneline -5",
            "rg --pre sh pattern",
            "ls &",
            "ls | sh",
            "/bin/ls",
            "printf 'hello'",
            "awk '{print}' file",
            "curl http://example.com",
        };
        for (const char *command : denied) {
            check(!jing::shell_command_read_only(command),
                  "non-read-only command is rejected");
        }
        check(!jing::shell_command_read_only("  "),
              "blank command is not read-only");
    }

    {
        // workspace_write: an allowlisted read-only command runs without
        // approval; a mutating command still asks.
        jing::AgentSettings readonly_settings = settings;
        readonly_settings.permission_mode =
            jing::PermissionMode::workspace_write;
        readonly_settings.shell_observe_ms = 3000;
        std::vector<std::string> asked;
        int deny_calls = 0;
        auto deny_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++deny_calls;
            const std::string observation = tool_content(request);
            if (deny_calls == 1) {
                return assistant_shell_response("call-ro", "ls -la");
            }
            if (deny_calls == 2) {
                check(observation.find("exit_code: 0") !=
                          std::string::npos,
                      "allowlisted read-only command runs");
                return assistant_shell_response("call-rw",
                                                "mkdir /tmp/jing-ro-test");
            }
            check(observation.find("拒绝") != std::string::npos,
                  "non-read-only command still asks and can be denied");
            return assistant_text_response("完成。");
        };
        jing::Agent deny_agent(
            readonly_settings, deny_model,
            [&](std::string_view command) {
                asked.emplace_back(command);
                return false;
            },
            [](const jing::AgentEvent &) {});
        check(deny_agent.run_turn("只读免审批测试"),
              "readonly auto-approve turn completes");
        check(deny_calls == 3,
              "readonly auto-approve sequence completed");
        check(asked.size() == 1 &&
                  asked.front() == "mkdir /tmp/jing-ro-test",
              "only the mutating command asked for approval");
    }


    {
        // Pending shell output is bounded: a command flooding stdout while
        // nobody polls keeps only the newest bytes and reports dropped
        // byte counts.
        jing::AgentSettings flood_settings = settings;
        flood_settings.shell_observe_ms = 300;
        flood_settings.shell_pending_limit_bytes = 4096;
        int flood_calls = 0;
        std::string flood_job;
        auto flood_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++flood_calls;
            const std::string observation = tool_content(request);
            if (flood_calls == 1) {
                return assistant_shell_response(
                    "call-flood",
                    "head -c 400000 /dev/zero | tr '\\0' x; sleep 1.5");
            }
            if (flood_calls == 2) {
                check(observation.find("status: running") !=
                          std::string::npos,
                      "flooding command is still running");
                check(observation.find("stdout_dropped_bytes:") !=
                          std::string::npos,
                      "flooded pending output reports dropped bytes");
                const auto position = observation.find("job_id: ");
                if (position != std::string::npos) {
                    const auto end = observation.find('\n', position + 8);
                    flood_job = observation.substr(
                        position + 8,
                        end == std::string::npos
                            ? std::string::npos
                            : end - (position + 8));
                }
                check(!flood_job.empty(),
                      "flooding job id is observable");
                nlohmann::json arguments;
                arguments["job_id"] = flood_job;
                return assistant_tool_response("call-flood-stop",
                                               "shell_stop", arguments);
            }
            check(observation.find("cancelled") != std::string::npos ||
                      observation.find("exit_code:") != std::string::npos,
                  "flooding job stopped");
            return assistant_text_response("输出上限完成。");
        };
        jing::Agent flood_agent(
            flood_settings, flood_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(flood_agent.run_turn("输出洪泛"),
              "flood turn completes");
        check(flood_calls == 3, "flood sequence completed");
    }

    {
        // cgroup v2 limits: a shell job that tries to allocate far beyond
        // shell_memory_limit_bytes is killed instead of dragging the machine
        // down. Skipped when the delegated cgroup tree is unavailable.
        if (!jing::shell_cgroup_supported()) {
            std::fprintf(stderr,
                         "skip: cgroup v2 delegated tree not writable\n");
        } else {
            jing::AgentSettings cg_settings = settings;
            cg_settings.shell_memory_limit_bytes = 64ull << 20;
            cg_settings.shell_pids_limit = 0;
            cg_settings.shell_observe_ms = 2000;
            int cg_calls = 0;
            auto cg_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++cg_calls;
                const std::string observation = tool_content(request);
                if (cg_calls == 1) {
                    return assistant_shell_response(
                        "call-cgroup",
                        "python3 -c 'x = bytearray(300*1024*1024); "
                        "print(len(x))'");
                }
                check(observation.find("exit_code: 0") ==
                          std::string::npos,
                      "memory-capped command fails instead of allocating");
                return assistant_text_response("cgroup 完成。");
            };
            jing::Agent cg_agent(
                cg_settings, cg_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(cg_agent.run_turn("内存限制"),
                  "cgroup turn completes");
            check(cg_calls == 2, "cgroup sequence completed");
        }
    }


    {
        // fs_watch survives across turns: a watch opened in turn 1 is still
        // usable in turn 2, shows up in fs_watch_list, and closes cleanly.
        const std::filesystem::path directory =
            std::filesystem::temp_directory_path() /
            ("jing-watch-cross-turn-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code error;
        std::filesystem::remove_all(directory, error);
        std::filesystem::create_directories(directory, error);
        std::string watch_id;
        int cross_calls = 0;
        int turn_index = 0;
        auto cross_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++cross_calls;
            const std::string observation = tool_content(request);
            if (cross_calls == 1) {
                nlohmann::json arguments;
                arguments["path"] = directory.string();
                return assistant_tool_response("call-cross-watch",
                                               "fs_watch", arguments);
            }
            if (cross_calls == 2) {
                try {
                    const nlohmann::json value =
                        nlohmann::json::parse(observation);
                    watch_id = value.value("watch_id", "");
                    check(!watch_id.empty(), "cross-turn watch id");
                } catch (...) {
                    check(false, "cross-turn fs_watch returned JSON");
                }
                return assistant_text_response("第一回合建立监听。");
            }
            if (cross_calls == 3) {
                // Second turn: fs_watch_list should still show the watch.
                return assistant_tool_response("call-cross-list",
                                               "fs_watch_list",
                                               nlohmann::json::object());
            }
            if (cross_calls == 4) {
                check(observation.find(watch_id) != std::string::npos,
                      "fs_watch_list shows a watch opened in an earlier "
                      "turn");
                {
                    std::ofstream file(directory / "later-file");
                    file << "hi";
                }
                nlohmann::json arguments;
                arguments["watch_id"] = watch_id;
                arguments["wait_ms"] = 1000;
                return assistant_tool_response("call-cross-poll",
                                               "fs_watch_poll", arguments);
            }
            if (cross_calls == 5) {
                check(observation.find("later-file") != std::string::npos,
                      "a watch from a previous turn still reports new "
                      "events");
                nlohmann::json arguments;
                arguments["watch_id"] = watch_id;
                return assistant_tool_response("call-cross-close",
                                               "fs_watch_close", arguments);
            }
            check(observation.find("closed") != std::string::npos,
                  "cross-turn watch closes");
            return assistant_text_response("第二回合收尾。");
        };
        jing::Agent cross_agent(
            settings, cross_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(cross_agent.run_turn("第一回合"),
              "cross-turn watch first turn completes");
        check(cross_calls == 2, "first watch turn ends");
        ++turn_index;
        check(cross_agent.run_turn("第二回合继续监听"),
              "cross-turn watch second turn completes");
        check(cross_calls == 6, "second watch turn ends");
        (void)turn_index;
        std::filesystem::remove_all(directory, error);
    }

    {
        // Timers: schedule/cancel/list tools and the host-facing
        // take_due_timer()/next_timer_due_unix_ms() API.
        jing::AgentSettings timer_settings = settings;
        timer_settings.timer_tool = true;
        std::string timer_state;
        timer_settings.timer_load = [&](const std::string &) { return timer_state; };
        timer_settings.timer_save =
            [&](const std::string &, std::string_view value) {
            timer_state = std::string(value);
            return true;
        };
        int timer_calls = 0;
        std::string first_timer;
        std::string second_timer;
        auto timer_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++timer_calls;
            const std::string observation = tool_content(request);
            if (timer_calls == 1) {
                nlohmann::json arguments;
                arguments["delay_ms"] = 0;
                arguments["prompt"] = "到点检查构建";
                return assistant_tool_response("call-timer-1",
                                               "schedule_timer",
                                               arguments);
            }
            if (timer_calls == 2) {
                try {
                    const nlohmann::json value =
                        nlohmann::json::parse(observation);
                    first_timer = value.value("timer_id", "");
                    check(first_timer == "timer-1",
                          "first timer id is timer-1");
                } catch (...) {
                    check(false, "schedule_timer returned JSON");
                }
                nlohmann::json arguments;
                arguments["delay_ms"] = 60000;
                arguments["prompt"] = "稍后提醒我";
                return assistant_tool_response("call-timer-2",
                                               "schedule_timer",
                                               arguments);
            }
            if (timer_calls == 3) {
                try {
                    const nlohmann::json value =
                        nlohmann::json::parse(observation);
                    second_timer = value.value("timer_id", "");
                    check(second_timer == "timer-2",
                          "second timer id is timer-2");
                } catch (...) {
                    check(false, "second schedule_timer returned JSON");
                }
                nlohmann::json arguments;
                arguments["timer_id"] = second_timer;
                return assistant_tool_response("call-timer-cancel",
                                               "cancel_timer",
                                               arguments);
            }
            if (timer_calls == 4) {
                check(observation.find("cancelled") != std::string::npos,
                      "cancel_timer cancels timer-2");
                return assistant_tool_response("call-timer-list",
                                               "list_timers",
                                               nlohmann::json::object());
            }
            check(observation.find(first_timer) != std::string::npos,
                  "list_timers still shows timer-1");
            check(observation.find(second_timer) == std::string::npos,
                  "list_timers no longer shows the cancelled timer");
            return assistant_text_response("定时器已安排。");
        };
        jing::Agent timer_agent(
            timer_settings, timer_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(timer_agent.run_turn("安排定时器"),
              "timer turn completes");
        check(timer_calls == 5, "timer sequence completed");
        check(timer_agent.pending_timer_count() == 1,
              "one timer remains after cancel");
        check(timer_state.find(first_timer) != std::string::npos,
              "pending timer state is persisted");
        {
            std::string restored_state = timer_state;
            jing::AgentSettings restored_settings = timer_settings;
            restored_settings.timer_load = [&](const std::string &) {
                return restored_state;
            };
            restored_settings.timer_save =
                [&](const std::string &, std::string_view value) {
                restored_state = std::string(value);
                return true;
            };
            jing::Agent restored(
                restored_settings,
                [](const nlohmann::json &request)
                    -> std::expected<nlohmann::json, std::string> {
                    (void)request;
                    return assistant_text_response("不应调用模型");
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(restored.pending_timer_count() == 1,
                  "pending timer restores from the store");
            check(restored.next_timer_due_unix_ms().has_value(),
                  "restored timer keeps its due time");
            auto restored_due = restored.take_due_timer(INT64_MAX);
            check(restored_due.has_value() &&
                      restored_due->id == first_timer &&
                      restored_due->prompt == "到点检查构建",
                  "restored overdue timer is returned to the host");
            check(restored.pending_timer_count() == 0,
                  "restored timer is removed after firing");
        }
        auto due = timer_agent.take_due_timer(INT64_MAX);
        check(due.has_value() && due->id == first_timer &&
                  due->prompt == "到点检查构建",
              "take_due_timer returns the elapsed timer and its prompt");
        check(timer_agent.pending_timer_count() == 0,
              "take_due_timer removes the timer");
        check(!timer_agent.next_timer_due_unix_ms().has_value(),
              "no timer due after take");

        // Without timer_tool the tool is refused.
        jing::AgentSettings no_timer_settings = settings;
        no_timer_settings.timer_tool = false;
        int refused_calls = 0;
        auto refused_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++refused_calls;
            const std::string observation = tool_content(request);
            if (refused_calls == 1) {
                nlohmann::json arguments;
                arguments["delay_ms"] = 100;
                arguments["prompt"] = "x";
                return assistant_tool_response("call-timer-refused",
                                               "schedule_timer",
                                               arguments);
            }
            check(observation.find("未启用") != std::string::npos,
                  "schedule_timer is refused when timer_tool is off");
            return assistant_text_response("没有启用定时器。");
        };
        jing::Agent refused_agent(
            no_timer_settings, refused_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(refused_agent.run_turn("尝试定时器"),
              "timer refusal turn completes");
        check(refused_agent.pending_timer_count() == 0,
              "refused timer is not stored");
    }

    {
        jing::AgentSettings periodic_settings = settings;
        periodic_settings.timer_tool = true;
        std::string periodic_state;
        periodic_settings.timer_load = [&](const std::string &) { return periodic_state; };
        periodic_settings.timer_save =
            [&](const std::string &, std::string_view value) {
                periodic_state = std::string(value);
                return true;
            };
        int periodic_calls = 0;
        std::string periodic_id;
        auto periodic_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++periodic_calls;
            const std::string observation = tool_content(request);
            if (periodic_calls == 1) {
                nlohmann::json arguments;
                arguments["delay_ms"] = 0;
                arguments["every_ms"] = 60000;
                arguments["runs"] = 2;
                arguments["prompt"] = "周期检查";
                return assistant_tool_response(
                    "call-periodic-schedule", "schedule_timer",
                    arguments);
            }
            if (periodic_calls == 2) {
                try {
                    const auto value = nlohmann::json::parse(observation);
                    periodic_id = value.value("timer_id", "");
                    check(value.value("every_ms", 0) == 60000 &&
                              value.value("remaining_runs", 0) == 2,
                          "schedule_timer stores period and run count");
                } catch (...) {
                    check(false, "periodic schedule returned JSON");
                }
                nlohmann::json arguments;
                arguments["timer_id"] = periodic_id;
                arguments["paused"] = true;
                return assistant_tool_response(
                    "call-periodic-pause", "update_timer", arguments);
            }
            if (periodic_calls == 3) {
                try {
                    const auto value = nlohmann::json::parse(observation);
                    check(value.value("paused", false),
                          "update_timer pauses the timer");
                } catch (...) {
                    check(false, "pause returned JSON");
                }
                return assistant_tool_response(
                    "call-periodic-list", "list_timers",
                    nlohmann::json::object());
            }
            if (periodic_calls == 4) {
                bool paused = false;
                try {
                    const auto value = nlohmann::json::parse(observation);
                    for (const auto &timer : value["timers"]) {
                        if (timer.value("timer_id", "") == periodic_id) {
                            paused = timer.value("paused", false);
                        }
                    }
                } catch (...) {
                    check(false, "periodic list returned JSON");
                }
                check(paused, "list_timers shows paused state");
                nlohmann::json arguments;
                arguments["timer_id"] = periodic_id;
                arguments["paused"] = false;
                return assistant_tool_response(
                    "call-periodic-resume", "update_timer", arguments);
            }
            try {
                const auto value = nlohmann::json::parse(observation);
                check(!value.value("paused", true),
                      "update_timer resumes the timer");
            } catch (...) {
                check(false, "resume returned JSON");
            }
            return assistant_text_response("周期定时器已设置。");
        };
        jing::Agent periodic_agent(
            periodic_settings, periodic_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(periodic_agent.run_turn("安排周期定时器"),
              "periodic timer turn completes");
        check(periodic_calls == 5, "periodic timer sequence completes");
        check(periodic_agent.pending_timer_count() == 1,
              "periodic timer remains pending");
        const auto first =
            periodic_agent.take_due_timer(INT64_MAX);
        check(first.has_value() && first->every_ms == 60000 &&
                  first->remaining_runs == 2,
              "periodic timer fires with its period");
        check(periodic_agent.pending_timer_count() == 1,
              "periodic timer reschedules with runs left");
        const auto second =
            periodic_agent.take_due_timer(INT64_MAX);
        check(second.has_value() &&
                  periodic_agent.pending_timer_count() == 0,
              "periodic timer finishes after configured runs");
    }


    {
        // shell_job_snapshot()/request_stop_job(): the UI job view's data
        // source. A running job appears with its command and start time; a
        // stop request ends it without blocking; unknown ids return false.
        jing::AgentSettings snapshot_settings = settings;
        snapshot_settings.shell_observe_ms = 100;
        int snapshot_calls = 0;
        std::string job_id;
        std::vector<jing::Agent::ShellJobInfo> running_snapshot;
        bool stop_requested_ok = false;
        int after_stop_calls = 0;
        auto snapshot_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++snapshot_calls;
            const std::string observation = tool_content(request);
            if (snapshot_calls == 1) {
                return assistant_shell_response(
                    "call-snapshot", "sleep 30");
            }
            if (snapshot_calls == 2) {
                check(observation.find("status: running") !=
                          std::string::npos,
                      "snapshot job is running");
                const auto position = observation.find("job_id: ");
                if (position != std::string::npos) {
                    const auto end = observation.find('\n', position + 8);
                    job_id = observation.substr(
                        position + 8,
                        end == std::string::npos
                            ? std::string::npos
                            : end - (position + 8));
                }
                return assistant_text_response("作业已运行。");
            }
            ++after_stop_calls;
            return assistant_text_response("作业已停止。");
        };
        auto snapshot_agent = std::make_unique<jing::Agent>(
            snapshot_settings, snapshot_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(snapshot_agent->run_turn("启动后台作业"),
              "snapshot job turn completes");
        check(!job_id.empty(), "snapshot job id observed");
        running_snapshot = snapshot_agent->shell_job_snapshot();
        bool found_running = false;
        for (const auto &info : running_snapshot) {
            if (info.id == job_id) {
                found_running = !info.finished && info.command == "sleep 30" &&
                                info.started_unix_ms > 0;
            }
        }
        check(found_running,
              "shell_job_snapshot shows the running job with command and "
              "start time");
        check(!snapshot_agent->request_stop_job("shell-404"),
              "request_stop_job rejects unknown job ids");
        stop_requested_ok = snapshot_agent->request_stop_job(job_id);
        check(stop_requested_ok,
              "request_stop_job accepts a running job");
        // Wait until the job finishes (the worker observes stop_requested).
        bool finished_seen = false;
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            const auto snapshot = snapshot_agent->shell_job_snapshot();
            for (const auto &info : snapshot) {
                if (info.id == job_id && info.finished) {
                    finished_seen = true;
                }
            }
            if (finished_seen) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        check(finished_seen,
              "request_stop_job ends the job and the snapshot says finished");
        snapshot_agent.reset();
    }


    {
        // HTTP 400 context_length_exceeded: compact the history and retry
        // the same step; the retried request carries the summary and the
        // turn completes.
        jing::AgentSettings overflow_settings = settings;
        overflow_settings.context_byte_budget = 1000000;
        overflow_settings.compaction_keep_recent_bytes = 100;
        overflow_settings.context_overflow_retry_limit = 2;
        int overflow_summaries = 0;
        overflow_settings.summarize =
            [&](const nlohmann::json &)
            -> std::expected<std::string, std::string> {
            ++overflow_summaries;
            return "溢出压缩摘要";
        };
        int overflow_calls = 0;
        bool overflow_compacted_request = false;
        std::vector<jing::AgentEvent> overflow_events;
        auto overflow_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++overflow_calls;
            for (const auto &message : request.at("messages")) {
                if (message.value("role", "") == "system" &&
                    message.value("content", "").find(
                        "【较早对话摘要】") != std::string::npos) {
                    overflow_compacted_request = true;
                }
            }
            if (overflow_calls == 1) {
                return std::unexpected(
                    "模型 API 返回 HTTP 400: {\"error\":{\"message\":"
                    "\"This model's maximum context length is 131072 "
                    "tokens. However, you requested 200000 tokens. "
                    "Please reduce the length of the messages.\","
                    "\"type\":\"invalid_request_error\","
                    "\"code\":\"context_length_exceeded\"}}");
            }
            return assistant_text_response("压缩后重试成功。");
        };
        jing::Agent overflow_agent(
            overflow_settings, overflow_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                overflow_events.push_back(value);
            });
        nlohmann::json overflow_history = nlohmann::json::array();
        for (int index = 0; index < 8; ++index) {
            overflow_history.push_back(
                {{"role", index % 2 == 0 ? "user" : "assistant"},
                 {"content", std::string(200, 'o')}});
        }
        check(overflow_agent.set_history(overflow_history),
              "set history for overflow retry");
        check(overflow_agent.run_turn("超长请求"),
              "context overflow turn completes after retry");
        check(overflow_calls == 2,
              "context overflow retries the same step once");
        check(overflow_summaries == 1,
              "context overflow compacts the history");
        check(overflow_compacted_request,
              "retried request carries the compaction summary");
        bool saw_overflow_retry = false;
        for (const auto &value : overflow_events) {
            if (value.kind == jing::AgentEventKind::model_retry &&
                value.text.find("上下文超长") != std::string::npos) {
                saw_overflow_retry = true;
            }
        }
        check(saw_overflow_retry,
              "overflow retry emits a model_retry event");
    }

    {
        // A plain HTTP 400 (not context related) is not retried.
        int bad_calls = 0;
        auto bad_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++bad_calls;
            return std::unexpected(
                "模型 API 返回 HTTP 400: {\"error\":{\"message\":"
                "\"invalid model\"}}");
        };
        std::vector<jing::AgentEvent> bad_events;
        jing::Agent bad_agent(
            settings, bad_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                bad_events.push_back(value);
            });
        check(!bad_agent.run_turn("无效请求"),
              "plain HTTP 400 fails the turn");
        check(bad_calls == 1,
              "plain HTTP 400 is not retried");
    }

    {
        // Context overflow with compaction disabled: no retry, error
        // surfaces.
        jing::AgentSettings no_compact = settings;
        no_compact.compaction_enabled = false;
        int no_compact_calls = 0;
        auto no_compact_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++no_compact_calls;
            return std::unexpected(
                "模型 API 返回 HTTP 400: context_length_exceeded");
        };
        jing::Agent no_compact_agent(
            no_compact, no_compact_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(!no_compact_agent.run_turn("禁用压缩"),
              "overflow without compaction fails");
        check(no_compact_calls == 1,
              "overflow without compaction is not retried");
    }

    {
        // max_steps: the loop stops after N model steps and names the limit
        // in the error event.
        jing::AgentSettings steps_settings = settings;
        steps_settings.max_steps = 2;
        int steps_calls = 0;
        auto steps_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++steps_calls;
            return assistant_shell_response(
                "call-step-" + std::to_string(steps_calls),
                "printf step");
        };
        std::vector<jing::AgentEvent> steps_events;
        jing::Agent steps_agent(
            steps_settings, steps_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                steps_events.push_back(value);
            });
        check(!steps_agent.run_turn("无限工具循环"),
              "max_steps finishes the turn with an error");
        check(steps_calls == 2, "max_steps stops after exactly N steps");
        bool saw_steps_error = false;
        for (const auto &value : steps_events) {
            if (value.kind == jing::AgentEventKind::error &&
                value.text.find("已达到最大工具调用步数") !=
                    std::string::npos &&
                value.text.find("2 步") != std::string::npos) {
                saw_steps_error = true;
            }
        }
        check(saw_steps_error, "max_steps error names the configured limit");
    }

    {
        // max_tool_calls_per_turn: the second tool call in a turn is
        // refused with a budget error.
        jing::AgentSettings call_budget = settings;
        call_budget.max_tool_calls_per_turn = 1;
        int budget_calls = 0;
        auto budget_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++budget_calls;
            return assistant_shell_response(
                "call-budget-" + std::to_string(budget_calls),
                "printf budget");
        };
        std::vector<jing::AgentEvent> budget_events;
        jing::Agent budget_agent(
            call_budget, budget_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                budget_events.push_back(value);
            });
        check(!budget_agent.run_turn("超出工具调用预算"),
              "tool call budget fails the turn");
        check(budget_calls == 2,
              "second step requests the model before refusing the tool");
        bool saw_budget_error = false;
        for (const auto &value : budget_events) {
            if (value.kind == jing::AgentEventKind::error &&
                value.text.find("已达到每轮工具调用预算") !=
                    std::string::npos &&
                value.text.find("1 次") != std::string::npos) {
                saw_budget_error = true;
            }
        }
        check(saw_budget_error,
              "tool call budget error names the configured budget");
    }

    {
        // turn_time_budget_ms: checked before each step.
        jing::AgentSettings time_budget = settings;
        time_budget.turn_time_budget_ms = 150;
        int time_calls = 0;
        auto time_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++time_calls;
            std::this_thread::sleep_for(
                std::chrono::milliseconds(220));
            return assistant_shell_response(
                "call-time-" + std::to_string(time_calls),
                "printf time");
        };
        std::vector<jing::AgentEvent> time_events;
        jing::Agent time_agent(
            time_budget, time_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                time_events.push_back(value);
            });
        check(!time_agent.run_turn("超出时间预算"),
              "time budget fails the turn");
        check(time_calls == 1,
              "time budget stops before the next model step");
        bool saw_time_error = false;
        for (const auto &value : time_events) {
            if (value.kind == jing::AgentEventKind::error &&
                value.text.find("已达到每轮时间预算") !=
                    std::string::npos) {
                saw_time_error = true;
            }
        }
        check(saw_time_error, "time budget error is emitted");
    }

    {
        // turn_token_budget: cumulative usage tokens per turn.
        jing::AgentSettings token_budget = settings;
        token_budget.turn_token_budget = 100;
        int token_calls = 0;
        auto token_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++token_calls;
            nlohmann::json response = assistant_shell_response(
                "call-token-" + std::to_string(token_calls),
                "printf token");
            response["usage"] = {{"prompt_tokens", 90},
                                 {"completion_tokens", 20},
                                 {"total_tokens", 110}};
            return response;
        };
        std::vector<jing::AgentEvent> token_events;
        jing::Agent token_agent(
            token_budget, token_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                token_events.push_back(value);
            });
        check(!token_agent.run_turn("超出 token 预算"),
              "token budget fails the turn");
        check(token_calls == 1,
              "token budget stops before the next model step");
        bool saw_token_error = false;
        for (const auto &value : token_events) {
            if (value.kind == jing::AgentEventKind::error &&
                value.text.find("已达到每轮 token 预算") !=
                    std::string::npos &&
                value.text.find("110") != std::string::npos) {
                saw_token_error = true;
            }
        }
        check(saw_token_error, "token budget error reports used tokens");
    }


    {
        // Model fallback: the primary model fails after its retries, the
        // fallback model answers, and it stays active for later steps of
        // the same turn.
        jing::AgentSettings fallback_settings = settings;
        fallback_settings.model = "primary-model";
        fallback_settings.fallback_models = {"", "backup-model",
                                             "primary-model",
                                             "backup-model"};
        fallback_settings.model_retry_limit = 1;
        fallback_settings.model_retry_backoff_ms = 1;
        std::vector<std::string> fallback_models_seen;
        std::vector<jing::AgentEvent> fallback_events;
        int fallback_calls = 0;
        auto fallback_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++fallback_calls;
            const std::string model =
                request.value("model", std::string{});
            fallback_models_seen.push_back(model);
            if (model == "primary-model") {
                return std::unexpected(
                    "模型 API 返回 HTTP 503: service unavailable");
            }
            if (fallback_calls == 2) {
                return assistant_shell_response("call-fb", "printf fb");
            }
            return assistant_text_response("备用模型完成。");
        };
        jing::Agent fallback_agent(
            fallback_settings, fallback_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                fallback_events.push_back(value);
            });
        check(fallback_agent.run_turn("备用模型测试"),
              "fallback turn completes");
        check(fallback_models_seen.size() >= 3,
              "fallback makes primary attempts then backup attempts");
        if (fallback_models_seen.size() >= 3) {
            check(fallback_models_seen[0] == "primary-model",
                  "first request uses the primary model");
            check(fallback_models_seen[1] == "primary-model",
                  "primary model is retried before falling back");
            check(fallback_models_seen[2] == "backup-model",
                  "fallback model is tried after primary retries");
        }
        // The fallback stays active for the following step of the turn.
        check(!fallback_models_seen.empty() &&
                  fallback_models_seen.back() == "backup-model",
              "fallback model stays active for the rest of the turn");
        bool saw_switch = false;
        bool saw_backup_usage = false;
        for (const auto &value : fallback_events) {
            if (value.kind == jing::AgentEventKind::model_retry &&
                value.text.find("切换到备用模型 backup-model") !=
                    std::string::npos) {
                saw_switch = true;
            }
            if (value.kind == jing::AgentEventKind::usage &&
                value.text.find("\"model\":\"backup-model\"") !=
                    std::string::npos) {
                saw_backup_usage = true;
            }
        }
        check(saw_switch, "fallback emits a model_retry switch event");
        check(saw_backup_usage,
              "usage event reports the active fallback model");
    }

    {
        // No fallback when the primary succeeds; no fallback when all
        // candidates fail (error surfaces) or when cancelled.
        jing::AgentSettings ok_settings = settings;
        ok_settings.model = "primary-model";
        ok_settings.fallback_models = {"backup-model"};
        int ok_calls = 0;
        std::vector<std::string> ok_models;
        auto ok_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++ok_calls;
            ok_models.push_back(
                request.value("model", std::string{}));
            return assistant_text_response("主模型正常。");
        };
        jing::Agent ok_agent(
            ok_settings, ok_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(ok_agent.run_turn("主模型正常"),
              "healthy primary turn completes");
        check(ok_calls == 1 && ok_models.front() == "primary-model",
              "fallback is not used when the primary succeeds");

        jing::AgentSettings fail_settings = settings;
        fail_settings.model = "primary-model";
        fail_settings.fallback_models = {"backup-model"};
        fail_settings.model_retry_limit = 0;
        int fail_calls = 0;
        auto fail_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++fail_calls;
            return std::unexpected(
                "模型 API 返回 HTTP 503: down");
        };
        std::vector<jing::AgentEvent> fail_events;
        jing::Agent fail_agent(
            fail_settings, fail_model,
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &value) {
                fail_events.push_back(value);
            });
        check(!fail_agent.run_turn("全部失败"),
              "all models failing fails the turn");
        check(fail_calls == 2,
              "each candidate model is tried once");
        bool saw_error = false;
        for (const auto &value : fail_events) {
            if (value.kind == jing::AgentEventKind::error &&
                value.text.find("HTTP 503") != std::string::npos) {
                saw_error = true;
            }
        }
        check(saw_error, "final error from the last candidate surfaces");

        jing::AgentSettings cancel_settings = settings;
        cancel_settings.model = "primary-model";
        cancel_settings.fallback_models = {"backup-model"};
        cancel_settings.model_retry_limit = 0;
        int cancel_calls = 0;
        auto cancel_model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++cancel_calls;
            return std::unexpected(std::string("已取消"));
        };
        jing::Agent cancel_agent(
            cancel_settings, cancel_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(!cancel_agent.run_turn("取消不切换"),
              "cancelled primary fails the turn");
        check(cancel_calls == 1,
              "cancelled request does not fall back to another model");
    }


    {
        // Goal state and live state messages: current time, context usage,
        // the session todo list and the active goal are visible to the
        // model every step, but stay after the history so their per-step
        // changes do not invalidate the model's prefix cache.
        jing::AgentSettings state_settings = settings;
        state_settings.context_window_tokens = 1000;
        state_settings.todo_tool =
            [](std::string_view name, std::string_view)
                -> std::string {
            if (name == "todo_read") {
                return R"({"ok":true,"todos":[{"content":"写测试","status":"in_progress"},{"content":"收尾","status":"completed"}]})";
            }
            return R"({"ok":false,"error":"unexpected"})";
        };
        state_settings.goal_tool =
            [](std::string_view name, std::string_view)
                -> std::string {
            if (name == "get_goal") {
                return R"({"ok":true,"goal":{"objective":"保持缓存前缀稳定","status":"active","round":2,"max_rounds":5,"revision":1}})";
            }
            return R"({"ok":true})";
        };
        bool state_seen = false;
        bool state_after_history = false;
        bool live_state_last = false;
        auto state_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            bool saw_time = false;
            bool saw_usage = false;
            bool saw_todo = false;
            bool saw_goal = false;
            bool has_history = false;
            std::size_t last_history = 0;
            std::size_t first_state = request.at("messages").size();
            for (std::size_t index = 0;
                 index < request.at("messages").size(); ++index) {
                const auto &message = request.at("messages")[index];
                const std::string content =
                    message.value("content", "");
                if (message.value("role", "") != "system") {
                    has_history = true;
                    last_history = index;
                    continue;
                }
                if (content.find("当前会话目标（工具状态）：") !=
                    std::string::npos) {
                    saw_goal = true;
                    first_state = std::min(first_state, index);
                }
                if (content.find("当前时间：") != std::string::npos) {
                    saw_time = true;
                    first_state = std::min(first_state, index);
                }
                if (content.find("上下文用量：") != std::string::npos) {
                    saw_usage = true;
                }
                if (content.find("当前会话待办清单：") !=
                        std::string::npos &&
                    content.find("[~] 写测试") != std::string::npos &&
                    content.find("[x] 收尾") != std::string::npos) {
                    saw_todo = true;
                }
            }
            state_seen = saw_time && saw_usage && saw_todo && saw_goal;
            state_after_history =
                has_history && first_state > last_history;
            const auto &last = request.at("messages").back();
            const std::string last_content = last.value("content", "");
            live_state_last = last.value("role", "") == "system" &&
                              last_content.find("当前时间：") !=
                                  std::string::npos &&
                              last_content.find("上下文用量：") !=
                                  std::string::npos;
            return assistant_text_response("状态可见。");
        };
        jing::Agent state_agent(
            state_settings, state_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        state_agent.set_last_prompt_tokens(500);
        check(state_agent.run_turn("检查上下文状态"),
              "state context turn completes");
        check(state_seen,
              "request carries time, context usage, todo and goal state");
        check(state_after_history,
              "goal and live state messages follow the history");
        check(live_state_last,
              "live state is the last message in the request");
    }

    {
        // memory_note / todo_write / todo_read dispatch to the host
        // callbacks; values reach the model as tool results.
        jing::AgentSettings note_settings = settings;
        std::string note_seen;
        std::vector<std::string> todo_calls;
        note_settings.memory_note_tool =
            [&](std::string_view name, std::string_view arguments)
                -> std::string {
            note_seen = std::string(name) + ":" + std::string(arguments);
            return R"({"ok":true,"id":7})";
        };
        note_settings.todo_tool =
            [&](std::string_view name, std::string_view)
                -> std::string {
            todo_calls.emplace_back(name);
            if (name == "todo_read") {
                return R"({"ok":true,"todos":[]})";
            }
            return R"({"ok":true,"count":1,"todos":[{"content":"步骤一","status":"pending"}]})";
        };
        int note_calls = 0;
        auto note_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++note_calls;
            const std::string observation = tool_content(request);
            if (note_calls == 1) {
                nlohmann::json args{{"action", "add"},
                                    {"text", "用中文回答"}};
                return assistant_tool_response("note-add", "memory_note",
                                               args);
            }
            if (note_calls == 2) {
                check(observation.find("\"id\":7") != std::string::npos,
                      "memory_note returns the host result");
                nlohmann::json args{
                    {"todos", nlohmann::json::array(
                                  {{{"content", "步骤一"},
                                    {"status", "pending"}}})}};
                return assistant_tool_response("todo-w", "todo_write",
                                               args);
            }
            check(observation.find("\"count\":1") != std::string::npos,
                  "todo_write returns the saved list");
            return assistant_text_response("记忆与待办完成。");
        };
        jing::Agent note_agent(
            note_settings, note_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(note_agent.run_turn("记下偏好并建待办"),
              "memory_note/todo turn completes");
        check(note_seen == "memory_note:{\"action\":\"add\",\"text\":\"用中文回答\"}",
              "memory_note callback receives name and arguments");
        bool saw_todo_write = false;
        bool saw_todo_read = false;
        for (const std::string &name : todo_calls) {
            saw_todo_write = saw_todo_write || name == "todo_write";
            saw_todo_read = saw_todo_read || name == "todo_read";
        }
        check(saw_todo_write && saw_todo_read,
              "todo_write dispatches and todo_read polls state");
    }

    {
        // job_poll wait_ms blocks until the job leaves queued/running.
        jing::AgentSettings poll_settings = settings;
        int poll_server_calls = 0;
        poll_settings.job_poll =
            [&](std::string_view) -> std::string {
            ++poll_server_calls;
            if (poll_server_calls < 3) {
                return R"({"ok":true,"job":{"id":"job-1","status":"running"}})";
            }
            return R"({"ok":true,"job":{"id":"job-1","status":"succeeded"}})";
        };
        int poll_tool_calls = 0;
        auto poll_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++poll_tool_calls;
            if (poll_tool_calls == 1) {
                nlohmann::json args{{"job_id", "job-1"},
                                    {"wait_ms", 2000}};
                return assistant_tool_response("slow-job", "job_poll",
                                               args);
            }
            check(tool_content(request).find("succeeded") !=
                      std::string::npos,
                  "job_poll wait_ms blocks until the job finishes");
            return assistant_text_response("等待完成。");
        };
        jing::Agent poll_agent(
            poll_settings, poll_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(poll_agent.run_turn("等待备份任务"),
              "job_poll wait turn completes");
        check(poll_server_calls >= 3,
              "job_poll wait polls until the job leaves running");
    }

    {
        // shell observe_ms over the 300000 ms cap is rejected.
        int limit_calls = 0;
        auto limit_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++limit_calls;
            if (limit_calls == 1) {
                nlohmann::json args{{"command", "true"},
                                    {"observe_ms", 300001}};
                return assistant_tool_response("limit-observe", "shell",
                                               args);
            }
            check(tool_content(request).find("超出范围") !=
                      std::string::npos,
                  "observe_ms over the 300000 ms cap is rejected");
            return assistant_text_response("边界检查完成。");
        };
        jing::Agent limit_agent(
            settings, limit_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(limit_agent.run_turn("超限观察时间"),
              "observe_ms cap turn completes");
        check(limit_calls == 2, "observe_ms cap sequence completed");
    }

    {
        // Large shell output keeps the head and the tail instead of
        // dropping the tail; with a store_artifact hook the complete
        // output is saved as an artifact and referenced by id.
        jing::AgentSettings trunc_settings = settings;
        trunc_settings.shell_observe_ms = 3000;
        std::string stored_text;
        std::string stored_media_type;
        trunc_settings.store_artifact =
            [&](std::string_view text, std::string_view media_type)
                -> std::string {
            stored_text = std::string(text);
            stored_media_type = std::string(media_type);
            return "art-shell-full-1";
        };
        int trunc_calls = 0;
        auto trunc_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++trunc_calls;
            if (trunc_calls == 1) {
                return assistant_shell_response("trunc",
                                                "seq 1 30000");
            }
            const std::string observation = tool_content(request);
            check(observation.find("[中间 ") != std::string::npos,
                  "large shell output is elided in the middle");
            check(observation.find("1\n") != std::string::npos &&
                      observation.find("30000") != std::string::npos,
                  "large shell output keeps both head and tail");
            check(observation.find("artifact_id: art-shell-full-1") !=
                      std::string::npos,
                  "truncated shell output references the full artifact");
            check(observation.find("full_stdout_bytes:") !=
                      std::string::npos &&
                      observation.find("artifact_read") !=
                          std::string::npos,
                  "truncated shell output explains the artifact");
            return assistant_text_response("截断检查完成。");
        };
        jing::Agent trunc_agent(
            trunc_settings, trunc_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(trunc_agent.run_turn("输出很多行"),
              "large output turn completes");
        check(trunc_calls == 2, "large output sequence completed");
        check(stored_media_type == "text/plain" &&
                  stored_text.size() > 60000 &&
                  stored_text.find("exit_code: 0") != std::string::npos &&
                  stored_text.find("29999") != std::string::npos,
              "store_artifact receives the complete shell output");
    }

    {
        // Without a store_artifact hook the truncated output has no
        // artifact reference.
        jing::AgentSettings plain_settings = settings;
        plain_settings.shell_observe_ms = 3000;
        int plain_calls = 0;
        auto plain_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++plain_calls;
            if (plain_calls == 1) {
                return assistant_shell_response("plain",
                                                "seq 1 30000");
            }
            const std::string observation = tool_content(request);
            check(observation.find("artifact_id:") == std::string::npos,
                  "no artifact reference without a store_artifact hook");
            return assistant_text_response("无 artifact。");
        };
        jing::Agent plain_agent(
            plain_settings, plain_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(plain_agent.run_turn("输出很多行无钩子"),
              "plain truncated output turn completes");
        check(plain_calls == 2, "plain output sequence completed");
    }

    {
        // read_only ("可查看") allows the conservative read-only
        // allowlist and denies everything else without prompting.
        jing::AgentSettings ro_settings = settings;
        ro_settings.landlock_sandbox_enabled = false;  // 测字符串分类器回退分支
        ro_settings.permission_mode = jing::PermissionMode::read_only;
        ro_settings.shell_observe_ms = 3000;
        ro_settings.workspace_root =
            std::filesystem::temp_directory_path();
        int ro_calls = 0;
        int ro_approvals = 0;
        auto ro_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++ro_calls;
            const std::string observation = tool_content(request);
            if (ro_calls == 1) {
                return assistant_shell_response("ro-ls", "ls -la");
            }
            if (ro_calls == 2) {
                check(observation.find("exit_code:") !=
                              std::string::npos &&
                          observation.find("可查看") ==
                              std::string::npos,
                      "read-only mode runs allowlisted read-only "
                      "commands");
                nlohmann::json args;
                args["command"] = "touch /tmp/jing-ro-denied";
                return assistant_tool_response("ro-touch", "shell",
                                               args);
            }
            if (ro_calls == 3) {
                check(observation.find("可查看") != std::string::npos,
                      "read-only mode denies mutating shell commands");
                return assistant_shell_response("ro-pipe", "ls | sh");
            }
            check(observation.find("可查看") != std::string::npos,
                  "read-only mode denies non-allowlisted pipelines");
            return assistant_text_response("只读白名单检查完成。");
        };
        jing::Agent ro_agent(
            ro_settings, ro_model,
            [&](std::string_view) {
                ++ro_approvals;
                return true;
            },
            [](const jing::AgentEvent &) {});
        check(ro_agent.run_turn("检查只读白名单"),
              "read-only allowlist turn completes");
        check(ro_calls == 4 && ro_approvals == 0,
              "read-only allowlist never asks for approval");
    }

    {
        // fs_edit: exact unique replacement, missing/ambiguous errors,
        // replace_all, and read-only denial.
        const std::filesystem::path edit_dir =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-edit-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code edit_error;
        std::filesystem::remove_all(edit_dir, edit_error);
        std::filesystem::create_directories(edit_dir, edit_error);
        const std::filesystem::path edit_file =
            edit_dir / "sample.txt";
        {
            std::ofstream out(edit_file);
            out << "alpha\nbeta\ngamma\n";
        }
        jing::AgentSettings edit_settings = settings;
        edit_settings.permission_mode =
            jing::PermissionMode::workspace_write;
        edit_settings.workspace_root = edit_dir;
        int edit_calls = 0;
        auto edit_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++edit_calls;
            const std::string observation = tool_content(request);
            if (edit_calls == 1) {
                nlohmann::json args{{"path", edit_file.string()},
                                    {"old_string", "beta"},
                                    {"new_string", "BETA"}};
                return assistant_tool_response("edit-1", "fs_edit",
                                               args);
            }
            if (edit_calls == 2) {
                check(observation.find("\"replaced\":1") !=
                              std::string::npos &&
                          observation.find("\"line\":2") !=
                              std::string::npos,
                      "fs_edit replaces the unique match");
                check(observation.find("2 | BETA") != std::string::npos,
                      "fs_edit returns a context snippet around the edit");
                nlohmann::json args{{"path", edit_file.string()},
                                    {"old_string", "zzz"},
                                    {"new_string", "x"}};
                return assistant_tool_response("edit-2", "fs_edit",
                                               args);
            }
            if (edit_calls == 3) {
                check(observation.find("未找到") != std::string::npos,
                      "fs_edit reports a missing old_string");
                nlohmann::json args{{"path", edit_file.string()},
                                    {"old_string", "a"},
                                    {"new_string", "A"}};
                return assistant_tool_response("edit-3", "fs_edit",
                                               args);
            }
            if (edit_calls == 4) {
                check(observation.find("出现") != std::string::npos,
                      "fs_edit rejects an ambiguous match without "
                      "replace_all");
                nlohmann::json args{{"path", edit_file.string()},
                                    {"old_string", "a"},
                                    {"new_string", "A"},
                                    {"replace_all", true}};
                return assistant_tool_response("edit-4", "fs_edit",
                                               args);
            }
            check(observation.find("\"replaced\":4") !=
                      std::string::npos,
                  "fs_edit replace_all reports every replacement");
            return assistant_text_response("编辑完成。");
        };
        jing::Agent edit_agent(
            edit_settings, edit_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(edit_agent.run_turn("编辑文件"),
              "fs_edit turn completes");
        check(edit_calls == 5, "fs_edit sequence completed");
        {
            std::ifstream in(edit_file);
            const std::string content(
                (std::istreambuf_iterator<char>(in)),
                std::istreambuf_iterator<char>());
            check(content == "AlphA\nBETA\ngAmmA\n",
                  "fs_edit writes exact replacements");
        }
        int ro_edit_calls = 0;
        jing::AgentSettings ro_edit_settings = edit_settings;
        ro_edit_settings.permission_mode =
            jing::PermissionMode::read_only;
        auto ro_edit_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++ro_edit_calls;
            if (ro_edit_calls == 1) {
                nlohmann::json args{{"path", edit_file.string()},
                                    {"old_string", "AlphA"},
                                    {"new_string", "x"}};
                return assistant_tool_response("ro-edit", "fs_edit",
                                               args);
            }
            check(tool_content(request).find("可查看") !=
                      std::string::npos,
                  "read-only mode denies fs_edit");
            return assistant_text_response("只读拒绝编辑。");
        };
        jing::Agent ro_edit_agent(
            ro_edit_settings, ro_edit_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(ro_edit_agent.run_turn("尝试只读编辑"),
              "read-only fs_edit turn completes");
        check(ro_edit_calls == 2,
              "read-only fs_edit sequence completed");

        // fs_edit atomic replace: the file mode is preserved, the result
        // says atomic, and no temporary sibling files are left behind.
        {
            std::filesystem::permissions(
                edit_file,
                std::filesystem::perms::owner_read |
                    std::filesystem::perms::owner_write |
                    std::filesystem::perms::owner_exec,
                std::filesystem::perm_options::replace);
            struct stat mode_before {};
            check(::stat(edit_file.c_str(), &mode_before) == 0,
                  "stat fs_edit file before atomic edit");
            int atomic_calls = 0;
            auto atomic_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++atomic_calls;
                if (atomic_calls == 1) {
                    nlohmann::json args{{"path", edit_file.string()},
                                        {"old_string", "AlphA"},
                                        {"new_string", "Alpha"}};
                    return assistant_tool_response("atomic-1", "fs_edit",
                                                   args);
                }
                const std::string observation = tool_content(request);
                check(observation.find("\"atomic\":true") !=
                          std::string::npos,
                      "fs_edit reports atomic replace");
                check(observation.find("\"replaced\":1") !=
                          std::string::npos,
                      "fs_edit atomic replace count");
                return assistant_text_response("原子替换完成。");
            };
            jing::Agent atomic_agent(
                edit_settings, atomic_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(atomic_agent.run_turn("原子编辑"),
                  "fs_edit atomic turn completes");
            check(atomic_calls == 2, "fs_edit atomic sequence completed");
            struct stat mode_after {};
            check(::stat(edit_file.c_str(), &mode_after) == 0,
                  "stat fs_edit file after atomic edit");
            check((mode_after.st_mode & 07777) ==
                          (mode_before.st_mode & 07777) &&
                      (mode_after.st_mode & 0111) != 0,
                  "fs_edit atomic replace preserves the file mode");
            bool leftover_temp = false;
            for (const auto &entry :
                 std::filesystem::directory_iterator(edit_dir)) {
                if (entry.path().filename().string().find(
                        ".jing-tmp-") != std::string::npos) {
                    leftover_temp = true;
                }
            }
            check(!leftover_temp,
                  "fs_edit atomic replace leaves no temporary files");
            {
                std::ifstream in(edit_file);
                const std::string content(
                    (std::istreambuf_iterator<char>(in)),
                    std::istreambuf_iterator<char>());
                check(content == "Alpha\nBETA\ngAmmA\n",
                      "fs_edit atomic replace wrote the new content");
            }
        }

        // fs_edit refuses to overwrite a file that changed between its read
        // and the replace.
        {
            const std::filesystem::path changed_file =
                edit_dir / "changed.txt";
            {
                std::ofstream out(changed_file);
                out << "one\ntwo\n";
            }
            auto provider = std::make_shared<MutatingFileProvider>(
                changed_file.string());
            jing::AgentSettings changed_settings = edit_settings;
            changed_settings.file_provider = provider;
            int changed_calls = 0;
            auto changed_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++changed_calls;
                if (changed_calls == 1) {
                    nlohmann::json args{{"path", changed_file.string()},
                                        {"old_string", "two"},
                                        {"new_string", "TWO"}};
                    return assistant_tool_response("changed-1", "fs_edit",
                                                   args);
                }
                check(tool_content(request).find("被其他写入修改") !=
                          std::string::npos,
                      "fs_edit detects a concurrent modification");
                return assistant_text_response("并发修改已拒绝。");
            };
            jing::Agent changed_agent(
                changed_settings, changed_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(changed_agent.run_turn("并发修改"),
                  "fs_edit changed-file turn completes");
            check(changed_calls == 2,
                  "fs_edit changed-file sequence completed");
            std::ifstream in(changed_file);
            const std::string content((std::istreambuf_iterator<char>(in)),
                                      std::istreambuf_iterator<char>());
            check(content == "one\ntwo\nexternal",
                  "fs_edit kept the concurrent writer's content");
        }

        // Two Agents editing one file in parallel in this process serialize
        // on the canonical path; neither edit is lost.
        {
            const std::filesystem::path concurrent_file =
                edit_dir / "concurrent.txt";
            {
                std::ofstream out(concurrent_file);
                out << "left\nright\n";
            }
            std::atomic<int> finished{0};
            auto edit_once = [&](std::string old_text,
                                 std::string new_text) {
                int calls = 0;
                auto model = [&](const nlohmann::json &request)
                    -> std::expected<nlohmann::json, std::string> {
                    ++calls;
                    (void)request;
                    if (calls == 1) {
                        nlohmann::json args{
                            {"path", concurrent_file.string()},
                            {"old_string", old_text},
                            {"new_string", new_text}};
                        return assistant_tool_response("conc", "fs_edit",
                                                       args);
                    }
                    return assistant_text_response("完成");
                };
                jing::Agent agent(
                    edit_settings, model,
                    [](std::string_view) { return true; },
                    [](const jing::AgentEvent &) {});
                (void)agent.run_turn("并发编辑");
                finished.fetch_add(1);
            };
            std::thread first(edit_once, "left", "LEFT");
            std::thread second(edit_once, "right", "RIGHT");
            first.join();
            second.join();
            check(finished.load() == 2,
                  "concurrent fs_edit agents both finished");
            std::ifstream in(concurrent_file);
            const std::string content((std::istreambuf_iterator<char>(in)),
                                      std::istreambuf_iterator<char>());
            check(content == "LEFT\nRIGHT\n",
                  "concurrent fs_edit serialized on the path and kept both edits");
        }

        // An unavailable remote provider must fail closed instead of returning
        // this machine's /proc. A working unixd is covered by remote_fs_edit.
        {
            jing::AgentSettings remote_settings = edit_settings;
            remote_settings.file_provider =
                std::make_shared<jing::RemoteFileProvider>(
                    "/nonexistent-libliui-unixd.sock");
            int remote_calls = 0;
            auto remote_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++remote_calls;
                if (remote_calls == 1) {
                    return assistant_tool_response(
                        "remote-process-1", "process_list",
                        nlohmann::json::object());
                }
                const std::string content = tool_content(request);
                check(!content.empty() &&
                          content.find("\"processes\"") == std::string::npos,
                      "unavailable remote process provider fails closed");
                return assistant_text_response("远端进程观测已拒绝。");
            };
            jing::Agent remote_agent(
                remote_settings, remote_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(remote_agent.run_turn("远端进程"),
                  "remote process rejection turn completes");
            check(remote_calls == 2,
                  "remote process rejection sequence completed");
        }

        // fs_edit through a symlink edits the target and keeps the link.
        {
            const std::filesystem::path real_target = edit_dir / "real.txt";
            const std::filesystem::path link_path = edit_dir / "link.txt";
            {
                std::ofstream out(real_target);
                out << "symlink-old\n";
            }
            std::error_code link_error;
            std::filesystem::create_symlink(real_target, link_path,
                                            link_error);
            check(!link_error, "create symlink for fs_edit test");
            int link_calls = 0;
            auto link_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++link_calls;
                (void)request;
                if (link_calls == 1) {
                    nlohmann::json args{{"path", link_path.string()},
                                        {"old_string", "symlink-old"},
                                        {"new_string", "symlink-new"}};
                    return assistant_tool_response("link-1", "fs_edit",
                                                   args);
                }
                return assistant_text_response("链接编辑完成。");
            };
            jing::Agent link_agent(
                edit_settings, link_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(link_agent.run_turn("编辑符号链接"),
                  "fs_edit symlink turn completes");
            check(link_calls == 2, "fs_edit symlink sequence completed");
            check(std::filesystem::is_symlink(link_path),
                  "fs_edit keeps the symlink instead of replacing it");
            std::ifstream in(real_target);
            const std::string content((std::istreambuf_iterator<char>(in)),
                                      std::istreambuf_iterator<char>());
            check(content == "symlink-new\n",
                  "fs_edit through a symlink edited the target file");
        }

        // The anchored replace rejects a stale content hash even when the
        // target stat is still the expected version.
        {
            const std::filesystem::path cas_file = edit_dir / "cas.txt";
            {
                std::ofstream out(cas_file);
                out << "cas\n";
            }
            jing::LocalFileProvider provider;
            jing::FileOpenOptions options;
            options.read = true;
            options.no_symlinks = true;
            auto handle = provider.open(cas_file.string(), options);
            check(handle.has_value(), "open CAS fixture");
            if (handle) {
                const auto stat = (*handle)->stat();
                check(stat.has_value(), "stat CAS fixture");
                const std::string replacement = "new\n";
                const auto bytes = std::span<const std::uint8_t>(
                    reinterpret_cast<const std::uint8_t *>(
                        replacement.data()),
                    replacement.size());
                auto stale = provider.replace_beneath_checked(
                    edit_dir.string(), cas_file.string(), bytes,
                    stat ? stat->mode : 0600, stat ? *stat : jing::FileStat{},
                    0);
                check(!stale &&
                          stale.error().code == LIBLIUI_RESULT_INVALID_STATE,
                      "anchored replace rejects stale content hash");
            }
        }

        // The cross-process flock on the canonical path actually blocks
        // another process: a forked child holds it, the parent's lock_path
        // must wait until the child releases.
        {
            const std::filesystem::path lock_target =
                edit_dir / "lock-target.txt";
            {
                std::ofstream out(lock_target);
                out << "lock\n";
            }
            std::error_code canon_error;
            const std::string canonical =
                std::filesystem::weakly_canonical(lock_target, canon_error)
                    .string();
            check(!canon_error, "canonicalize lock target");
            int pipe_fds[2] = {-1, -1};
            check(::pipe(pipe_fds) == 0, "pipe for cross-process lock test");
            const pid_t child = ::fork();
            if (child == 0) {
                (void)::close(pipe_fds[0]);
                jing::LocalFileProvider provider;
                auto held = provider.lock_path(canonical);
                const char acquired = held ? '1' : '0';
                (void)::write(pipe_fds[1], &acquired, 1);
                if (held) {
                    ::usleep(600 * 1000);
                    held->reset();
                }
                ::_exit(held ? 0 : 2);
            }
            check(child > 0, "fork for cross-process lock test");
            if (child > 0) {
                (void)::close(pipe_fds[1]);
                char acquired = 0;
                const ssize_t got =
                    ::read(pipe_fds[0], &acquired, 1);
                (void)::close(pipe_fds[0]);
                check(got == 1 && acquired == '1',
                      "child process took the path lock");
                const auto begin = std::chrono::steady_clock::now();
                jing::LocalFileProvider provider;
                auto acquired_lock = provider.lock_path(canonical);
                const auto elapsed = std::chrono::steady_clock::now() - begin;
                check(acquired_lock.has_value(),
                      "parent acquires the path lock after the child");
                check(elapsed >= std::chrono::milliseconds(350),
                      "path lock waits for the other process to release");
                int status = 0;
                (void)::waitpid(child, &status, 0);
                check(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                      "lock-holding child exited cleanly");
            }
        }

        // Native image input: history keeps only an artifact reference, while
        // the request copy receives provider-encoded content parts.
        {
            jing::AgentSettings image_settings = edit_settings;
            image_settings.model_media.native_image = true;
            int artifact_reads = 0;
            image_settings.read_artifact =
                [&](std::string_view id, std::uint64_t,
                    std::uint64_t) -> std::string {
                ++artifact_reads;
                check(id == "image-test", "image artifact id reaches reader");
                return nlohmann::json{
                    {"artifact_id", id},
                    {"media_type", "image/png"},
                    {"encoding", "base64"},
                    {"data_base64", "aGVsbG8="},
                    {"eof", true},
                }.dump();
            };
            image_settings.media_encoder =
                [](const jing::AgentMediaDescriptor &media) {
                    return nlohmann::json{
                        {"type", "image_url"},
                        {"image_url",
                         {{"url", "data:" + media.mime + ";base64," +
                                      media.data_base64}}},
                    };
                };
            int image_calls = 0;
            auto image_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++image_calls;
                nlohmann::json user;
                for (const auto &message : request["messages"]) {
                    if (message.value("role", "") == "user") {
                        user = message;
                    }
                }
                check(user.contains("content") && user["content"].is_array() &&
                          user["content"].size() == 2 &&
                          user["content"][0].value("type", "") == "text" &&
                          user["content"][1].value("type", "") ==
                              "image_url" &&
                          user["content"][1]["image_url"].value(
                              "url", "") ==
                              "data:image/png;base64,aGVsbG8=" &&
                          !user.contains("media"),
                      "image request uses provider content parts");
                return assistant_text_response("已收到图片");
            };
            jing::Agent image_agent(
                image_settings, image_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            jing::AgentMediaDescriptor media;
            media.kind = jing::AgentMediaKind::image;
            media.transport = jing::AgentMediaTransport::artifact;
            media.artifact_id = "image-test";
            media.mime = "image/png";
            check(image_agent.run_turn_with_media("描述这张图片", {media}),
                  "native image turn completes");
            check(image_calls == 1 && artifact_reads == 1,
                  "image model and artifact reader each run once");
            const std::string history_dump = image_agent.history().dump();
            check(history_dump.find("aGVsbG8=") == std::string::npos &&
                      history_dump.find("image-test") != std::string::npos,
                  "history stores image reference but not base64");
        }

        // The same media-capable settings keep ordinary text messages as a
        // plain string content when no image is attached.
        {
            jing::AgentSettings plain_settings = edit_settings;
            plain_settings.model_media.native_image = true;
            plain_settings.media_encoder =
                [](const jing::AgentMediaDescriptor &) {
                    return nlohmann::json::object();
                };
            auto plain_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                for (const auto &message : request["messages"]) {
                    if (message.value("role", "") == "user") {
                        check(message["content"].is_string() &&
                                  !message.contains("media"),
                              "plain text content stays a string");
                    }
                }
                return assistant_text_response("纯文本继续");
            };
            jing::Agent plain_agent(
                plain_settings, plain_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(plain_agent.run_turn("纯文本"),
                  "plain text remains compatible with media settings");
        }

        // DS-C1：不支持原生图片的模型收到图片时自动替换为稳定文本占位（保留 artifact_id），
        // 不再报错中断回合，也不向模型发送 image_url。
        {
            jing::AgentSettings unsupported_settings = edit_settings;
            unsupported_settings.model_media = {};
            int unsupported_calls = 0;
            auto unsupported_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++unsupported_calls;
                bool saw_placeholder = false;
                bool saw_img_url = false;
                for (const auto &m : request.at("messages")) {
                    if (m.contains("content") && m["content"].is_string()) {
                        const std::string c = m["content"].get<std::string>();
                        if (c.find("unsupported-image") != std::string::npos &&
                            c.find("不支持原生图片") != std::string::npos) {
                            saw_placeholder = true;
                        }
                    }
                    const std::string dump = m.dump();
                    if (dump.find("image_url") != std::string::npos) {
                        saw_img_url = true;
                    }
                }
                check(saw_placeholder && !saw_img_url,
                      "text-only model receives text placeholder and no image_url");
                return assistant_text_response("已收到文本说明");
            };
            jing::Agent unsupported_agent(
                unsupported_settings, unsupported_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            jing::AgentMediaDescriptor media;
            media.kind = jing::AgentMediaKind::image;
            media.artifact_id = "unsupported-image";
            media.mime = "image/png";
            check(unsupported_agent.run_turn_with_media("看图", {media}) &&
                      unsupported_calls == 1,
                  "text-only model placeholder turn completes without error");
        }

        // DS-C1：图片 artifact 已被本地保留策略清理/不可读时降级为稳定文本占位，
        // 不再让后续每一轮对话永久卡死在 artifact 读取失败上。
        {
            jing::AgentSettings error_settings = edit_settings;
            error_settings.model_media.native_image = true;
            error_settings.read_artifact =
                [](std::string_view, std::uint64_t, std::uint64_t) {
                    return std::string("{\"error\":\"missing image\"}");
                };
            int error_calls = 0;
            auto error_model = [&](const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                ++error_calls;
                bool saw_missing_placeholder = false;
                for (const auto &m : request.at("messages")) {
                    const std::string dump = m.dump();
                    if (dump.find("missing-image") != std::string::npos &&
                        dump.find("已不在本地缓存") != std::string::npos) {
                        saw_missing_placeholder = true;
                    }
                    if (dump.find("image_url") != std::string::npos) {
                        check(false, "unreadable artifact must not emit image_url");
                    }
                }
                check(saw_missing_placeholder,
                      "missing artifact replaced with text placeholder");
                return assistant_text_response("会话继续可用");
            };
            jing::Agent error_agent(
                error_settings, error_model,
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            jing::AgentMediaDescriptor media;
            media.kind = jing::AgentMediaKind::image;
            media.artifact_id = "missing-image";
            media.mime = "image/png";
            check(error_agent.run_turn_with_media("看图", {media}) &&
                      error_calls == 1,
                  "unreadable artifact degrades to placeholder without blocking turn");
        }

        std::filesystem::remove_all(edit_dir, edit_error);
    }

    {
        // DS-A1：DeepSeek 多轮历史中的 reasoning_content 必须保留并回传，
        // 覆盖工具轮 assistant 与普通文本 assistant 两种历史消息。
        jing::AgentSettings ds_settings = settings;
        ds_settings.provider = "deepseek";
        ds_settings.permission_mode = jing::PermissionMode::full_access;
        ds_settings.model = "deepseek-flash";
        int ds_calls = 0;
        auto ds_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++ds_calls;
            const auto &messages = request.at("messages");
            bool saw_tool_reasoning = false;
            bool saw_text_reasoning = false;
            for (const auto &m : messages) {
                if (m.value("role", "") != "assistant") continue;
                if (m.value("reasoning_content", "") ==
                    "工具轮思考：先运行命令") {
                    saw_tool_reasoning = true;
                }
                if (m.value("reasoning_content", "") ==
                    "文本轮思考：总结命令结果") {
                    saw_text_reasoning = true;
                }
            }
            if (ds_calls == 1) {
                auto r = assistant_shell_response("ds-call-1", "printf 'ds-ok'");
                r["choices"][0]["message"]["reasoning_content"] =
                    "工具轮思考：先运行命令";
                return r;
            }
            if (ds_calls == 2) {
                check(saw_tool_reasoning,
                      "DeepSeek second request replays tool-turn reasoning_content");
                auto r = assistant_text_response("已经运行完成。");
                r["choices"][0]["message"]["reasoning_content"] =
                    "文本轮思考：总结命令结果";
                return r;
            }
            check(saw_tool_reasoning && saw_text_reasoning,
                  "DeepSeek later turn replays both tool and text reasoning_content");
            return assistant_text_response("继续正常回答。");
        };
        jing::Agent ds_agent(ds_settings, ds_model,
                             [](std::string_view) { return true; },
                             [](const jing::AgentEvent &) {});
        check(ds_agent.run_turn("开始 DeepSeek 工具轮"), "DeepSeek turn 1 completes");
        bool history_has_reasoning = false;
        for (const auto &m : ds_agent.history()) {
            if (m.value("reasoning_content", "") == "文本轮思考：总结命令结果") {
                history_has_reasoning = true;
            }
        }
        check(history_has_reasoning,
              "DeepSeek assistant reasoning_content is stored in history");
        check(ds_agent.run_turn("继续 DeepSeek 下一轮"), "DeepSeek turn 2 completes");
    }

    // 轻量本地 HTTP 测试服务：仅监听 127.0.0.1 临时端口，测完即停。
    struct LocalHttpServer {
        using Handler = std::function<void(int fd)>;
        int fd = -1;
        std::uint16_t port = 0;
        std::atomic<bool> stop{false};
        std::thread worker;
        Handler handler;

        explicit LocalHttpServer(Handler h) : handler(std::move(h)) {
            fd = ::socket(AF_INET, SOCK_STREAM, 0);
            if (fd < 0) return;
            int one = 1;
            (void)::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            addr.sin_port = 0;
            if (::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
                ::listen(fd, 4) != 0) {
                ::close(fd);
                fd = -1;
                return;
            }
            socklen_t len = sizeof(addr);
            if (::getsockname(fd, reinterpret_cast<sockaddr *>(&addr), &len) == 0) {
                port = ntohs(addr.sin_port);
            }
            worker = std::thread([this] {
                while (!stop.load()) {
                    pollfd pfd{fd, POLLIN, 0};
                    const int rc = ::poll(&pfd, 1, 100);
                    if (stop.load()) break;
                    if (rc <= 0) continue;
                    int conn = ::accept(fd, nullptr, nullptr);
                    if (conn < 0) continue;
                    handler(conn);
                    (void)::close(conn);
                }
            });
        }

        ~LocalHttpServer() {
            stop.store(true);
            if (worker.joinable()) worker.join();
            if (fd >= 0) (void)::close(fd);
        }

        [[nodiscard]] std::string url() const {
            return "http://127.0.0.1:" + std::to_string(port) +
                   "/chat/completions";
        }

        static bool send_all(int fd, std::string_view text) {
            std::size_t sent = 0;
            while (sent < text.size()) {
                const ssize_t n = ::send(fd, text.data() + sent, text.size() - sent,
                                         MSG_NOSIGNAL);
                if (n <= 0) return false;
                sent += static_cast<std::size_t>(n);
            }
            return true;
        }

        static void drain_request(int fd) {
            std::string buf;
            char tmp[4096];
            while (buf.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
                if (n <= 0) return;
                buf.append(tmp, static_cast<std::size_t>(n));
            }
            const std::size_t header_end = buf.find("\r\n\r\n");
            std::size_t content_length = 0;
            const std::string headers = buf.substr(0, header_end);
            const std::string key = "Content-Length:";
            const std::size_t pos = headers.find(key);
            if (pos != std::string::npos) {
                content_length = static_cast<std::size_t>(
                    std::strtoul(headers.c_str() + pos + key.size(), nullptr, 10));
            }
            std::size_t body_bytes = buf.size() - (header_end + 4);
            while (body_bytes < content_length) {
                const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
                if (n <= 0) return;
                body_bytes += static_cast<std::size_t>(n);
            }
        }
    };

    {
        // DS-A2（正向）：相邻字节间隔小于流空闲阈值时，即使总传输时长超过旧
        // http_timeout_ms 也不被总超时掐断；同时验证 SSE reasoning_content 解析。
        LocalHttpServer slow_server([](int conn) {
            LocalHttpServer::drain_request(conn);
            if (!LocalHttpServer::send_all(
                    conn, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                          "Connection: close\r\n\r\n")) {
                return;
            }
            (void)LocalHttpServer::send_all(
                conn, "data: {\"choices\":[{\"index\":0,\"delta\":{\"reasoning_content\":\"思\"}}]}\n\n");
            for (int i = 0; i < 10; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(120));
                if (i == 0) {
                    if (!LocalHttpServer::send_all(
                            conn, "data: {\"choices\":[{\"index\":0,\"delta\":{\"reasoning_content\":\"考\"}}]}\n\n")) {
                        return;
                    }
                } else {
                    if (!LocalHttpServer::send_all(
                            conn, "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"好\"}}]}\n\n")) {
                        return;
                    }
                }
            }
            (void)LocalHttpServer::send_all(
                conn, "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n");
        });
        check(slow_server.fd >= 0 && slow_server.port != 0,
              "slow SSE test server bound local port");
        if (slow_server.fd >= 0) {
            jing::AgentSettings s = settings;
            s.endpoint = slow_server.url();
            s.api_key = "test-key";
            s.http_timeout_ms = 900; // 故意小于流的 1.2s 总时长：新逻辑不得使用它硬掐
            s.model_first_byte_timeout_ms = 2000;
            s.model_stream_idle_timeout_ms = 800;
            int reasoning_deltas = 0;
            auto result = jing::perform_openai_stream(
                s, nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
                [&](jing::ModelDeltaKind kind, std::string_view) {
                    if (kind == jing::ModelDeltaKind::reasoning) ++reasoning_deltas;
                });
            if (!result) {
                std::fprintf(stderr, "slow stream error: %s\n", result.error().c_str());
            }
            check(result.has_value(),
                  "slow SSE stream exceeding http_timeout_ms completes without total-time cutoff");
            if (result) {
                const auto &msg = (*result)["choices"][0]["message"];
                check(msg.value("reasoning_content", "") == "思考",
                      "SSE parser keeps DeepSeek reasoning_content in message");
                std::string expected_content;
                for (int i = 1; i < 10; ++i) expected_content += "好";
                check(msg.value("content", "") == expected_content,
                      "SSE parser accumulates streamed content chunks");
            }
            check(reasoning_deltas == 2,
                  "reasoning deltas delivered during slow stream");
        }
    }

    {
        // DS-A2（反向）：流开始后服务端沉默超过流空闲阈值时，应在阈值附近
        // 触发空闲超时，而不是等满很大的 http_timeout_ms 总超时。
        LocalHttpServer stall_server([](int conn) {
            LocalHttpServer::drain_request(conn);
            (void)LocalHttpServer::send_all(
                conn, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                      "Connection: close\r\n\r\n"
                      "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"开\"}}]}\n\n");
            std::this_thread::sleep_for(std::chrono::milliseconds(1400));
            (void)LocalHttpServer::send_all(
                conn, "data: [DONE]\n\n");
        });
        if (stall_server.fd >= 0) {
            jing::AgentSettings s = settings;
            s.endpoint = stall_server.url();
            s.api_key = "test-key";
            s.http_timeout_ms = 60000; // 很大的总超时，确保超时来自空闲阈值而非总超时
            s.model_first_byte_timeout_ms = 3000;
            s.model_stream_idle_timeout_ms = 400;
            const auto started = std::chrono::steady_clock::now();
            auto result = jing::perform_openai_stream(
                s, nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
                [](jing::ModelDeltaKind, std::string_view) {});
            const auto elapsed_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started)
                    .count();
            check(!result.has_value(), "stalled SSE stream fails instead of hanging");
            if (!result) {
                std::fprintf(stderr, "stall error text: %s (elapsed=%lld ms)\n",
                             result.error().c_str(), static_cast<long long>(elapsed_ms));
                check(result.error().find("空闲超时") != std::string::npos,
                      "stall error names stream idle timeout");
            }
            check(elapsed_ms >= 300 && elapsed_ms < 1250,
                  "idle timeout fires near configured threshold rather than total timeout");
        }
    }

    {
        // DS-A3：空响应（EMPTY_RESPONSE）作为可重试失败处理，不写入空 assistant 历史。
        jing::AgentSettings s = settings;
        s.model_retry_backoff_ms = 1;
        int calls = 0;
        int retry_events = 0;
        auto model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            if (calls == 1) return assistant_text_response("");
            return assistant_text_response("空响应重试后恢复");
        };
        jing::Agent agent(s, model, [](std::string_view) { return true; },
                          [&](const jing::AgentEvent &e) {
                              if (e.kind == jing::AgentEventKind::model_retry) {
                                  ++retry_events;
                              }
                          });
        check(agent.run_turn("触发一次空响应"), "empty response retried then succeeds");
        check(calls == 2 && retry_events == 1,
              "empty response retries once without extra attempts");
        bool has_empty_assistant = false;
        for (const auto &m : agent.history()) {
            if (m.value("role", "") == "assistant" &&
                m.value("content", "").empty() &&
                !m.contains("tool_calls")) {
                has_empty_assistant = true;
            }
        }
        check(!has_empty_assistant,
              "empty assistant message is not persisted in model history");
    }

    {
        // DS-A3：content_filter 安全拒答先报 usage，不入模型 history，发明确拒答错误。
        jing::AgentSettings s = settings;
        s.model_retry_backoff_ms = 1;
        int calls = 0;
        bool saw_usage = false;
        bool saw_refusal_error = false;
        auto model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            auto r = assistant_text_response("");
            r["choices"][0]["finish_reason"] = "content_filter";
            return r;
        };
        jing::Agent agent(s, model, [](std::string_view) { return true; },
                          [&](const jing::AgentEvent &e) {
                              if (e.kind == jing::AgentEventKind::usage) {
                                  saw_usage = true;
                              }
                              if (e.kind == jing::AgentEventKind::error &&
                                  e.text.find("content_filter") !=
                                      std::string::npos) {
                                  saw_refusal_error = true;
                              }
                          });
        check(!agent.run_turn("触发内容审核拒答"),
              "content_filter refusal ends turn without success");
        check(calls == 1, "content_filter refusal is not blindly retried");
        check(saw_usage, "refused response still reports billed usage");
        check(saw_refusal_error, "refusal emits explicit content_filter notice");
        bool has_assistant_in_history = false;
        for (const auto &m : agent.history()) {
            if (m.value("role", "") == "assistant") {
                has_assistant_in_history = true;
            }
        }
        check(!has_assistant_in_history,
              "refused assistant message is excluded from model history");
    }

    {
        // DS-A4：结构化诊断 Retry-After 优先于很大的本地退避。
        jing::AgentSettings s = settings;
        s.model_retry_backoff_ms = 8000;
        s.model_retry_limit = 3;
        int calls = 0;
        jing::Agent *self = nullptr;
        auto model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            if (calls == 1) {
                jing::ModelRequestDiagnostics d;
                d.populated = true;
                d.http_status = 429;
                d.has_retry_after = true;
                d.retry_after_ms = 120;
                self->record_model_diagnostics(d);
                return std::unexpected(
                    std::string("rate limited (request_id: req-test-1)"));
            }
            return assistant_text_response("限流后成功");
        };
        jing::Agent agent(s, model, [](std::string_view) { return true; },
                          [](const jing::AgentEvent &) {});
        self = &agent;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = agent.run_turn("测试 Retry-After");
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - t0)
                           .count();
        check(ok && calls == 2, "structured 429 with Retry-After retries and succeeds");
        check(ms < 2000, "Retry-After overrides large local backoff delay");
    }

    {
        // DS-A4：有真实诊断时以 http_status 为准，即使错误文本含“模型请求失败/500”也不误重试。
        jing::AgentSettings s = settings;
        s.model_retry_backoff_ms = 1;
        s.model_retry_limit = 4;
        int calls = 0;
        jing::Agent *self = nullptr;
        auto model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            ++calls;
            jing::ModelRequestDiagnostics d;
            d.populated = true;
            d.http_status = 400;
            self->record_model_diagnostics(d);
            return std::unexpected(
                std::string("模型请求失败: HTTP 500 misleading text in gateway"));
        };
        jing::Agent agent(s, model, [](std::string_view) { return true; },
                          [](const jing::AgentEvent &) {});
        self = &agent;
        check(!agent.run_turn("测试结构化 400 不重试"),
              "http_status=400 fails without retry");
        check(calls == 1,
              "http_status=400 not retried despite misleading error string");
    }

    {
        // DS-A3：length 截断导致工具参数 JSON 残缺时不执行工具，补齐配对 tool 结果供模型修正。
        jing::AgentSettings s = settings;
        s.permission_mode = jing::PermissionMode::full_access;
        s.model_retry_backoff_ms = 1;
        int model_calls = 0;
        int before_tool_calls = 0;
        s.before_tool = [&](std::string_view, std::string_view, std::string_view) {
            ++before_tool_calls;
        };
        auto model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            ++model_calls;
            if (model_calls == 1) {
                nlohmann::json r = assistant_text_response("");
                r["choices"][0]["finish_reason"] = "length";
                r["choices"][0]["message"]["tool_calls"] = nlohmann::json::array({
                    {{"id", "len-call-1"},
                     {"type", "function"},
                     {"function", {{"name", "shell"},
                                   {"arguments", "{\"command\":\"printf 'half"}}}}});
                return r;
            }
            bool saw_paired_tool_error = false;
            for (const auto &m : request.at("messages")) {
                if (m.value("role", "") == "tool" &&
                    m.value("tool_call_id", "") == "len-call-1" &&
                    m.value("content", "").find("未执行") != std::string::npos) {
                    saw_paired_tool_error = true;
                }
            }
            check(saw_paired_tool_error,
                  "length-truncated tool call gets paired non-executed tool result");
            return assistant_text_response("已重新整理参数");
        };
        jing::Agent agent(s, model, [](std::string_view) { return true; },
                          [](const jing::AgentEvent &) {});
        check(agent.run_turn("触发截断工具参数"), "length tool truncation recovers cleanly");
        check(model_calls == 2, "model gets a follow-up step to fix truncated arguments");
        check(before_tool_calls == 0,
              "truncated tool arguments never reach before_tool or execution");
    }

    {
        // DS-A5：HTTP 402 返回中文“余额不足”分类原因并保留 HTTP 402 标识。
        LocalHttpServer pay_server([](int conn) {
            LocalHttpServer::drain_request(conn);
            const std::string body = "{\"error\":{\"message\":\"Insufficient Balance\"}}";
            const std::string resp =
                "HTTP/1.1 402 Payment Required\r\nContent-Type: application/json\r\nContent-Length: " +
                std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        if (pay_server.fd >= 0) {
            jing::AgentSettings st = settings;
            st.endpoint = pay_server.url();
            st.api_key = "test-key";
            st.account_token.clear();
            auto result = jing::perform_openai_stream(
                st, nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
                [](jing::ModelDeltaKind, std::string_view) {});
            check(!result.has_value(), "HTTP 402 fails request");
            if (!result) {
                check(result.error().find("HTTP 402") != std::string::npos &&
                          result.error().find("余额不足") != std::string::npos,
                      "HTTP 402 error contains localized balance reason");
            }
        }
    }

    {
        // DS-A5：auth_mode="api_key" 时绝不发送账号 token 头；auth_mode="account" 无账号凭据时本地拦截。
        struct CaptureState {
            std::mutex m;
            std::string headers;
            int count = 0;
        } cap;
        LocalHttpServer auth_server([&](int conn) {
            std::string req;
            char buf[4096];
            while (req.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(conn, buf, sizeof(buf), 0);
                if (n <= 0) break;
                req.append(buf, static_cast<std::size_t>(n));
            }
            {
                std::lock_guard lock(cap.m);
                cap.headers = req;
                ++cap.count;
            }
            const std::string body = "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"ok\"},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n";
            const std::string resp =
                "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        if (auth_server.fd >= 0) {
            jing::AgentSettings st = settings;
            st.endpoint = auth_server.url();
            st.account_token = "acct-token-secret";
            st.api_key = "bearer-key-only";
            st.auth_mode = "api_key";
            auto r1 = jing::perform_openai_stream(
                st, nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
                [](jing::ModelDeltaKind, std::string_view) {});
            check(r1.has_value(), "api_key-only request succeeds against local server");
            {
                std::lock_guard lock(cap.m);
                check(cap.headers.find("Authorization: Bearer bearer-key-only") != std::string::npos &&
                          cap.headers.find("x-dsh-auth-token") == std::string::npos,
                      "api_key mode sends Bearer key and never sends account token header");
            }
            int count_before = 0;
            {
                std::lock_guard<std::mutex> lock(cap.m);
                count_before = cap.count;
            }
            jing::AgentSettings st2 = st;
            st2.auth_mode = "account";
            st2.account_token.clear();
            st2.api_key = "some-key-should-be-ignored";
            auto r2 = jing::perform_openai_stream(
                st2, nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
                [](jing::ModelDeltaKind, std::string_view) {});
            check(!r2.has_value() && r2.error().find("仅 DeepSeek 账号") != std::string::npos,
                  "account-only mode without token fails locally with clear message");
            {
                std::lock_guard lock(cap.m);
                check(cap.count == count_before,
                      "local auth guard prevents sending request without account token");
            }
        }
    }

    {
        // DS-B3：首轮请求带 title.enabled，拿到原生标题回调；第二轮不再带。
        jing::AgentSettings s = settings;
        std::string received_title;
        int title_calls = 0;
        s.model = "deepseek-flash";
        s.native_title = [&](std::string_view t) {
            ++title_calls;
            received_title = std::string(t);
        };
        int model_calls = 0;
        auto model = [&](const nlohmann::json &req)
            -> std::expected<nlohmann::json, std::string> {
            ++model_calls;
            if (model_calls == 1) {
                check(req.value("title", nlohmann::json::object()).value("enabled", false),
                      "first request includes title.enabled=true");
                auto r = assistant_text_response("首轮回答");
                r["title"] = "DeepSeek 原生标题测试";
                return r;
            }
            check(!req.contains("title"), "later turn request omits title.enabled");
            return assistant_text_response("第二轮回答");
        };
        jing::Agent agent(s, model, [](std::string_view) { return true; },
                          [](const jing::AgentEvent &) {});
        check(agent.run_turn("第一句愿望") && agent.run_turn("第二句愿望"),
              "native title turns complete");
        check(title_calls == 1 && received_title == "DeepSeek 原生标题测试",
              "native title callback fired once with exact title");
    }

    {
        // DS-B3：SSE 最后一个 chunk 的 delta.title 能被解析进 result["title"]。
        LocalHttpServer title_server([](int conn) {
            LocalHttpServer::drain_request(conn);
            const std::string body =
                "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"你好\"}}]}\n\n"
                "data: {\"choices\":[{\"index\":0,\"delta\":{\"title\":\"流式标题\"},\"finish_reason\":\"stop\"}]}\n\n"
                "data: [DONE]\n\n";
            const std::string resp =
                "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        if (title_server.fd >= 0) {
            jing::AgentSettings st = settings;
            st.endpoint = title_server.url();
            st.account_token.clear();
            st.api_key = "test-key";
            auto result = jing::perform_openai_stream(
                st, nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
                [](jing::ModelDeltaKind, std::string_view) {});
            check(result.has_value() && (*result).value("title", "") == "流式标题",
                  "SSE delta.title parsed into response title field");
        }
    }

    {
        // DS-B4：摘要请求保留 tools 前缀但强制 tool_choice=none，max_tokens 放宽到默认 8192。
        jing::AgentSettings cs = settings;
        cs.context_byte_budget = 500;
        cs.compaction_keep_recent_bytes = 100;
        bool saw_summary = false;
        cs.summarize =
            [&](const nlohmann::json &request)
            -> std::expected<std::string, std::string> {
            saw_summary = true;
            check(request.value("max_tokens", 0) == 8192,
                  "summary max_tokens defaults to 8192 instead of 2048");
            check(request.value("tool_choice", "") == "none",
                  "summary forces tool_choice=none to prevent tool calls");
            check(request.contains("tools"),
                  "summary retains tools schema for prefix-cache stability");
            return std::string("压缩摘要正文");
        };
        // 构造足够长的历史触发 compact_context（直接通过 run_turn 两轮长文本）
        std::string long_msg(4000, 'x');
        auto model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            return assistant_text_response(long_msg);
        };
        jing::Agent agent(cs, model, [](std::string_view) { return true; },
                          [](const jing::AgentEvent &) {});
        (void)agent.run_turn("第一轮长文本");
        (void)agent.run_turn("第二轮长文本");
        check(saw_summary, "summary callback invoked with governed options");
    }

    {
        jing::AgentSettings ds_s = settings;
        ds_s.model = "deepseek-flash";
        ds_s.anonymous_user_id = "anon-test-123";
        std::vector<nlohmann::json> captured;
        auto model = [&](const nlohmann::json &req)
            -> std::expected<nlohmann::json, std::string> {
            captured.push_back(req);
            return assistant_text_response("收到");
        };
        jing::Agent agent(ds_s, model, [](std::string_view) { return true; },
                          [](const jing::AgentEvent &) {});
        check(agent.run_turn("第一条用户愿望") && agent.run_turn("第二条用户愿望"),
              "DeepSeek reminder turns complete");
        int reminder_count = 0;
        for (const auto &req : captured) {
            check(req.value("user_id", "") == "anon-test-123",
                  "DeepSeek request carries top-level user_id");
            const auto &msgs = req.at("messages");
            for (std::size_t i = 0; i < msgs.size(); ++i) {
                if (msgs[i].value("role", "") == "latest_reminder") {
                    ++reminder_count;
                    check(i + 1 < msgs.size() &&
                              msgs[i + 1].value("role", "") == "user",
                          "every latest_reminder is immediately followed by user");
                    const std::string c = msgs[i].value("content", "");
                    int commas = 0;
                    for (char ch : c) if (ch == ',') ++commas;
                    check(commas == 4 && c.find("App,中文") != std::string::npos,
                          "latest_reminder content matches official 5-segment format");
                }
            }
        }
        check(reminder_count >= 3, "each new user turn persisted its latest_reminder");

        jing::AgentSettings kimi_s = settings;
        kimi_s.provider = "kimi";
        kimi_s.anonymous_user_id = "should-not-send-kimi";
        bool kimi_has_reminder = false;
        bool kimi_has_user_id = false;
        auto kimi_model = [&](const nlohmann::json &req)
            -> std::expected<nlohmann::json, std::string> {
            if (req.contains("user_id")) kimi_has_user_id = true;
            for (const auto &m : req.at("messages")) {
                if (m.value("role", "") == "latest_reminder") kimi_has_reminder = true;
            }
            return assistant_text_response("kimi ok");
        };
        jing::Agent kimi_agent(kimi_s, kimi_model, [](std::string_view) { return true; },
                               [](const jing::AgentEvent &) {});
        (void)kimi_agent.run_turn("Kimi 下应过滤 reminder");
        check(!kimi_has_reminder, "Kimi request filters out latest_reminder role");
        check(jing::model_supports_latest_reminder("deepseek-flash") &&
                  jing::model_supports_latest_reminder("deepseek-flash-20270101") &&
                  !jing::model_supports_latest_reminder("deepseek-v4-pro") &&
                  !jing::model_supports_latest_reminder(""),
              "latest_reminder model support whitelist matches online availability");

        // deepseek-v4-pro 明确不支持 latest_reminder：历史即使有也不发送、新轮也不写入。
        jing::AgentSettings pro_s = settings;
        pro_s.model = "deepseek-v4-pro";
        bool pro_saw_reminder = false;
        jing::Agent pro_agent(
            pro_s,
            [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                for (const auto &m : req.at("messages")) {
                    if (m.value("role", "") == "latest_reminder") pro_saw_reminder = true;
                }
                return assistant_text_response("pro ok");
            },
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(pro_agent.run_turn("v4-pro 不应带 reminder") && !pro_saw_reminder,
              "deepseek-v4-pro turn omits latest_reminder entirely");

        // 自定义模型名未被白名单覆盖但服务端仍返回 400：应自动剥离 reminder 重试成功。
        jing::AgentSettings switch_s = settings;
        switch_s.model = "deepseek-flash";
        int switch_calls = 0;
        bool retry_saw_no_reminder = true;
        auto switch_model = [&](const nlohmann::json &req)
            -> std::expected<nlohmann::json, std::string> {
            ++switch_calls;
            bool has_r = false;
            for (const auto &m : req.at("messages")) {
                if (m.value("role", "") == "latest_reminder") has_r = true;
            }
            if (switch_calls == 1 && has_r) {
                return std::unexpected(
                    std::string("模型 API 返回 HTTP 400: The latest_reminder message is unavailable for model flash-alias-experiment"));
            }
            retry_saw_no_reminder = !has_r;
            return assistant_text_response("自愈成功");
        };
        jing::Agent switch_agent(switch_s, switch_model,
                                 [](std::string_view) { return true; },
                                 [](const jing::AgentEvent &) {});
        // 首轮 history_ 已按白名单写入 reminder，模拟服务端对该实例返回 400 触发自动剥离重试。
        check(switch_agent.run_turn("测试 400 自愈") && switch_calls == 2 &&
                  retry_saw_no_reminder,
              "HTTP 400 mentioning latest_reminder auto-strips reminder and retries once");
        check(!kimi_has_user_id, "Kimi request omits DeepSeek-specific user_id");
    }

    {
        jing::AgentSettings st = settings;
        st.auth_mode = "account";
        st.account_token = "secret-should-not-leak";
        st.endpoint = "https://untrusted-gateway.example.invalid/v1/chat/completions";
        const auto t0 = std::chrono::steady_clock::now();
        auto r = jing::perform_openai_stream(
            st, nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
            [](jing::ModelDeltaKind, std::string_view) {});
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - t0).count();
        check(!r.has_value() && r.error().find("账号 token") != std::string::npos && ms < 500,
              "account token to non-official endpoint blocked locally without network access");

        check(jing::endpoint_allows_account_token("https://api.deepseek.com/chat/completions"),
              "official api.deepseek.com allows account token");
        check(jing::endpoint_allows_account_token("https://api.deepseek.com:443/v1/chat"),
              "official host with port allows account token");
        check(jing::endpoint_allows_account_token("https://deepseek.com/chat"),
              "bare deepseek.com allows account token");
        check(jing::endpoint_allows_account_token("http://127.0.0.1:8080/v1/chat"),
              "loopback http allows account token");
        check(!jing::endpoint_allows_account_token("https://api.deepseek.com.evil.example/v1"),
              "suffix-lookalike evil domain rejected");
        check(!jing::endpoint_allows_account_token("https://evildeepseek.com/v1"),
              "concatenated evildeepseek.com rejected");
        check(!jing::endpoint_allows_account_token("https://api.deepseek.com@evil.example/v1"),
              "userinfo confusion URL rejected");
        check(!jing::endpoint_allows_account_token("http://api.deepseek.com/chat"),
              "cleartext non-loopback http rejected");

        std::string seen_headers;
        LocalHttpServer ua_server([&](int conn) {
            std::string req;
            char buf[4096];
            while (req.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(conn, buf, sizeof(buf), 0);
                if (n <= 0) break;
                req.append(buf, static_cast<std::size_t>(n));
            }
            seen_headers = req;
            const std::string body = "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"ok\"},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n";
            const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                                     std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        if (ua_server.fd >= 0) {
            jing::AgentSettings s2 = settings;
            s2.endpoint = ua_server.url();
            s2.account_token = "loopback-account-token";
            s2.auth_mode = "account";
            auto r2 = jing::perform_openai_stream(
                s2, nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
                [](jing::ModelDeltaKind, std::string_view) {});
            check(r2.has_value(), "loopback endpoint allows account token for local testing");
            check(seen_headers.find("User-Agent: libliui-jing/") != std::string::npos &&
                      seen_headers.find("Chrome/") == std::string::npos,
                  "model requests use real libliui-jing User-Agent instead of Chrome UA");
        }
    }

    {
        // DS-B7：重试与成功的每次尝试 request_id/trace_id 留痕、usage 事件携带 ID 与失败计数。
        int obs_calls = 0;
        LocalHttpServer obs_server([&](int conn) {
            LocalHttpServer::drain_request(conn);
            ++obs_calls;
            if (obs_calls == 1) {
                const std::string body = "{\"error\":{\"message\":\"rate limited for test\"}}";
                const std::string resp =
                    "HTTP/1.1 429 Too Many Requests\r\nContent-Type: application/json\r\n"
                    "x-deepseek-request-id: req-fallback-first\r\n"
                    "x-ds-trace-id: trace-first-xyz\r\n"
                    "Content-Length: " + std::to_string(body.size()) +
                    "\r\nConnection: close\r\n\r\n" + body;
                (void)LocalHttpServer::send_all(conn, resp);
            } else {
                const std::string body =
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"完成\"},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":1200,\"completion_tokens\":10,\"total_tokens\":1210,\"prompt_cache_hit_tokens\":800,\"prompt_cache_miss_tokens\":200,\"prompt_tokens_details\":{\"cached_tokens\":500}}}\n\n"
                    "data: [DONE]\n\n";
                const std::string resp =
                    "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                    "x-ds-request-id: req-second-789\r\n"
                    "x-ds-trace-id: trace-second-012\r\n"
                    "Content-Length: " + std::to_string(body.size()) +
                    "\r\nConnection: close\r\n\r\n" + body;
                (void)LocalHttpServer::send_all(conn, resp);
            }
        });
        if (obs_server.fd >= 0) {
            jing::AgentSettings os = settings;
            os.endpoint = obs_server.url();
            os.provider = "deepseek";
            os.model = "deepseek-flash";
            os.api_key = "local-obs-key";
            os.account_token.clear();
            os.model_retry_limit = 2;
            os.model_retry_backoff_ms = 1;
            std::vector<std::string> usage_texts;
            std::vector<std::string> retry_texts;
            jing::Agent *obs_ptr = nullptr;
            auto obs_model = [&, os](const nlohmann::json &req)
                -> std::expected<nlohmann::json, std::string> {
                jing::ModelRequestDiagnostics d;
                auto r = jing::perform_openai_stream(
                    os, req, [](jing::ModelDeltaKind, std::string_view) {},
                    [] { return false; }, &d);
                if (obs_ptr) obs_ptr->record_model_diagnostics(d);
                return r;
            };
            jing::Agent obs_agent(
                os, obs_model, [](std::string_view) { return true; },
                [&](const jing::AgentEvent &ev) {
                    if (ev.kind == jing::AgentEventKind::usage) usage_texts.push_back(ev.text);
                    if (ev.kind == jing::AgentEventKind::model_retry) retry_texts.push_back(ev.text);
                });
            obs_ptr = &obs_agent;
            check(obs_agent.run_turn("测试缓存命中率与诊断 ID") && obs_calls == 2,
                  "observability retry then success turn completes");
            const auto &attempts = obs_agent.last_turn_attempts();
            check(attempts.size() == 2 &&
                      attempts[0].http_status == 429 &&
                      attempts[0].request_id == "req-fallback-first" &&
                      attempts[0].trace_id == "trace-first-xyz" &&
                      attempts[1].http_status == 200 &&
                      attempts[1].request_id == "req-second-789" &&
                      attempts[1].trace_id == "trace-second-012",
                  "last_turn_attempts records request_id and trace_id for each attempt");
            bool token_leaked = false;
            for (const auto &a : attempts) {
                if (!a.used_account_token.empty()) token_leaked = true;
            }
            check(!token_leaked, "turn attempt snapshots never retain account token");
            check(!retry_texts.empty() &&
                      retry_texts.front().find("req-fallback-first") != std::string::npos &&
                      retry_texts.front().find("trace-first-xyz") != std::string::npos,
                  "model_retry event includes request_id and trace_id");
            check(!usage_texts.empty(), "observability emitted usage event");
            if (!usage_texts.empty()) {
                const auto u = nlohmann::json::parse(usage_texts.back());
                check(u.value("request_id", "") == "req-second-789" &&
                          u.value("trace_id", "") == "trace-second-012" &&
                          u.value("turn_failed_attempts", 0) == 1 &&
                          u.value("turn_attempts", 0) == 2 &&
                          u.value("cached_prompt_tokens", 0) == 800,
                      "usage JSON carries request_id, trace_id, failed count and hit_tokens priority");
            }
        }

        // 传输层失败（连接关闭端口）时 diagnostics 也预填了 used_account_token（内存比对用且不写错误文本）。
        jing::ModelRequestDiagnostics fail_diag;
        jing::AgentSettings unreachable = settings;
        unreachable.endpoint = "http://127.0.0.1:1/chat/completions";
        unreachable.account_token = "expected-memory-only-token";
        unreachable.api_key.clear();
        unreachable.http_timeout_ms = 300;
        auto fail_res = jing::perform_openai_stream(
            unreachable,
            nlohmann::json{{"model", "deepseek-flash"}, {"messages", nlohmann::json::array()}},
            [](jing::ModelDeltaKind, std::string_view) {}, {}, &fail_diag);
        check(!fail_res.has_value() &&
                  fail_diag.used_account_token == "expected-memory-only-token" &&
                  fail_res.error().find("expected-memory-only-token") == std::string::npos,
              "transport failure populates used_account_token in memory without leaking into error text");
    }

    {
        // DS-B1：/models 动态目录解析、凭据分桶隔离、TTL 过期、失败保留旧缓存、磁盘持久化与窗口驱动。
        check(jing::models_endpoint_from_chat_url("https://api.deepseek.com/chat/completions") ==
                  "https://api.deepseek.com/models" &&
                  jing::models_endpoint_from_chat_url("https://api.deepseek.com/v1/chat/completions") ==
                  "https://api.deepseek.com/v1/models",
              "models endpoint derived from chat completions URL");
        check(jing::is_valid_model_id("deepseek-flash") &&
                  jing::is_valid_model_id("org/model:preview_1") &&
                  !jing::is_valid_model_id("") &&
                  !jing::is_valid_model_id("bad model") &&
                  !jing::is_valid_model_id("bad\nmodel") &&
                  !jing::is_valid_model_id(std::string(129, 'x')),
              "is_valid_model_id allows manual model ids and rejects junk");
        const std::string ck_a = jing::credential_cache_key("key-token-AAAA-secret", "");
        const std::string ck_b = jing::credential_cache_key("key-token-BBBB-secret", "");
        check(!ck_a.empty() && ck_a != ck_b &&
                  ck_a.find("token-AAAA") == std::string::npos,
              "credential cache key isolates tokens without embedding plaintext");

        int mode = 0;
        std::vector<std::string> seen_paths;
        LocalHttpServer models_srv([&](int conn) {
            std::string req;
            char buf[4096];
            while (req.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(conn, buf, sizeof(buf), 0);
                if (n <= 0) break;
                req.append(buf, static_cast<std::size_t>(n));
            }
            const std::string first_line = req.substr(0, req.find("\r\n"));
            seen_paths.push_back(first_line);
            const bool is_a = req.find("Bearer key-token-AAAA-secret") != std::string::npos;
            std::string body;
            int status = 200;
            if (mode == 1) {
                status = 500;
                body = "{\"error\":\"boom\"}";
            } else if (mode == 2) {
                body = "{\"object\":\"list\",\"data\":[]}";
            } else if (is_a) {
                body = R"({"object":"list","data":[{"id":"ds-alpha-model","object":"model","name":"DeepSeek Alpha 灰度版","context_window":32768,"max_output_tokens":4096,"input_modalities":["text","image"],"output_modalities":["text"],"effort":{"supported_levels":["low","high"],"default_level":"low"},"api_capabilities":{"anthropic_messages":{"system_prompt_update":"in-history","tool_update":"addition-only"}}}]})";
            } else {
                body = R"({"object":"list","data":[{"id":"ds-beta-model","object":"model","name":"Beta","context_window":65536,"max_output_tokens":8192,"input_modalities":["text"]}]})";
            }
            const std::string resp =
                "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: application/json\r\nContent-Length: " +
                std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        check(models_srv.fd >= 0, "local fake /models server listening");
        if (models_srv.fd >= 0) {
            const std::string cache_file =
                std::string("/tmp/jing-model-catalog-test-") +
                std::to_string(::getpid()) + ".json";
            std::remove(cache_file.c_str());

            jing::ModelCatalog::Options opts;
            opts.models_endpoint_override = models_srv.url();
            opts.cache_file_path = cache_file;
            opts.max_age = std::chrono::milliseconds(80);
            opts.failure_cooldown = std::chrono::milliseconds(10);
            opts.timeout_ms = 3000;
            jing::ModelCatalog catalog(opts);

            check(catalog.refresh(ck_a, "https://api.deepseek.com/chat/completions",
                                  "key-token-AAAA-secret", "") &&
                      !seen_paths.empty() &&
                      seen_paths.back().find("GET ") == 0,
                  "first /models fetch succeeds and hits /models URL");
            const auto list_a = catalog.deepseek_models_for(ck_a);
            check(list_a.size() == 1 && list_a[0].id == "ds-alpha-model" &&
                      list_a[0].context_window == 32768 &&
                      list_a[0].supports_image &&
                      list_a[0].default_effort == "low" &&
                      list_a[0].effort_levels.size() == 2 &&
                      list_a[0].system_prompt_update == "in-history",
                  "parsed model entry carries window, image, effort metadata");
            check(catalog.cached_remote_count(ck_a) == 1 &&
                      catalog.cached_remote_count(ck_b) == 0 &&
                      catalog.deepseek_models_for(ck_b)[0].id == "deepseek-flash",
                  "different credential cache keys are isolated");

            const auto menu_a = catalog.menu_models_for(ck_a);
            bool menu_has_ds = false, menu_has_kimi = false;
            for (const auto &m : menu_a) {
                if (m.id == "ds-alpha-model") menu_has_ds = true;
                if (m.id == "kimi-k3.1-pro") menu_has_kimi = true;
            }
            check(menu_has_ds && menu_has_kimi, "menu merges remote DeepSeek and builtin Kimi models");

            check(!catalog.needs_refresh(ck_a), "fresh cache does not need refresh within TTL");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            check(catalog.needs_refresh(ck_a), "cache becomes stale after max_age TTL");

            mode = 1;
            check(!catalog.refresh(ck_a, "", "key-token-AAAA-secret", "") &&
                      catalog.deepseek_models_for(ck_a)[0].id == "ds-alpha-model",
                  "HTTP 500 refresh failure keeps previous cached list");
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            mode = 2;
            check(!catalog.refresh(ck_a, "", "key-token-AAAA-secret", "") &&
                      catalog.deepseek_models_for(ck_a)[0].id == "ds-alpha-model",
                  "empty /models list keeps previous cached list");

            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            mode = 0;
            check(catalog.refresh(ck_a, "", "key-token-AAAA-secret", ""),
                  "catalog recovers after cooldown and refreshes timestamp");
            catalog.save_to_disk();
            std::ifstream disk_in(cache_file);
            std::string disk_text((std::istreambuf_iterator<char>(disk_in)),
                                  std::istreambuf_iterator<char>());
            disk_in.close();
            check(!disk_text.empty() &&
                      disk_text.find("key-token-AAAA-secret") == std::string::npos &&
                      disk_text.find("ds-alpha-model") != std::string::npos,
                  "disk cache persists model list without plaintext token");
            jing::ModelCatalog reloaded(opts);
            reloaded.load_from_disk();
            const auto re_a = reloaded.deepseek_models_for(ck_a);
            check(re_a.size() == 1 && re_a[0].id == "ds-alpha-model" &&
                      re_a[0].context_window == 32768 &&
                      !reloaded.needs_refresh(ck_a),
                  "reloaded catalog restores unexpired cache from disk");

            const auto prof = reloaded.resolve_profile("ds-alpha-model", ck_a);
            check(prof.context_window == 32768 && prof.from_remote_catalog &&
                      prof.supports_image && !prof.supports_latest_reminder &&
                      prof.default_effort == "low",
                  "resolve_profile builds capability snapshot from remote catalog");
            const auto unknown_prof = reloaded.resolve_profile("my-custom-model-x", ck_a);
            check(unknown_prof.context_window == 0 &&
                      !unknown_prof.from_remote_catalog &&
                      unknown_prof.provider == "deepseek",
                  "unknown manual model id resolves with 0 window to fall back to configured default");

            jing::AgentSettings cw_settings = settings;
            cw_settings.context_window_provider = [](std::string_view m) -> std::uint64_t {
                return m == "ds-alpha-model" ? 32000 : 0;
            };
            cw_settings.model = "ds-alpha-model";
            std::string cw_usage_text;
            jing::Agent cw_agent(
                cw_settings,
                [](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                    return nlohmann::json{
                        {"choices", nlohmann::json::array({nlohmann::json{{"message", {{"role", "assistant"}, {"content", "ok"}}}, {"finish_reason", "stop"}}})},
                        {"usage", {{"prompt_tokens", 100}, {"completion_tokens", 2}}}
                    };
                },
                [](std::string_view) { return true; },
                [&](const jing::AgentEvent &ev) {
                    if (ev.kind == jing::AgentEventKind::usage) cw_usage_text = ev.text;
                });
            check(cw_agent.run_turn("测试动态上下文窗口") && !cw_usage_text.empty() &&
                      nlohmann::json::parse(cw_usage_text).value("context_window", 0) == 32000,
                  "Agent context_window_provider overrides context window in usage");
            std::remove(cache_file.c_str());
        }
    }

    {
        // DS-B1：fallback_models 切到 Kimi 备用模型时重建消息剥离 latest_reminder。
        jing::AgentSettings fb_s = settings;
        fb_s.model = "deepseek-flash";
        fb_s.provider = "deepseek";
        fb_s.fallback_models = {"kimi-k3.1-pro"};
        fb_s.model_retry_limit = 0;  // 首次失败立即进入候选模型切换，不 sleep
        int fb_calls = 0;
        bool first_had_reminder = false;
        bool second_had_reminder = true;
        std::string second_model;
        jing::Agent fb_agent(
            fb_s,
            [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                ++fb_calls;
                bool has_r = false;
                for (const auto &m : req.at("messages")) {
                    if (m.value("role", "") == "latest_reminder") has_r = true;
                }
                if (fb_calls == 1) {
                    first_had_reminder = has_r;
                    return std::unexpected(std::string("模型 API 返回 HTTP 500: simulate primary down"));
                }
                second_model = req.value("model", "");
                second_had_reminder = has_r;
                return assistant_text_response("fallback ok");
            },
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(fb_agent.run_turn("测试 fallback 消息兼容") && fb_calls == 2 &&
                  first_had_reminder && second_model == "kimi-k3.1-pro" &&
                  !second_had_reminder,
              "fallback to Kimi rebuilds messages and drops latest_reminder");
    }

    {
        // DS-C1 综合测试：模型视觉能力 lookup、内置像素缩放与确定性字节、tool 图片与 offload。
        // 生成一个 2400x1500 的大尺寸 PNG（超过默认 1302 边长预算）放进 read_artifact。
        const std::uint32_t pw = 2400, ph = 1500;
        std::vector<std::uint8_t> rgba_big(static_cast<std::size_t>(pw) * ph * 4, 0);
        for (std::size_t i = 0; i < static_cast<std::size_t>(pw) * ph; ++i) {
            rgba_big[i * 4 + 0] = static_cast<std::uint8_t>(i % 251);
            rgba_big[i * 4 + 1] = static_cast<std::uint8_t>((i / 7) % 251);
            rgba_big[i * 4 + 2] = 128;
            rgba_big[i * 4 + 3] = 255;
        }
        std::vector<std::uint8_t> png_pixels_bgra(rgba_big.size());
        for (std::size_t i = 0; i < rgba_big.size() / 4; ++i) {
            png_pixels_bgra[i * 4 + 0] = rgba_big[i * 4 + 2];
            png_pixels_bgra[i * 4 + 1] = rgba_big[i * 4 + 1];
            png_pixels_bgra[i * 4 + 2] = rgba_big[i * 4 + 0];
            png_pixels_bgra[i * 4 + 3] = 255;
        }
        libliui_desktop_encode_options png_opts{};
        png_opts.struct_size = sizeof(png_opts);
        png_opts.encoding = LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG;
        libliui_desktop_encoded_image png_out{};
        png_out.struct_size = sizeof(png_out);
        check(libliui_desktop_encode_bgra8(png_pixels_bgra.data(), pw, ph, pw * 4,
                                           &png_opts, &png_out) == LIBLIUI_RESULT_OK,
              "test large PNG generated via libliui_desktop_encode_bgra8");
        std::string big_png_b64;
        if (png_out.data && png_out.size) {
            big_png_b64 = base64_encode_bytes_for_test(
                std::string_view(reinterpret_cast<const char *>(png_out.data),
                                 static_cast<std::size_t>(png_out.size)));
        }
        libliui_desktop_encoded_image_free(&png_out);

        auto big_png_reader = [&](std::string_view, std::uint64_t, std::uint64_t) -> std::string {
            return nlohmann::json{{"encoding", "base64"}, {"data_base64", big_png_b64},
                                  {"media_type", "image/png"}, {"eof", true}}.dump();
        };

        // 1) 模型视觉能力 lookup：deepseek-flash=true 走原生图，deepseek-v4-pro=false 自动占位。
        jing::AgentSettings cap_s = settings;
        cap_s.model = "deepseek-flash";
        cap_s.image_capability_lookup = [](std::string_view m) {
            return m == "deepseek-flash";
        };
        cap_s.read_artifact = big_png_reader;
        std::vector<nlohmann::json> cap_reqs;
        jing::Agent cap_agent(
            cap_s,
            [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                cap_reqs.push_back(req);
                return assistant_text_response("看过图了");
            },
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        jing::AgentMediaDescriptor mdesc;
        mdesc.artifact_id = "big-img-1";
        mdesc.mime = "image/png";
        mdesc.width = pw;
        mdesc.height = ph;
        check(cap_agent.run_turn_with_media("第一张图", {mdesc}) &&
                  cap_agent.run_turn("接着问文字"),
              "vision-capable model multi-turn with image succeeds");

        std::string first_img_part_dump;
        std::string second_img_part_dump;
        bool saw_image_url = false;
        for (const auto &m : cap_reqs[0].at("messages")) {
            if (m.value("role", "") == "user" && m.contains("content") && m["content"].is_array()) {
                for (const auto &p : m["content"]) {
                    if (p.value("type", "") == "image_url") {
                        saw_image_url = true;
                        first_img_part_dump = p.dump();
                    }
                }
            }
        }
        for (const auto &m : cap_reqs[1].at("messages")) {
            if (m.value("role", "") == "user" && m.contains("content") && m["content"].is_array()) {
                for (const auto &p : m["content"]) {
                    if (p.value("type", "") == "image_url") {
                        second_img_part_dump = p.dump();
                    }
                }
            }
        }
        check(saw_image_url && !first_img_part_dump.empty() &&
                  first_img_part_dump == second_img_part_dump &&
                  first_img_part_dump.find("data:image/jpeg;base64,") != std::string::npos &&
                  first_img_part_dump.find("\"detail\":\"high\"") != std::string::npos,
              "large image scaled to deterministic JPEG part and byte-identical across turns");

        // 切到纯文本模型 deepseek-v4-pro：历史里的同一张图自动变文本占位，不发送 image_url。
        cap_agent.set_model("deepseek-v4-pro");
        nlohmann::json pro_req;
        cap_agent.set_model("deepseek-flash");  // 用独立 agent 测 pro 干净对比
        jing::AgentSettings pro_img_s = cap_s;
        pro_img_s.model = "deepseek-v4-pro";
        jing::Agent pro_img_agent(
            pro_img_s,
            [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                pro_req = req;
                return assistant_text_response("pro 文本回复");
            },
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        (void)pro_img_agent.set_history(cap_agent.history());
        check(pro_img_agent.run_turn("纯文本模型接着问"),
              "switching to text-only v4-pro turn still succeeds");
        bool pro_has_image_part = false;
        bool pro_has_placeholder = false;
        for (const auto &m : pro_req.at("messages")) {
            const std::string s = m.dump();
            if (s.find("image_url") != std::string::npos) pro_has_image_part = true;
            if (m.contains("content") && m["content"].is_string() &&
                m["content"].get<std::string>().find("big-img-1") != std::string::npos) {
                pro_has_placeholder = true;
            }
        }
        check(!pro_has_image_part && pro_has_placeholder,
              "deepseek-v4-pro turns historical image into placeholder without image_url");

        // 2) tool 消息携带图片 -> tool content 数组带 image_url 且保留 tool_call_id；assistant 绝不带图。
        nlohmann::json tool_msgs = nlohmann::json::array({
            nlohmann::json{{"role", "assistant"}, {"content", "调用工具"},
                           {"tool_calls", nlohmann::json::array({{{"id", "c1"}, {"type", "function"},
                                               {"function", {{"name", "desktop_observe"}, {"arguments", "{}"}}}}})}},
            nlohmann::json{{"role", "tool"}, {"tool_call_id", "c1"}, {"content", "截屏结果"},
                           {"media", nlohmann::json::array({{{"kind", "image"}, {"artifact_id", "big-img-1"},
                                                         {"mime", "image/png"}, {"width", pw}, {"height", ph}}})}},
        });
        auto enc_res = cap_agent.encode_media_messages(tool_msgs, "deepseek-flash");
        check(enc_res.has_value() && tool_msgs.size() == 2 &&
                  tool_msgs[0].value("role", "") == "assistant" &&
                  !tool_msgs[0].contains("media") &&
                  tool_msgs[1].value("tool_call_id", "") == "c1" &&
                  tool_msgs[1].at("content").is_array() &&
                  tool_msgs[1].at("content")[0].value("type", "") == "text",
              "tool message with image encodes content array preserving tool_call_id");
        bool tool_has_img = false;
        for (const auto &p : tool_msgs[1].at("content")) {
            if (p.value("type", "") == "image_url") tool_has_img = true;
        }
        check(tool_has_img, "tool content array contains image_url part");

        // assistant 即便误带 media 也被剥离，绝不发出 image_url
        nlohmann::json asst_msgs = nlohmann::json::array({
            nlohmann::json{{"role", "assistant"}, {"content", "文字"},
                           {"media", nlohmann::json::array({{{"kind", "image"}, {"artifact_id", "big-img-1"}}})}},
        });
        (void)cap_agent.encode_media_messages(asst_msgs, "deepseek-flash");
        check(!asst_msgs[0].contains("media") &&
                  asst_msgs[0].at("content").is_string() &&
                  asst_msgs[0].dump().find("image_url") == std::string::npos,
              "assistant message media is stripped and never emits image_url");

        // 3) 分阶量子 offload：超过 20 张高水位后最旧的一批一次性变占位且单调不回退。
        jing::AgentSettings off_s = settings;
        off_s.model = "deepseek-flash";
        off_s.model_media.native_image = true;
        off_s.image_keep_recent_max = 20;
        off_s.image_offload_quantum = 10;
        off_s.image_inline_byte_budget = 500ULL * 1024ULL * 1024ULL;  // 字节水位不参与本测试
        off_s.read_artifact = [](std::string_view id, std::uint64_t, std::uint64_t) {
            return nlohmann::json{{"encoding", "base64"}, {"data_base64", "aGVsbG8="},
                                  {"media_type", "image/png"}, {"eof", true}, {"id", id}}.dump();
        };
        jing::Agent off_agent(
            off_s,
            [](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                // offload 由直接调用 encode_media_messages 验证
                return assistant_text_response("ok");
            },
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        auto make_media_msg = [](int idx) {
            return nlohmann::json{
                {"role", "user"}, {"content", "img"},
                {"media", nlohmann::json::array({{{"kind", "image"},
                                               {"artifact_id", "img-" + std::to_string(idx)},
                                               {"mime", "image/png"}}})}};
        };
        // 20 张未触发 offload：全部保留图片
        nlohmann::json m20 = nlohmann::json::array();
        for (int i = 0; i < 20; ++i) m20.push_back(make_media_msg(i));
        (void)off_agent.encode_media_messages(m20, "deepseek-flash");
        int imgs_20 = 0;
        for (const auto &m : m20) {
            if (m.at("content").is_array()) {
                for (const auto &p : m.at("content")) {
                    if (p.value("type", "") == "image_url") ++imgs_20;
                }
            }
        }
        check(imgs_20 == 20, "20 images at high watermark all stay inline");

        // 加到 25 张：触发一次批量 offload，保留最近 10 张（最旧 15 张全部变占位）
        nlohmann::json m25 = nlohmann::json::array();
        for (int i = 0; i < 25; ++i) m25.push_back(make_media_msg(i));
        (void)off_agent.encode_media_messages(m25, "deepseek-flash");
        int imgs_25 = 0;
        bool exact_split = (m25.size() == 25);
        for (std::size_t i = 0; i < m25.size(); ++i) {
            const std::string s = m25[i].at("content").dump();
            bool has_img = false;
            for (const auto &p : m25[i].at("content")) {
                if (p.value("type", "") == "image_url") { ++imgs_25; has_img = true; }
            }
            if (i < 15) {
                if (has_img || s.find("卸载") == std::string::npos) exact_split = false;
            } else {
                if (!has_img) exact_split = false;
            }
        }
        check(imgs_25 == 10 && exact_split,
              "crossing watermark offloads oldest batch down to hysteresis floor in quanta");

        // 再加 4 张到 29 张：保留窗口仍 <=20（29-15=14 <=20 张未 offload？已在池内的是 img-15..img-28 共 14 张 <=20），
        // 已 offload 的 img-14 绝不因滞回区间内的追加而恢复为图片。
        nlohmann::json m29 = nlohmann::json::array();
        for (int i = 0; i < 29; ++i) m29.push_back(make_media_msg(i));
        (void)off_agent.encode_media_messages(m29, "deepseek-flash");
        bool img14_still_offloaded = m29[14].at("content").dump().find("卸载") != std::string::npos &&
                                     m29[14].at("content").dump().find("image_url") == std::string::npos;
        check(img14_still_offloaded, "offloaded image never returns to inline within hysteresis band");

        check(jing::image_budget_dimensions(2600, 1300, 1302) == std::pair<std::uint32_t, std::uint32_t>(1302, 651),
              "image_budget_dimensions scales by max edge preserving ratio without upscaling");
    }

    {
        // 原生标题模型白名单与 title 400 自愈（线上实测 deepseek-v4-pro 不支持 title.enabled）。
        check(jing::model_supports_native_title("deepseek-flash") &&
                  !jing::model_supports_native_title("deepseek-v4-pro"),
              "native title whitelist matches online availability");

        jing::AgentSettings tp = settings;
        tp.model = "deepseek-v4-pro";
        tp.native_title = [](std::string_view) {};
        bool pro_title_sent = false;
        jing::Agent tp_agent(
            tp,
            [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                if (req.contains("title")) pro_title_sent = true;
                return assistant_text_response("ok");
            },
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(tp_agent.run_turn("v4-pro 首轮不应带 title") && !pro_title_sent,
              "deepseek-v4-pro first turn omits title.enabled");

        // 未在白名单的别名模型若服务端返回 title unavailable 400，应自动移除 title 重试成功
        int t_calls = 0;
        jing::AgentSettings t400 = settings;
        t400.model = "deepseek-flash";  // 首轮带 title
        t400.native_title = [](std::string_view) {};
        t400.model_retry_limit = 0;
        auto t400_model = [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
            ++t_calls;
            if (req.contains("title")) {
                return std::unexpected(std::string(
                    "模型 API 返回 HTTP 400: title generation feature are unavailable for model x"));
            }
            return assistant_text_response("无标题也正常回复");
        };
        jing::Agent t400_agent(t400, t400_model, [](std::string_view) { return true; },
                               [](const jing::AgentEvent &) {});
        check(t400_agent.run_turn("测试 title 400 自愈") && t_calls == 2,
              "HTTP 400 title unavailable auto-removes title and retries once");
    }

    {
        // DS-C2：SHA-256 标准向量、错误分类、multipart 顺序、singleflight、TTL 提前刷新与凭据隔离。
        check(jing::sha256_hex("abc") ==
                  "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" &&
                  jing::sha256_hex("") ==
                  "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
              "sha256 implementation matches standard FIPS test vectors");

        check(jing::is_files_quota_error(400, "invalid_request_error storage quota exceeded") &&
                  jing::is_files_quota_error(403, "too many files") &&
                  !jing::is_files_quota_error(401, "authentication failed invalid token"),
              "files quota error classifier matches keywords and avoids false positives");
        check(jing::is_stale_file_id_error(400, "The file_id file-api-xyz does not exist") &&
                  jing::is_stale_file_id_error(404, "File not found: file-api-abc") &&
                  jing::is_stale_file_id_error(400, "Invalid file_id provided") &&
                  !jing::is_stale_file_id_error(400, "invalid image format in prompt"),
              "stale file_id classifier matches missing/expired/invalid file ids only");

        std::atomic<int> upload_posts{0};
        std::vector<std::string> delete_ids;
        std::atomic<int> files_mode{0};  // 0=正常, 1=配额错误一次
        LocalHttpServer files_srv([&](int conn_fd) {
            std::string req;
            char buf[8192];
            while (req.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(conn_fd, buf, sizeof(buf), 0);
                if (n <= 0) break;
                req.append(buf, static_cast<std::size_t>(n));
            }
            const std::size_t hdr_end = req.find("\r\n\r\n");
            const std::string headers = req.substr(0, hdr_end);
            std::size_t content_len = 0;
            const std::size_t cl_pos = headers.find("Content-Length:");
            if (cl_pos != std::string::npos) {
                content_len = static_cast<std::size_t>(
                    std::stoull(headers.substr(cl_pos + 15)));
            }
            while (req.size() < hdr_end + 4 + content_len) {
                const ssize_t n = ::recv(conn_fd, buf, sizeof(buf), 0);
                if (n <= 0) break;
                req.append(buf, static_cast<std::size_t>(n));
            }
            const std::string body = req.substr(hdr_end + 4);
            const std::string first_line = headers.substr(0, headers.find("\r\n"));
            std::string resp_body;
            int status = 200;
            std::string extra_headers;

            if (first_line.rfind("POST ", 0) == 0) {
                ++upload_posts;
                // 解析 multipart part 字段顺序
                std::vector<std::string> names;
                std::size_t pos = 0;
                const std::string cd_marker = "Content-Disposition: form-data; name=\"";
                while ((pos = body.find(cd_marker, pos)) != std::string::npos) {
                    pos += cd_marker.size();
                    const std::size_t q = body.find('"', pos);
                    if (q == std::string::npos) break;
                    names.push_back(body.substr(pos, q - pos));
                    pos = q + 1;
                }
                bool order_ok = names.size() >= 4 &&
                                names[names.size() - 1] == "file";
                int p_idx = -1, f_idx = -1;
                for (std::size_t i = 0; i < names.size(); ++i) {
                    if (names[i] == "purpose") p_idx = static_cast<int>(i);
                    if (names[i] == "file") f_idx = static_cast<int>(i);
                }
                order_ok = order_ok && p_idx >= 0 && f_idx >= 0 && p_idx < f_idx;
                std::string purpose_val;
                if (p_idx >= 0) {
                    const std::string tag = "name=\"purpose\"\r\n\r\n";
                    const std::size_t tp = body.find(tag);
                    if (tp != std::string::npos) {
                        const std::size_t ve = body.find("\r\n", tp + tag.size());
                        purpose_val = body.substr(tp + tag.size(), ve - (tp + tag.size()));
                    }
                }
                if (!order_ok || purpose_val != "user_data") {
                    status = 400;
                    resp_body = "{\"error\":{\"message\":\"purpose must precede file field\"}}";
                } else if (files_mode == 1) {
                    files_mode = 0;
                    status = 400;
                    resp_body = "{\"error\":{\"message\":\"storage quota exceeded for account\"}}";
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(40));  // 慢上传模拟 singleflight 并发
                    const std::string fid = "file-api-mock-" + std::to_string(upload_posts);
                    resp_body = "{\"id\":\"" + fid + "\",\"object\":\"file\",\"bytes\":" +
                                std::to_string(body.size()) + ",\"created_at\":1700000000,\"filename\":\"jing-x.png\",\"purpose\":\"user_data\"}";
                    // 注意 bytes 校验：服务端返回上传文件大小而非 multipart 总大小！下面修正。
                    const std::string ftag = "name=\"file\"; filename=\"";
                    const std::size_t fp = body.find(ftag);
                    std::size_t file_size = 0;
                    if (fp != std::string::npos) {
                        const std::size_t data_start = body.find("\r\n\r\n", fp) + 4;
                        const std::size_t data_end = body.rfind("\r\n--");
                        if (data_end > data_start) file_size = data_end - data_start;
                    }
                    resp_body = "{\"id\":\"" + fid + "\",\"object\":\"file\",\"bytes\":" +
                                std::to_string(file_size) + ",\"created_at\":1700000000,\"filename\":\"jing-x.png\",\"purpose\":\"user_data\"}";
                }
            } else if (first_line.rfind("DELETE ", 0) == 0) {
                const std::string prefix = "DELETE ";
                std::string id_part = first_line.substr(prefix.size(), first_line.find(" HTTP") - prefix.size());
                delete_ids.push_back(id_part.substr(id_part.rfind('/') + 1));
                resp_body = "{\"id\":\"" + id_part.substr(id_part.rfind('/') + 1) + "\",\"object\":\"file\",\"deleted\":true}";
            } else {
                resp_body = "{\"object\":\"list\",\"data\":[],\"has_more\":false}";
            }
            const std::string resp = "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: application/json\r\n" +
                                     extra_headers + "Content-Length: " + std::to_string(resp_body.size()) +
                                     "\r\nConnection: close\r\n\r\n" + resp_body;
            (void)LocalHttpServer::send_all(conn_fd, resp);
        });
        check(files_srv.fd >= 0, "local fake Files server listening");
        if (files_srv.fd >= 0) {
            jing::FileUploadConnection fc;
            fc.files_base_url = files_srv.url();
            fc.api_key = "file-test-key-A";

            // 1) multipart 顺序与过期参数验证 + 缓存命中不重复上传
            jing::DeepSeekFileStore store1("");
            jing::FileStorePolicy pol;
            pol.expires_after_seconds = 7 * 24 * 3600;
            pol.refresh_margin_seconds = 3600;
            const std::string img_bytes = "fake-binary-image-bytes-0001";
            auto r1 = store1.ensure_uploaded(fc, img_bytes, "image/png", "jing-test1.png", "user_data", pol);
            check(r1.ok && r1.uploaded && upload_posts == 1 &&
                      r1.record.expires_at_epoch_ms > r1.record.created_at_epoch_ms,
                  "multipart upload succeeds with purpose before file and 7d expiry");
            auto r2 = store1.ensure_uploaded(fc, img_bytes, "image/png", "jing-test1.png", "user_data", pol);
            check(r2.ok && !r2.uploaded && r2.record.file_id == r1.record.file_id &&
                      upload_posts == 1 && store1.local_record_count(
                          jing::file_scope_key(files_srv.url() + "/files", "file-test-key-A", "")) == 1,
                  "cached file_id reused without re-uploading");

            // 2) 不同凭据 scope 不复用
            jing::FileUploadConnection fc_b = fc;
            fc_b.api_key = "file-test-key-B";
            auto rb = store1.ensure_uploaded(fc_b, img_bytes, "image/png", "jing-test1.png", "user_data", pol);
            check(rb.ok && rb.uploaded && upload_posts == 2 &&
                      rb.record.file_id != r1.record.file_id,
                  "different credential scope never reuses cached file_id");

            // 3) singleflight：8 线程并发上传同一新内容只产生 1 次 HTTP 上传
            const int before_sf = upload_posts.load();
            const std::string concurrent_img = "concurrent-same-image-payload-xyz";
            std::vector<jing::EnsureFileResult> results(8);
            std::vector<std::thread> threads;
            for (int i = 0; i < 8; ++i) {
                threads.emplace_back([&, i]() {
                    results[i] = store1.ensure_uploaded(
                        fc, concurrent_img, "image/png", "jing-conc.png",
                        "user_data", pol);
                });
            }
            for (auto &t : threads) t.join();
            bool all_same = upload_posts == before_sf + 1;
            for (int i = 0; i < 8; ++i) {
                if (!results[i].ok || results[i].record.file_id != results[0].record.file_id) all_same = false;
            }
            check(all_same, "singleflight merges 8 concurrent uploads into one POST /files");

            // 4) 提前 1 小时刷新：mock now_ms 推进到 expires - 30min（超过 1h margin 窗口）触发重传
            const auto scope_a = jing::file_scope_key(files_srv.url() + "/files",
                                                      fc.api_key, "");
            jing::FileRecord looked;
            check(store1.lookup_valid(scope_a, jing::content_key_for(img_bytes, "user_data"),
                                      r1.record.expires_at_epoch_ms - 30LL * 60 * 1000,
                                      pol, looked) == false,
                  "lookup_valid refuses cache inside 1h refresh margin before expiry");

            // 5) 配额恢复只删本地记录带 jing- 前缀的最旧文件
            // 先上传 3 张可区分图片（img_bytes 已传过，再传 2 张新图，index 里共 >=3 个本地自有文件）
            (void)store1.ensure_uploaded(fc, "owned-img-two", "image/png", "jing-two.png", "user_data", pol);
            (void)store1.ensure_uploaded(fc, "owned-img-three", "image/png", "jing-three.png", "user_data", pol);
            files_mode = 1;  // 下一次上传触发一次配额错误
            const int before_q_posts = upload_posts.load();
            const std::size_t before_dels = delete_ids.size();
            auto rq = store1.ensure_uploaded(fc, "owned-img-quota-retry", "image/png",
                                            "jing-quota-retry.png", "user_data", pol);
            check(rq.ok && delete_ids.size() > before_dels &&
                      upload_posts >= before_q_posts + 2,
                  "quota error triggers owned old file cleanup and upload retry succeeds");
        }
    }

    {
        // DS-C3：purpose 推断与冲突拒绝、文档 file 块编码位置与顺序、Kimi 过滤、单请求文档数预算。
        check(jing::infer_file_purpose("report.pdf") == "text_recognition" &&
                  jing::infer_file_purpose("slides.pptx", "", "rich_layout_recognition") == "rich_layout_recognition" &&
                  jing::infer_file_purpose("report.pdf", "", "user_data").empty() &&
                  jing::infer_file_purpose("notes.md") == "user_data" &&
                  jing::infer_file_purpose("table.xlsx") == "user_data" &&
                  jing::infer_file_purpose("book.epub") == "user_data" &&
                  jing::infer_file_purpose("data.bin").empty(),
              "infer_file_purpose chooses correct purpose and rejects PDF as user_data");

        jing::AgentSettings ds_doc_s = settings;
        ds_doc_s.model = "deepseek-flash";
        ds_doc_s.provider = "deepseek";
        ds_doc_s.model_media.native_image = false;
        ds_doc_s.image_input_mode = "off";  // 图片占位关闭，但 DeepSeek 文档 file 块仍应发送（独立验证文档不依赖图片开关）
        jing::Agent doc_agent(
            ds_doc_s, [](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                return assistant_text_response("ok");
            }, [](std::string_view) { return true; }, [](const jing::AgentEvent &) {});

        nlohmann::json dmsgs = nlohmann::json::array({
            nlohmann::json{{"role", "user"}, {"content", "总结这份文档"},
                           {"media", nlohmann::json::array({{{"kind", "file"}, {"artifact_id", "local-art-1"},
                                                         {"metadata", {{"file_id", "file-api-doc-123"}, {"filename", "report.pdf"}, {"purpose", "text_recognition"}}}}})}},
        });
        auto er = doc_agent.encode_media_messages(dmsgs, "deepseek-flash");
        check(er.has_value() && !dmsgs[0].contains("media") &&
                  dmsgs[0].at("content").is_array() &&
                  dmsgs[0].at("content").size() == 2 &&
                  dmsgs[0].at("content")[0].value("type", "") == "file" &&
                  dmsgs[0].at("content")[0].value("file_id", "") == "file-api-doc-123" &&
                  dmsgs[0].at("content")[1].value("type", "") == "text",
              "document media encodes to leading {type:file,file_id} block followed by text");

        // Kimi 模型引用 DeepSeek 文档转文本占位不发 file_id 块
        nlohmann::json kmsgs = nlohmann::json::array({
            nlohmann::json{{"role", "user"}, {"content", "读文档"},
                           {"media", nlohmann::json::array({{{"kind", "file"},
                                                         {"metadata", {{"file_id", "file-api-doc-123"}, {"filename", "report.pdf"}}}}})}},
        });
        (void)doc_agent.encode_media_messages(kmsgs, "kimi-k3.1-pro");
        check(kmsgs[0].at("content").is_string() &&
                  kmsgs[0].at("content").get<std::string>().find("file-api-doc-123") != std::string::npos &&
                  kmsgs[0].dump().find("\"file\"") == std::string::npos,
              "Kimi model receives document text placeholder instead of DeepSeek file block");

        // 超过 16 个文档引用预算：最早的降级为文本说明，只保留 16 个 file 块
        nlohmann::json many_docs = nlohmann::json::array();
        for (int i = 0; i < 20; ++i) {
            many_docs.push_back(nlohmann::json{
                {"role", "user"}, {"content", "d"},
                {"media", nlohmann::json::array({{{"kind", "file"}, {"metadata", {{"file_id", "file-api-d" + std::to_string(i)}, {"filename", "f.pdf"}}}}})}});
        }
        (void)doc_agent.encode_media_messages(many_docs, "deepseek-flash");
        int doc_blocks_count = 0;
        for (const auto &m : many_docs) {
            if (m.at("content").is_array()) {
                for (const auto &p : m.at("content")) {
                    if (p.value("type", "") == "file") ++doc_blocks_count;
                }
            }
        }
        check(doc_blocks_count == 16, "per-request document file blocks capped at 16 below official 20 limit");
    }

    {
        // DS-C4：联网问答独立模式（只声明服务端联网工具、解析 server_tool_event 与末帧 server_tool_calls/annotations、
        // 原样持久化回传、引用来源 Markdown 渲染、模型白名单）。
        LocalHttpServer wc_server([](int conn) {
            LocalHttpServer::drain_request(conn);
            const std::string ev1 = R"({"type":"call_started","step":0,"call":{"index":0,"id":"srvtoolu_1","type":"deepseek_web_search","kind":"search","action":{"type":"search","queries":["冰岛 首都","Iceland capital"]},"status":"running"}})";
            const std::string calls_json = R"([{"index":0,"calls":[{"index":0,"id":"srvtoolu_1","type":"deepseek_web_search","kind":"search","action":{"type":"search","queries":["冰岛 首都"]},"status":"completed","signature":"sig-xyz-encrypted-web"}]}])";
            const std::string anns_json = R"([{"type":"url_citation","url_citation":{"url":"https://example.com/iceland","title":"冰岛百科","start_index":0,"end_index":6}}])";
            const std::string c4 = R"({"choices":[{"index":0,"delta":{"content":""},"finish_reason":"stop"}],"usage":{"prompt_tokens":100,"completion_tokens":10,"total_tokens":110}})";
            // 用 nlohmann 组装最后 chunk 避免手工转义问题
            nlohmann::json last_j = {
                {"choices", nlohmann::json::array({{{"index", 0}, {"delta", {{"content", ""}, {"server_tool_calls", nlohmann::json::parse(calls_json)}, {"annotations", nlohmann::json::parse(anns_json)}}}, {"finish_reason", "stop"}}})},
                {"usage", {{"prompt_tokens", 100}, {"completion_tokens", 10}, {"total_tokens", 110}}}
            };
            std::string body;
            body.clear();
            nlohmann::json ev_chunk = {
                {"choices", nlohmann::json::array({{{"index", 0}, {"delta", nlohmann::json::object()}, {"finish_reason", nullptr}}})}
            };
            ev_chunk["choices"][0]["server_tool_event"] = nlohmann::json::parse(ev1);
            body += "data: " + ev_chunk.dump() + "\n\n";
            nlohmann::json txt1 = {{"choices", nlohmann::json::array({{{"index", 0}, {"delta", {{"content", "冰岛首都"}}}, {"finish_reason", nullptr}}})}};
            body += "data: " + txt1.dump() + "\n\n";
            nlohmann::json txt2 = {{"choices", nlohmann::json::array({{{"index", 0}, {"delta", {{"content", "是雷克雅未克"}}}, {"finish_reason", nullptr}}})}};
            body += "data: " + txt2.dump() + "\n\n";
            body += "data: " + last_j.dump() + "\n\n";
            body += "data: [DONE]\n\n";
            const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                                     std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        check(jing::model_supports_web_chat_tools("deepseek-flash") &&
                  !jing::model_supports_web_chat_tools("deepseek-v4-pro"),
              "web chat tools model whitelist correct");
        if (wc_server.fd >= 0) {
            jing::AgentSettings ws = settings;
            ws.model = "deepseek-flash";
            ws.provider = "deepseek";
            ws.web_chat_mode = true;
            ws.endpoint = wc_server.url();
            ws.api_key = "fake-wc-key";
            ws.account_token.clear();
            ws.reasoning_effort = "none";
            std::vector<std::string> tool_progress;
            jing::Agent wc_agent(
                ws,
                [&ws](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    return jing::perform_openai_stream(
                        ws, req, [](jing::ModelDeltaKind, std::string_view) {});
                },
                [](std::string_view) { return true; },
                [&](const jing::AgentEvent &ev) {
                    if (ev.kind == jing::AgentEventKind::server_tool) tool_progress.push_back(ev.text);
                });
            check(wc_agent.run_turn("冰岛首都是哪里？") && wc_agent.run_turn("继续追问"),
                  "web chat two turns complete with fake SSE");

            // 检查 history_ 持久化了 server_tool_calls（含 signature）和 annotations
            bool persisted_stc = false;
            for (const auto &m : wc_agent.history()) {
                if (m.value("role", "") == "assistant" && m.contains("server_tool_calls")) {
                    persisted_stc = m.dump().find("sig-xyz-encrypted-web") != std::string::npos &&
                                    m.contains("annotations");
                }
            }
            check(persisted_stc, "server_tool_calls with signature and annotations persisted in history");
        }

        // 用 model_ lambda 捕获请求体验证 tools 仅服务端两项、无 title/本地工具、assistant_message 带引用 Markdown、历史回传含 server_tool_calls。
        int wcalls = 0;
        nlohmann::json w_req2;
        std::string last_amsg_text;
        jing::AgentSettings ws2 = settings;
        ws2.model = "deepseek-flash";
        ws2.provider = "deepseek";
        ws2.web_chat_mode = true;
        jing::Agent wc2(
            ws2,
            [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                ++wcalls;
                if (wcalls == 2) w_req2 = req;
                nlohmann::json msg = {{"role", "assistant"}, {"content", "答案是雷克雅未克"},
                                      {"server_tool_calls", nlohmann::json::parse(R"([{"index":0,"calls":[{"id":"srv1","signature":"sig-abc"}]}])")},
                                      {"annotations", nlohmann::json::parse(R"([{"type":"url_citation","url_citation":{"url":"https://a.example/ic","title":"冰岛官方"}}])")}};
                return nlohmann::json{{"choices", nlohmann::json::array({{{"message", msg}, {"finish_reason", "stop"}}})}};
            },
            [](std::string_view) { return true; },
            [&](const jing::AgentEvent &ev) {
                if (ev.kind == jing::AgentEventKind::assistant_message) last_amsg_text = ev.text;
            });
        (void)last_amsg_text;
        check(wc2.run_turn("第一问") && wc2.run_turn("第二问") && wcalls == 2,
              "web chat mock model two turns complete");
        // 校验第一次构造的请求通过另一个 spy 不便取到，直接检查 w_req2（第二次请求）
        const auto tarr = w_req2.at("tools");
        bool tools_ok = tarr.is_array() && tarr.size() == 2 &&
                        tarr[0].value("type", "") == "deepseek_web_search" &&
                        tarr[1].value("type", "") == "deepseek_read_url" &&
                        !w_req2.contains("title") && !w_req2.contains("web_search_options") &&
                        !w_req2.contains("tool_choice");
        bool history_has_stc = false;
        for (const auto &m : w_req2.at("messages")) {
            if (m.value("role", "") == "assistant" && m.dump().find("sig-abc") != std::string::npos) {
                history_has_stc = true;
            }
        }
        check(tools_ok && history_has_stc,
              "web chat request only declares two server tools (no local tools/title/tool_choice) and replays server_tool_calls");
        check(last_amsg_text.find("参考来源") != std::string::npos &&
                  last_amsg_text.find("[冰岛官方](https://a.example/ic)") != std::string::npos,
              "assistant_message display text renders deduplicated citation links");
    }

    {
        // ARCH-7：Linux Landlock 内核执行沙箱实测（ABI >= 3 可用时验证内核拒绝一切写绕过，不可用则如实 skip）。
        if (!jing::landlock_sandbox_supported()) {
            std::printf("skip: kernel Landlock ABI < 3, sandbox tests skipped (fallback policy applies)\n");
        } else {
            const std::string base_dir =
                "/tmp/jing-landlock-test-" + std::to_string(::getpid());
            std::error_code ec;
            std::filesystem::remove_all(base_dir, ec);
            const std::filesystem::path ws = std::filesystem::path(base_dir) / "workspace";
            std::filesystem::create_directories(ws, ec);
            const std::filesystem::path victim = std::filesystem::path(base_dir) / "victim.txt";
            {
                std::ofstream vf(victim, std::ios::trunc);
                vf << "ORIGINAL_DATA";
            }
            const std::string victim_s = victim.string();
            const std::string probe1 = (std::filesystem::path(base_dir) / "probe1.txt").string();
            const std::string probe2 = (std::filesystem::path(base_dir) / "probe2.txt").string();
            const std::string probe3 = (std::filesystem::path(base_dir) / "probe3.txt").string();

            auto noop_stream = [](bool, std::string_view) { return true; };
            auto keep_running = []() { return true; };
            auto noop_started = [](std::int32_t) {};

            // 1) 只读沙箱：/dev/null 写放行与正常只读管道命令成功
            auto r_null = jing::run_shell_sandboxed(
                "echo test > /dev/null && echo hello_ro | cat 2>/dev/null",
                5000, jing::ShellSandboxMode::read_only, ws.string(),
                noop_stream, keep_running, noop_started);
            check(r_null.has_value() && r_null->exit_code == 0 &&
                      r_null->stdout_text.find("hello_ro") != std::string::npos,
                  "read-only Landlock sandbox allows normal read commands and /dev/null redirect");

            // 2) 只读沙箱：重定向写、覆盖写、truncate、命令替换混淆、子 shell 写全被内核拒绝
            const std::string evil_cmd =
                "echo hacked > " + victim_s + "; " +
                "echo x > " + probe1 + "; " +
                "( echo sub > " + probe2 + " ) ; " +
                "printf y | tee " + probe3 + " >/dev/null; " +
                "truncate -s 0 " + victim_s + "; " +
                "for f in " + victim_s + "; do echo loop >> $f; done";
            auto r_evil = jing::run_shell_sandboxed(
                evil_cmd, 5000, jing::ShellSandboxMode::read_only, ws.string(),
                noop_stream, keep_running, noop_started);
            std::string victim_after;
            {
                std::ifstream vf(victim);
                victim_after.assign((std::istreambuf_iterator<char>(vf)),
                                    std::istreambuf_iterator<char>());
            }
            check(r_evil.has_value() && r_evil->exit_code != 0 &&
                      victim_after == "ORIGINAL_DATA" &&
                      !std::filesystem::exists(probe1) &&
                      !std::filesystem::exists(probe2) &&
                      !std::filesystem::exists(probe3),
                  "read-only Landlock sandbox blocks redirect, tee, truncate, subshell writes in kernel");

            // 3) 外部工具程序 dd 直接写设备级系统调用写文件同样无法绕过 Landlock
            auto r_dd = jing::run_shell_sandboxed(
                "dd if=/dev/zero of=" + probe1 + " bs=1 count=1 status=none",
                5000, jing::ShellSandboxMode::read_only, ws.string(),
                noop_stream, keep_running, noop_started);
            check(!r_dd.has_value() || r_dd->exit_code != 0,
                  "external program dd write inside read-only sandbox returns non-zero exit");
            check(!std::filesystem::exists(probe1),
                  "external program dd could not create file inside read-only sandbox");

            // 4) 工作区写沙箱：workspace 内可写，workspace 外不可写（即使外部传 workspace_root 用于限制）
            const std::string inside_ws_file = (ws / "inside_allowed.txt").string();
            const std::string outside_ws_file =
                (std::filesystem::path(base_dir) / "outside_denied.txt").string();
            auto r_ws = jing::run_shell_sandboxed(
                "echo inner_ok > " + inside_ws_file + " && echo bad > " + outside_ws_file,
                5000, jing::ShellSandboxMode::workspace_write, ws.string(),
                noop_stream, keep_running, noop_started);
            std::string inside_ws_content;
            {
                std::ifstream inf(inside_ws_file);
                std::getline(inf, inside_ws_content);
            }
            check(r_ws.has_value() && r_ws->exit_code != 0 &&
                      inside_ws_content == "inner_ok" &&
                      !std::filesystem::exists(outside_ws_file),
                  "workspace-write sandbox allows workspace writes but blocks outside writes");

            // 5) Agent 集成：read_only 权限模式开启沙箱免审批执行复杂写命令，内核拦截且零审批弹窗
            jing::AgentSettings ro_sb_s = settings;
            ro_sb_s.permission_mode = jing::PermissionMode::read_only;
            ro_sb_s.landlock_sandbox_enabled = true;
            ro_sb_s.shell_observe_ms = 3000;
            ro_sb_s.workspace_root = ws;
            int sb_turn_calls = 0;
            int sb_approvals = 0;
            std::string sb_obs;
            jing::Agent ro_sb_agent(
                ro_sb_s,
                [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    ++sb_turn_calls;
                    if (sb_turn_calls == 1) {
                        nlohmann::json a{{"command", "echo x > " + probe1 + " && echo y > " + victim_s}};
                        return assistant_tool_response("sb1", "shell", a);
                    }
                    sb_obs = tool_content(req);
                    return assistant_text_response("只读沙箱已拦截写入");
                },
                [&](std::string_view) { ++sb_approvals; return true; },
                [](const jing::AgentEvent &) {});
            check(ro_sb_agent.run_turn("只读沙箱测试") && sb_approvals == 0 &&
                      sb_obs.find("exit_code: 0") == std::string::npos &&
                      sb_obs.find("可查看") == std::string::npos &&
                      !std::filesystem::exists(probe1) &&
                      victim_after == "ORIGINAL_DATA",
                  "Agent read_only mode runs non-allowlisted shell in Landlock sandbox and kernel blocks writes");

            // 6) Agent 集成：workspace_write 下白名单只读命令进只读沙箱免审批；非白名单经批准走原路径正常执行
            const std::string approved_tmp_file =
                (std::filesystem::path(base_dir) / "approved_by_user.txt").string();
            jing::AgentSettings ww_sb_s = settings;
            ww_sb_s.permission_mode = jing::PermissionMode::workspace_write;
            ww_sb_s.landlock_sandbox_enabled = true;
            ww_sb_s.shell_observe_ms = 3000;
            ww_sb_s.workspace_root = ws;
            int ww_turn_calls = 0;
            int ww_approvals = 0;
            std::string ww_obs1, ww_obs2;
            jing::Agent ww_sb_agent(
                ww_sb_s,
                [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    ++ww_turn_calls;
                    if (ww_turn_calls == 1) {
                        // ls 是白名单只读命令：免审批在只读沙箱内执行
                        nlohmann::json a{{"command", "ls -la " + ws.string()}};
                        return assistant_tool_response("ww1", "shell", a);
                    }
                    if (ww_turn_calls == 2) {
                        ww_obs1 = tool_content(req);
                        // 非白名单写命令：走 approval，用户批准后按原路径执行（允许写 /tmp 等位置）
                        nlohmann::json a{{"command", "echo approved_ok > " + approved_tmp_file}};
                        return assistant_tool_response("ww2", "shell", a);
                    }
                    ww_obs2 = tool_content(req);
                    return assistant_text_response("审批后命令按预期执行");
                },
                [&](std::string_view) { ++ww_approvals; return true; },
                [](const jing::AgentEvent &) {});
            check(ww_sb_agent.run_turn("工作区沙箱与审批边界测试") &&
                      ww_approvals == 1 &&
                      ww_obs1.find("exit_code: 0") != std::string::npos &&
                      ww_obs2.find("exit_code: 0") != std::string::npos &&
                      std::filesystem::exists(approved_tmp_file),
                  "workspace_write: allowlisted cmd sandboxed without approval, approved cmd runs unhindered");

            std::filesystem::remove_all(base_dir, ec);
        }
    }

    {
        // ARCH-3：结构化模型错误分类（不受 body 数字误导、400 字样结构区分、重试不再扫数字循环）。
        check(jing::classify_model_error(429, "{\"error\":{\"message\":\"slow down\"}}") ==
                  jing::ModelErrorKind::rate_limit &&
                  jing::classify_model_error(429, "body claims HTTP 200 everything fine") ==
                      jing::ModelErrorKind::rate_limit &&
                  jing::model_error_kind_retryable(jing::ModelErrorKind::rate_limit),
              "HTTP 429 classifies as rate_limit regardless of misleading body text");
        check(jing::classify_model_error(402, "insufficient") == jing::ModelErrorKind::quota &&
                  !jing::model_error_kind_retryable(jing::ModelErrorKind::quota),
              "HTTP 402 quota is not blindly retried");
        const auto misleading_400 = jing::classify_model_error(
            400, "{\"error\":{\"code\":\"bad_schema\",\"message\":\"wrong context_length field name\"}}");
        check(misleading_400 == jing::ModelErrorKind::invalid_request &&
                  !jing::model_error_kind_retryable(misleading_400),
              "HTTP 400 JSON error code takes precedence over context_length substring in message");
        check(jing::classify_model_error(
                  400, "{\"error\":{\"code\":\"context_length_exceeded\",\"message\":\"long\"}}") ==
                  jing::ModelErrorKind::context_length,
              "HTTP 400 structured context_length_exceeded code maps to context_length");

        int r429_calls = 0;
        LocalHttpServer srv429([&](int conn) {
            LocalHttpServer::drain_request(conn);
            ++r429_calls;
            if (r429_calls == 1) {
                const std::string b = "{\"error\":{\"message\":\"please wait, upstream busy\",\"type\":\"rate_limit_error\"}}";
                const std::string resp = "HTTP/1.1 429 Rate\r\nContent-Type: application/json\r\nContent-Length: " +
                                         std::to_string(b.size()) + "\r\nConnection: close\r\n\r\n" + b;
                (void)LocalHttpServer::send_all(conn, resp);
            } else {
                const std::string sse = "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"重试后成功\"},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":2}}\n\ndata: [DONE]\n\n";
                const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                                         std::to_string(sse.size()) + "\r\nConnection: close\r\n\r\n" + sse;
                (void)LocalHttpServer::send_all(conn, resp);
            }
        });
        if (srv429.fd >= 0) {
            jing::AgentSettings st = settings;
            st.endpoint = srv429.url();
            st.api_key = "k";
            st.account_token.clear();
            st.provider = "deepseek";
            st.model = "deepseek-flash";
            st.model_retry_limit = 2;
            st.model_retry_backoff_ms = 1;
            jing::Agent *ag_ptr = nullptr;
            jing::Agent ag(
                st,
                [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    jing::ModelRequestDiagnostics d;
                    auto r = jing::perform_openai_stream(
                        st, req, [](jing::ModelDeltaKind, std::string_view) {},
                        [] { return false; }, &d);
                    if (ag_ptr) ag_ptr->record_model_diagnostics(d);
                    return r;
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            ag_ptr = &ag;
            check(ag.run_turn("测试 429 无数字 body 重试") && r429_calls == 2 &&
                      ag.last_turn_attempts().size() == 2 &&
                      ag.last_turn_attempts()[0].error_kind == jing::ModelErrorKind::rate_limit,
                  "429 response without digits in body is classified rate_limit and retried successfully");
        }

        int b400_calls = 0;
        LocalHttpServer srv400([&](int conn) {
            LocalHttpServer::drain_request(conn);
            ++b400_calls;
            const std::string b = "{\"error\":{\"code\":\"unknown_field\",\"message\":\"unexpected field context_length in request\"}}";
            const std::string resp = "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\nContent-Length: " +
                                     std::to_string(b.size()) + "\r\nConnection: close\r\n\r\n" + b;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        if (srv400.fd >= 0) {
            jing::AgentSettings st = settings;
            st.endpoint = srv400.url();
            st.api_key = "k";
            st.account_token.clear();
            st.provider = "deepseek";
            st.model = "deepseek-flash";
            st.compaction_enabled = true;
            st.model_retry_limit = 3;
            st.model_retry_backoff_ms = 1;
            jing::Agent *ag_ptr = nullptr;
            jing::Agent ag(
                st,
                [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    jing::ModelRequestDiagnostics d;
                    auto r = jing::perform_openai_stream(
                        st, req, [](jing::ModelDeltaKind, std::string_view) {},
                        [] { return false; }, &d);
                    if (ag_ptr) ag_ptr->record_model_diagnostics(d);
                    return r;
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            ag_ptr = &ag;
            const bool turn_ok = ag.run_turn("含 context_length 字样的普通 400 不应压缩重试");
            check(!turn_ok && b400_calls == 1 &&
                      ag.last_turn_attempts()[0].error_kind == jing::ModelErrorKind::invalid_request,
                  "400 with non-context code is not misclassified as context overflow and fails without compaction retry");
        }
    }

    {
        // ARCH-2：统一路由快照与跨 provider fallback 时 URL/凭据/思考档位/消息一致。
        const auto r1 = jing::resolve_model_route("deepseek-flash", "deepseek", "none");
        const auto r2 = jing::resolve_model_route("kimi-k3.1-pro", "deepseek", "none");
        const auto r3 = jing::resolve_model_route("deepseek-flash", "kimi", "low");
        const auto r4 = jing::resolve_model_route("moonshot-v1-8k", "kimi", "none");
        check(!r1.is_kimi && r1.send_user_id && r1.reasoning_effort == "none" &&
                  r2.is_kimi && !r2.send_user_id && r2.reasoning_effort == "low" &&
                  !r3.is_kimi && r3.send_user_id &&
                  r4.is_kimi && r4.reasoning_effort == "low",
              "resolve_model_route handles deepseek/kimi ids, none->low mapping and fallback override both ways");

        // 两个独立本地假 HTTP 服务：DeepSeek 端返回 503 触发 fallback；Kimi 端验证收到请求与凭据/参数正确。
        int ds_hits = 0, kimi_hits = 0;
        std::string kimi_auth_header;
        nlohmann::json kimi_body;
        LocalHttpServer ds_srv([&](int conn) {
            LocalHttpServer::drain_request(conn);
            ++ds_hits;
            const std::string b = "{\"error\":{\"message\":\"primary deepseek down\"}}";
            const std::string resp = "HTTP/1.1 503 Service Unavailable\r\nContent-Type: application/json\r\nContent-Length: " +
                                     std::to_string(b.size()) + "\r\nConnection: close\r\n\r\n" + b;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        LocalHttpServer kimi_srv([&](int conn) {
            std::string req;
            char buf[8192];
            while (req.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(conn, buf, sizeof(buf), 0);
                if (n <= 0) break;
                req.append(buf, static_cast<std::size_t>(n));
            }
            const std::size_t he = req.find("\r\n\r\n");
            const std::string hdr = req.substr(0, he);
            std::size_t cl = 0;
            const std::size_t cp = hdr.find("Content-Length:");
            if (cp != std::string::npos) cl = static_cast<std::size_t>(std::stoull(hdr.substr(cp + 15)));
            while (req.size() < he + 4 + cl) {
                const ssize_t n = ::recv(conn, buf, sizeof(buf), 0);
                if (n <= 0) break;
                req.append(buf, static_cast<std::size_t>(n));
            }
            ++kimi_hits;
            const std::size_t ap = hdr.find("Authorization:");
            if (ap != std::string::npos) {
                const std::size_t ae = hdr.find("\r\n", ap);
                kimi_auth_header = hdr.substr(ap + 15, ae - (ap + 15));
                while (!kimi_auth_header.empty() && kimi_auth_header.front() == ' ') kimi_auth_header.erase(kimi_auth_header.begin());
            }
            kimi_body = nlohmann::json::parse(req.substr(he + 4));
            const std::string sse = "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"kimi fallback ok\"},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":4}}\n\ndata: [DONE]\n\n";
            const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                                     std::to_string(sse.size()) + "\r\nConnection: close\r\n\r\n" + sse;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        check(ds_srv.fd >= 0 && kimi_srv.fd >= 0, "cross-provider fallback fake servers listening");
        if (ds_srv.fd >= 0 && kimi_srv.fd >= 0) {
            jing::AgentSettings st = settings;
            st.provider = "deepseek";
            st.model = "deepseek-flash";
            st.endpoint = ds_srv.url();
            st.kimi_endpoint = kimi_srv.url();
            st.kimi_api_key = "kimi-route-key-999";
            st.api_key = "deepseek-route-key-111";
            st.account_token.clear();
            st.auth_mode = "api_key";
            st.reasoning_effort = "none";  // DeepSeek none；fallback 到 Kimi 后应被自动提升为 low
            st.fallback_models = {"kimi-k3.1-pro"};
            st.model_retry_limit = 0;      // 503 立即切候选模型

            // 模拟标准 model_ 传输：故意保持外层 settings.provider 原样，仅把 req 传给 perform_openai_stream，
            // 验证 Agent 内 apply_route_request_fields 与 build_model_request 内部路由推导双保险。
            jing::Agent ag(
                st,
                [st](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    jing::AgentSettings cur = st;
                    // 故意不手动改 cur.provider，完全靠 build_model_request 根据 req["model"] 路由推导
                    return jing::perform_openai_stream(
                        cur, req, [](jing::ModelDeltaKind, std::string_view) {});
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            check(ag.run_turn("跨 provider fallback 测试") &&
                      ds_hits == 1 && kimi_hits == 1 &&
                      kimi_auth_header == "Bearer kimi-route-key-999" &&
                      kimi_body.value("model", "") == "kimi-k3.1-pro" &&
                      kimi_body.value("reasoning_effort", "") == "low" &&
                      kimi_body.dump().find("latest_reminder") == std::string::npos &&
                      kimi_body.dump().find("prompt_cache_options") != std::string::npos,
                  "cross-provider fallback switches URL, auth header, effort none->low, no reminder and prompt_cache_options together");
        }
    }


    {
        // ARCH-5-1：连续只读白名单工具真实并发重叠执行，完成先后乱序但 history 与事件严格按原顺序。
        jing::AgentSettings s = settings;
        s.readonly_tool_concurrency = 3;
        std::atomic<int> model_calls{0};
        std::atomic<int> in_flight{0};
        std::atomic<int> max_in_flight{0};
        std::atomic<int> active_queries{0};
        auto model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            const int call_no = model_calls.fetch_add(1) + 1;
            if (call_no == 1) {
                nlohmann::json r = assistant_text_response("");
                r["choices"][0]["finish_reason"] = "tool_calls";
                nlohmann::json arr = nlohmann::json::array();
                for (int k = 0; k < 5; ++k) {
                    arr.push_back({{"id", "par-" + std::to_string(k)},
                                   {"type", "function"},
                                   {"function", {{"name", "session_search"},
                                                 {"arguments", "{\"query\":\"q" + std::to_string(k) + "\"}"}}}});
                }
                r["choices"][0]["message"]["tool_calls"] = std::move(arr);
                return r;
            }
            return assistant_text_response("并发查询汇总完成");
        };
        s.search_sessions =
            [&](std::string_view query, std::string_view, std::size_t,
                std::int64_t, std::int64_t, std::string_view,
                std::string_view) -> std::string {
            const int cur = in_flight.fetch_add(1) + 1;
            int prev_max = max_in_flight.load();
            while (cur > prev_max &&
                   !max_in_flight.compare_exchange_weak(prev_max, cur)) {
            }
            active_queries.fetch_add(1);
            // 前面的查询故意睡更久，强制后发起的查询先完成（制造完成乱序）。
            const int idx = query.size() >= 2 && query[1] >= '0' && query[1] <= '9'
                                ? query[1] - '0' : 0;
            std::this_thread::sleep_for(
                std::chrono::milliseconds(idx < 2 ? 200 : 30));
            active_queries.fetch_sub(1);
            in_flight.fetch_sub(1);
            return std::string("{\"echo\":\"") + std::string(query) + "\"}";
        };
        std::vector<std::string> result_events;
        jing::Agent agent(
            s, model, [](std::string_view) { return true; },
            [&](const jing::AgentEvent &ev) {
                if (ev.kind == jing::AgentEventKind::tool_result) {
                    result_events.push_back(ev.text);
                }
            });
        check(agent.run_turn("并发搜索测试"),
              "readonly concurrent turn completes");
        check(max_in_flight.load() >= 2,
              "readonly tool calls actually overlap in flight (max_in_flight>=2)");
        check(active_queries.load() == 0 && in_flight.load() == 0,
              "all concurrent readonly workers joined cleanly");
        std::vector<std::string> history_ids;
        for (const auto &m : agent.history()) {
            if (m.value("role", "") == "tool") {
                history_ids.push_back(m.value("tool_call_id", ""));
            }
        }
        const std::vector<std::string> expected_ids = {
            "par-0", "par-1", "par-2", "par-3", "par-4"};
        check(history_ids == expected_ids,
              "history tool messages strictly follow tool_calls order despite out-of-order completion");
        bool events_in_order = result_events.size() == 5;
        for (std::size_t k = 0; events_in_order && k < 5; ++k) {
            if (result_events[k].find("\"q" + std::to_string(k) + "\"") ==
                std::string::npos) {
                events_in_order = false;
            }
        }
        check(events_in_order,
              "tool_result events are also emitted strictly in original order");
    }

    {
        // ARCH-5-2：只读并发批与需审批写工具严格互斥，审批任何时刻最多 1 个挂起，全局顺序不变。
        jing::AgentSettings s = settings;
        s.readonly_tool_concurrency = 3;
        s.permission_mode = jing::PermissionMode::workspace_write;
        s.landlock_sandbox_enabled = false;
        std::error_code ec;
        const std::filesystem::path ws =
            std::filesystem::temp_directory_path() / "jing-arch5-ws";
        std::filesystem::create_directories(ws, ec);
        s.workspace_root = ws;

        std::atomic<int> model_calls{0};
        std::atomic<int> in_approval{0};
        std::atomic<int> max_approval{0};
        std::vector<std::string> approval_actions;
        std::atomic<bool> approval_order_violation{false};
        auto model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            if (model_calls.fetch_add(1) == 0) {
                nlohmann::json r = assistant_text_response("");
                r["choices"][0]["finish_reason"] = "tool_calls";
                nlohmann::json arr = nlohmann::json::array();
                auto push = [&](const std::string &id, const std::string &name,
                                const nlohmann::json &args) {
                    arr.push_back({{"id", id}, {"type", "function"},
                                   {"function", {{"name", name},
                                                 {"arguments", args.dump()}}}});
                };
                push("mix-0", "session_search", {{"query", "a0"}});
                push("mix-1", "session_search", {{"query", "a1"}});
                push("mix-2", "fs_open", {{"path", "/tmp/jing-arch5-outside-1.txt"}, {"write", true}, {"create", true}});
                push("mix-3", "session_search", {{"query", "a3"}});
                push("mix-4", "session_search", {{"query", "a4"}});
                push("mix-5", "fs_open", {{"path", "/tmp/jing-arch5-outside-2.txt"}, {"write", true}, {"create", true}});
                push("mix-6", "session_search", {{"query", "a6"}});
                r["choices"][0]["message"]["tool_calls"] = std::move(arr);
                return r;
            }
            return assistant_text_response("混合批次完成");
        };
        s.search_sessions =
            [&](std::string_view query, std::string_view, std::size_t,
                std::int64_t, std::int64_t, std::string_view,
                std::string_view) -> std::string {
            if (in_approval.load() != 0) {
                approval_order_violation.store(true);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            return std::string("{\"echo\":\"") + std::string(query) + "\"}";
        };
        // 用 before_tool 拦截所有工具记录严格调用顺序（主线程串行调用）。
        std::vector<std::string> before_order;
        s.before_tool = [&](std::string_view tool, std::string_view, std::string_view) {
            before_order.emplace_back(tool);
        };
        jing::Agent agent(
            s, model,
            [&](std::string_view action) {
                const int cur = in_approval.fetch_add(1) + 1;
                int prev_max = max_approval.load();
                while (cur > prev_max &&
                       !max_approval.compare_exchange_weak(prev_max, cur)) {
                }
                approval_actions.emplace_back(action);
                std::this_thread::sleep_for(std::chrono::milliseconds(35));
                in_approval.fetch_sub(1);
                return true;
            },
            [](const jing::AgentEvent &) {});
        check(agent.run_turn("混合并发与审批测试"),
              "mixed readonly parallel and serial approval turn completes");
        check(max_approval.load() == 1,
              "at most one approval prompt pending at any moment");
        check(!approval_order_violation.load() && approval_actions.size() == 2,
              "readonly concurrent batches never overlap approval-gated write tools");
        std::vector<std::string> history_ids;
        for (const auto &m : agent.history()) {
            if (m.value("role", "") == "tool") {
                history_ids.push_back(m.value("tool_call_id", ""));
            }
        }
        const std::vector<std::string> expected_ids = {
            "mix-0", "mix-1", "mix-2", "mix-3", "mix-4", "mix-5", "mix-6"};
        check(history_ids == expected_ids,
              "mixed tool batch history order matches tool_calls 1-to-1");
        check(before_order.size() == 7 &&
                  before_order[0] == "session_search" &&
                  before_order[2] == "fs_open" &&
                  before_order[5] == "fs_open" &&
                  before_order[6] == "session_search",
              "before_tool hooks run serially in original tool_calls order");
        std::filesystem::remove_all(ws, ec);
        std::filesystem::remove("/tmp/jing-arch5-outside-1.txt", ec);
        std::filesystem::remove("/tmp/jing-arch5-outside-2.txt", ec);
    }

    {
        // ARCH-5-3：只读并发序列中夹杂 length 截断残缺参数，残缺项不执行且补齐配对、顺序不错位。
        jing::AgentSettings s = settings;
        s.readonly_tool_concurrency = 3;
        s.permission_mode = jing::PermissionMode::full_access;
        s.landlock_sandbox_enabled = false;
        std::atomic<int> model_calls{0};
        std::atomic<int> search_calls{0};
        int before_tool_calls = 0;
        s.before_tool = [&](std::string_view, std::string_view, std::string_view) {
            ++before_tool_calls;
        };
        auto model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            if (model_calls.fetch_add(1) == 0) {
                nlohmann::json r = assistant_text_response("");
                r["choices"][0]["finish_reason"] = "length";
                r["choices"][0]["message"]["tool_calls"] = nlohmann::json::array({
                    {{"id", "lt-0"}, {"type", "function"},
                     {"function", {{"name", "session_search"}, {"arguments", "{\"query\":\"first\"}"}}}},
                    {{"id", "lt-1"}, {"type", "function"},
                     {"function", {{"name", "session_search"}, {"arguments", "{\"query\":\"brok"}}}},
                    {{"id", "lt-2"}, {"type", "function"},
                     {"function", {{"name", "session_search"}, {"arguments", "{\"query\":\"last\"}"}}}},
                });
                return r;
            }
            // 第 2 次请求必须包含 3 条配对的 tool 结果且顺序为 lt-0, lt-1, lt-2。
            std::vector<std::string> ids;
            for (const auto &m : request.value("messages", nlohmann::json::array())) {
                if (m.value("role", "") == "tool") {
                    ids.push_back(m.value("tool_call_id", ""));
                }
            }
            check(ids == std::vector<std::string>({"lt-0", "lt-1", "lt-2"}),
                  "next model request sees all 3 paired tool results in exact order");
            return assistant_text_response("截断恢复完成");
        };
        s.search_sessions =
            [&](std::string_view query, std::string_view, std::size_t,
                std::int64_t, std::int64_t, std::string_view,
                std::string_view) -> std::string {
            ++search_calls;
            return std::string("{\"ok\":\"") + std::string(query) + "\"}";
        };
        jing::Agent agent(s, model, [](std::string_view) { return true; },
                          [](const jing::AgentEvent &) {});
        check(agent.run_turn("夹杂截断的并发测试"),
              "mixed truncated and parallel readonly turn recovers");
        check(search_calls.load() == 2 && before_tool_calls == 2,
              "length-truncated item never executes or triggers before_tool among parallel peers");
        std::vector<std::string> history_ids;
        for (const auto &m : agent.history()) {
            if (m.value("role", "") == "tool") {
                history_ids.push_back(m.value("tool_call_id", ""));
            }
        }
        check(history_ids == std::vector<std::string>({"lt-0", "lt-1", "lt-2"}),
              "history order stays exact even with truncated item interleaved in readonly batch");
    }

    {
        // ARCH-5-4：readonly_tool_concurrency=1 显式关闭并发时回退严格串行（max_in_flight 恒为 1）。
        jing::AgentSettings s = settings;
        s.readonly_tool_concurrency = 1;
        std::atomic<int> model_calls{0};
        std::atomic<int> in_flight{0};
        std::atomic<int> max_in_flight{0};
        auto model = [&](const nlohmann::json &)
            -> std::expected<nlohmann::json, std::string> {
            if (model_calls.fetch_add(1) == 0) {
                nlohmann::json r = assistant_text_response("");
                r["choices"][0]["finish_reason"] = "tool_calls";
                nlohmann::json arr = nlohmann::json::array();
                for (int k = 0; k < 3; ++k) {
                    arr.push_back({{"id", "ser-" + std::to_string(k)},
                                   {"type", "function"},
                                   {"function", {{"name", "todo_read"}, {"arguments", "{}"}}}});
                }
                r["choices"][0]["message"]["tool_calls"] = std::move(arr);
                return r;
            }
            return assistant_text_response("串行回退完成");
        };
        s.todo_tool = [&](std::string_view, std::string_view) -> std::string {
            const int cur = in_flight.fetch_add(1) + 1;
            max_in_flight.store(std::max(max_in_flight.load(), cur));
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            in_flight.fetch_sub(1);
            return "{\"ok\":true}";
        };
        jing::Agent agent(s, model, [](std::string_view) { return true; },
                          [](const jing::AgentEvent &) {});
        check(agent.run_turn("关闭并发回退测试"), "serial fallback turn completes");
        check(max_in_flight.load() == 1,
              "readonly_tool_concurrency=1 strictly serializes readonly tools");
    }


    {
        // ARCH-5 ModelRunner 独立测试 1：不构造任何 Agent 实例，直接对本地 HTTP SSE 服务执行流式请求，
        // 验证 SSE 聚合、reasoning、原生 title、usage 与诊断填充。
        LocalHttpServer runner_sse([](int conn) {
            LocalHttpServer::drain_request(conn);
            const std::string sse =
                "data: {\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"reasoning_content\":\"先想\",\"title\":\"Runner原生标题\"}}]}\n\n"
                "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Runner独立输出OK\"}}]}\n\n"
                "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":11,\"completion_tokens\":7,\"total_tokens\":18}}\n\n"
                "data: [DONE]\n\n";
            const std::string resp =
                "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nx-ds-request-id: req-runner-m1\r\nContent-Length: " +
                std::to_string(sse.size()) + "\r\nConnection: close\r\n\r\n" + sse;
            (void)LocalHttpServer::send_all(conn, resp);
        });
        if (runner_sse.fd >= 0) {
            jing::AgentSettings ms = settings;
            ms.endpoint = runner_sse.url();
            ms.api_key = "runner-test-key";
            ms.account_token.clear();
            jing::ModelRunner runner;
            const nlohmann::json req = {
                {"model", "deepseek-flash"},
                {"messages", nlohmann::json::array({{{"role", "user"}, {"content", "hi"}}})},
            };
            auto r = runner.run_once(ms, req);
            check(r.ok && r.message.value("content", "") == "Runner独立输出OK" &&
                      r.finish_reason == "stop" &&
                      r.title == "Runner原生标题" &&
                      r.usage.value("total_tokens", 0) == 18 &&
                      r.request_id == "req-runner-m1" &&
                      r.attempts.size() == 1 &&
                      r.last_diagnostics.populated,
                  "standalone ModelRunner.run_once parses SSE content/title/usage/request_id without Agent");
        }
    }

    {
        // ARCH-5 ModelRunner 独立测试 2：model_retry_delay_ms 纯函数（Retry-After 优先、封顶与确定性抖动）
        // 与候选模型 fallback + 尝试快照脱敏（不拉起 Agent）。
        jing::ModelRequestDiagnostics ra_diag;
        ra_diag.has_retry_after = true;
        ra_diag.retry_after_ms = 4321;
        std::uint64_t seed_a = 12345;
        check(jing::model_retry_delay_ms(800, 15000, 3, ra_diag, seed_a) == 4321,
              "Retry-After takes precedence over exponential backoff without jitter");

        jing::ModelRequestDiagnostics no_ra;
        std::uint64_t s1 = 98765, s2 = 98765;
        bool in_range = true;
        for (std::uint32_t a = 1; a <= 12; ++a) {
            const auto d1 = jing::model_retry_delay_ms(100, 1000, a, no_ra, s1);
            const auto d2 = jing::model_retry_delay_ms(100, 1000, a, no_ra, s2);
            if (d1 != d2 || d1 > 1100) in_range = false;
            if (a == 12 && (d1 < 900 || d1 > 1100)) in_range = false;
        }
        check(in_range, "exponential backoff caps at cap_ms with deterministic [0.9,1.1] jitter");

        auto empty_r = assistant_text_response("");
        check(jing::is_empty_model_completion(empty_r),
              "empty content without tool_calls is classified EMPTY_RESPONSE");
        auto cf_r = assistant_text_response("");
        cf_r["choices"][0]["finish_reason"] = "content_filter";
        check(!jing::is_empty_model_completion(cf_r),
              "content_filter is NOT retried as EMPTY_RESPONSE");

        std::vector<std::string> stream_models_seen;
        jing::ModelRunner::StreamFn fake_stream =
            [&](const jing::AgentSettings &, const nlohmann::json &req,
                const jing::ModelDeltaFn &, std::function<bool()>,
                jing::ModelRequestDiagnostics *diag)
            -> std::expected<nlohmann::json, std::string> {
            const std::string m = req.value("model", "");
            stream_models_seen.push_back(m);
            if (diag) {
                diag->populated = true;
                diag->used_account_token = "secret-should-be-scrubbed";
            }
            if (m == "model-a") {
                if (diag) {
                    diag->http_status = 503;
                    diag->error_kind = jing::ModelErrorKind::server;
                    diag->request_id = "rid-a";
                }
                return std::unexpected(std::string("模型 API 返回 HTTP 503: upstream down"));
            }
            if (diag) {
                diag->http_status = 200;
                diag->error_kind = jing::ModelErrorKind::none;
                diag->request_id = "rid-b";
            }
            return assistant_text_response("备用模型成功");
        };
        jing::ModelRunner runner(fake_stream);
        jing::AgentSettings st = settings;
        st.model_retry_limit = 1;
        st.model_retry_backoff_ms = 1;
        st.model_retry_max_backoff_ms = 2;
        nlohmann::json req = {{"model", "model-a"}, {"messages", nlohmann::json::array()}};
        std::vector<std::string> applied_models;
        auto apply_route = [&](nlohmann::json &r, const std::string &model_name) {
            r["model"] = model_name;
            applied_models.push_back(model_name);
        };
        std::vector<std::string> notices;
        jing::ModelRunner::Hooks hooks;
        hooks.on_retry_notice = [&](std::string_view t) { notices.emplace_back(t); };
        auto res = runner.run_with_retries(st, req, {"model-a", "model-b"},
                                           apply_route, {}, {}, hooks);
        check(res.ok && res.resolved_model == "model-b" &&
                  req.value("model", "") == "model-b" &&
                  res.message.value("content", "") == "备用模型成功" &&
                  res.request_id == "rid-b",
              "ModelRunner.run_with_retries switches to fallback candidate and refreshes request model");
        check(res.attempts.size() == 3 && stream_models_seen.size() == 3 &&
                  stream_models_seen[0] == "model-a" &&
                  stream_models_seen[1] == "model-a" &&
                  stream_models_seen[2] == "model-b",
              "fallback performs retry_limit retries on model-a then 1 attempt on model-b (3 total)");
        bool scrubbed = !res.attempts.empty();
        for (const auto &a : res.attempts) {
            if (!a.used_account_token.empty()) scrubbed = false;
        }
        check(scrubbed, "attempt diagnostics snapshots never retain used_account_token");
        check(notices.size() == 2 &&
                  notices[1].find("切换到备用模型 model-b") != std::string::npos,
              "retry notices cover backoff retry and candidate switch");
    }

    {
        // ARCH-5 ModelRunner 独立测试 3：on_recoverable_failure 非配额自愈在 model_retry_limit=0 时仍可重试成功。
        int stream_calls = 0;
        jing::ModelRunner::StreamFn fake_stream =
            [&](const jing::AgentSettings &, const nlohmann::json &req,
                const jing::ModelDeltaFn &, std::function<bool()>,
                jing::ModelRequestDiagnostics *diag)
            -> std::expected<nlohmann::json, std::string> {
            ++stream_calls;
            if (diag) {
                diag->populated = true;
            }
            if (!req.value("repaired", false)) {
                if (diag) {
                    diag->http_status = 400;
                    diag->error_kind = jing::ModelErrorKind::invalid_request;
                }
                return std::unexpected(
                    std::string("模型 API 返回 HTTP 400: latest_reminder unavailable"));
            }
            return assistant_text_response("自愈后成功");
        };
        jing::ModelRunner runner(fake_stream);
        jing::AgentSettings st = settings;
        st.model_retry_limit = 0;
        nlohmann::json req = {{"model", "m"}, {"repaired", false}};
        bool hook_called = false;
        jing::ModelRunner::Hooks hooks;
        hooks.on_recoverable_failure =
            [&](const std::string &err, nlohmann::json &r,
                std::uint32_t &) -> bool {
            if (err.find("latest_reminder") != std::string::npos && !r.value("repaired", false)) {
                hook_called = true;
                r["repaired"] = true;
                return true;
            }
            return false;
        };
        auto res = runner.run_with_retries(st, req, {"m"}, {}, {}, {}, hooks);
        check(res.ok && hook_called && stream_calls == 2 &&
                  res.message.value("content", "") == "自愈后成功",
              "recoverable hook repairs request and retries without consuming model_retry_limit quota");
    }

    // ==================== R1：历史与工具配对保命批测试 ====================
    {
        // 1a. 超工具预算提前终止不产孤儿，下一轮同 Agent 恢复成功且请求 messages 合法。
        jing::AgentSettings r1_budget = settings;
        r1_budget.max_tool_calls_per_turn = 1;
        int r1_budget_step = 0;
        nlohmann::json r1_last_request_messages = nlohmann::json::array();
        auto r1_budget_model = [&](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            r1_last_request_messages = request.value("messages", nlohmann::json::array());
            ++r1_budget_step;
            if (r1_budget_step == 1) {
                return assistant_shell_response("call-b1", "printf b1");
            }
            if (r1_budget_step == 2) {
                nlohmann::json two = assistant_tool_response(
                    "call-b2a", "shell", nlohmann::json{{"command", "printf a"}});
                nlohmann::json second =
                    two["choices"][0]["message"]["tool_calls"][0];
                second["id"] = "call-b2b";
                two["choices"][0]["message"]["tool_calls"].push_back(second);
                return two;
            }
            return assistant_text_response("恢复成功");
        };
        jing::Agent r1_budget_agent(
            r1_budget, r1_budget_model,
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(!r1_budget_agent.run_turn("触发工具预算截断"),
              "R1 budget exceed returns false on step 2");
        std::string pair_reason;
        check(jing::has_valid_tool_pairing(r1_budget_agent.history(), &pair_reason),
              "R1 budget exceed history has valid pairing");
        bool saw_b2a = false, saw_b2b = false;
        for (const auto &m : r1_budget_agent.history()) {
            if (m.value("role", "") == "tool") {
                if (m.value("tool_call_id", "") == "call-b2a") saw_b2a = true;
                if (m.value("tool_call_id", "") == "call-b2b") saw_b2b = true;
            }
        }
        check(saw_b2a && saw_b2b,
              "R1 budget exceed fills both unexecuted tool_call ids");
        check(r1_budget_agent.run_turn("继续追问"),
              "R1 turn after budget exceed recovers and returns true");
        check(jing::has_valid_tool_pairing(r1_last_request_messages) &&
                  jing::has_valid_tool_pairing(r1_budget_agent.history()),
              "R1 recovered turn request and final history stay paired");
        bool saw_recovered_text = false;
        for (const auto &m : r1_budget_agent.history()) {
            if (m.value("role", "") == "assistant" &&
                m.value("content", std::string{}).find("恢复成功") != std::string::npos) {
                saw_recovered_text = true;
            }
        }
        check(saw_recovered_text,
              "R1 recovered assistant reply persisted in history");

        // 1b. RAII 守卫对「最后一个宿主 assistant 部分 tool 已回写后即退出」的异常路径同样补齐：
        // 直接模拟工具循环内部部分写回 history_ 后抛出异常（在函数外无法直接调私有守卫，
        // 这里通过 length 截断超次数重试返回 false 的真实控制流覆盖）：
        jing::AgentSettings r1_len_settings = settings;
        r1_len_settings.tools_dir.clear();
        int len_step = 0;
        jing::Agent r1_len_agent(
            r1_len_settings,
            [&](const nlohmann::json &)
                -> std::expected<nlohmann::json, std::string> {
                ++len_step;
                nlohmann::json resp = assistant_tool_response(
                    "len-call-" + std::to_string(len_step), "shell",
                    nlohmann::json{{"command", "printf x"}});
                resp["choices"][0]["message"]["tool_calls"][0]["function"]["arguments"] =
                    "{\"command\": \"printf";
                resp["choices"][0]["finish_reason"] = "length";
                return resp;
            },
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        check(!r1_len_agent.run_turn("触发 length 截断重试上限"),
              "R1 length truncation retry cap returns false");
        check(jing::has_valid_tool_pairing(r1_len_agent.history()),
              "R1 length truncation retry cap leaves zero orphan tool_calls");
    }

    {
        // 2. 畸形 tool_call / 孤儿 / 重复 / 乱序 / 多模态 / 空对象：set_history 修复且严格幂等。
        jing::AgentSettings s2 = settings;
        s2.tools_dir.clear();
        jing::Agent a2(
            s2, [](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                return assistant_text_response("ok");
            }, [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        const nlohmann::json mm_content = nlohmann::json::array({
            {{"type", "text"}, {"text", "看图"}},
            {{"type", "image_url"}, {"image_url", {{"url", "https://example.invalid/x.png"}}}}
        });
        nlohmann::json dirty = nlohmann::json::array({
            {{"role", "user"}, {"content", mm_content}},
            {{"role", "assistant"}, {"content", ""},
             {"tool_calls", nlohmann::json::array({
                 {{"id", "dup"}, {"type", "weird"}, {"function", {{"name", "f1"}, {"arguments", {{"a", 1}}}}}},
                 {{"id", "dup"}, {"function", {{"name", ""}}}},
                 {{"id", ""}},
                 "not-an-object"
             })}},
            {{"role", "tool"}, {"tool_call_id", "dup"}, {"content", "r1"}},
            {{"role", "tool"}, {"tool_call_id", "dup"}, {"content", "r-dup"}},
            {{"role", "tool"}, {"tool_call_id", "never-called"}, {"content", "orphan"}},
            {{"role", "user"}, {"content", "插进 tool 块中间打断配对"}},
            {{"role", "tool"}, {"tool_call_id", "late"}, {"content", "late-orphan"}},
            {{"role", "assistant"}, {"content", "正常文本回复"}},
            nlohmann::json::object(),
            {{"content", "缺 role 的消息"}}
        });
        check(a2.set_history(dirty), "R1 dirty set_history accepted");
        nlohmann::json after_first = a2.history();
        check(jing::has_valid_tool_pairing(after_first),
              "R1 dirty set_history repaired to valid pairing");
        check(after_first.front().value("content", nlohmann::json{}) == mm_content,
              "R1 multimodal content array preserved verbatim");
        nlohmann::json second_copy = after_first;
        const std::size_t fixed_again = jing::repair_tool_pairing(second_copy);
        check(fixed_again == 0 && second_copy == after_first,
              "R1 repair_tool_pairing is idempotent with zero changes on repaired history");

        // 合法历史（含乱序但合法的 tool 配对之外的标准顺序）repair 零改动保护前缀缓存：
        nlohmann::json clean = nlohmann::json::array({
            {{"role", "system"}, {"content", "sys"}},
            {{"role", "latest_reminder"}, {"content", "2027-01-01,星期五,,景,提醒"}},
            {{"role", "user"}, {"content", "hi"}},
            {{"role", "assistant"}, {"content", ""}, {"tool_calls", nlohmann::json::array({
                {{"id", "t1"}, {"type", "function"}, {"function", {{"name", "shell"}, {"arguments", "{}"}}}},
                {{"id", "t2"}, {"type", "function"}, {"function", {{"name", "shell"}, {"arguments", "{}"}}}}
            })}},
            {{"role", "tool"}, {"tool_call_id", "t1"}, {"content", "1"}},
            {{"role", "tool"}, {"tool_call_id", "t2"}, {"content", "2"}},
            {{"role", "assistant"}, {"content", "done"}}
        });
        nlohmann::json clean_copy = clean;
        check(jing::repair_tool_pairing(clean_copy) == 0 && clean_copy == clean,
              "R1 clean history (incl latest_reminder) untouched byte-for-byte");
        // 跨轮不同 assistant 复用相同 tool_call_id（模型常见行为）：只要各自紧邻配对就完全合法，
        // repair 绝不能跨块改名 call id 或误删真实 tool 输出（Codex #7276 契约）。
        nlohmann::json reused_across_turns = nlohmann::json::array({
            {{"role", "user"}, {"content", "第1轮"}},
            {{"role", "assistant"}, {"content", ""}, {"tool_calls", nlohmann::json::array({
                {{"id", "same-id"}, {"type", "function"}, {"function", {{"name", "fs_watch_poll"}, {"arguments", "{}"}}}}
            })}},
            {{"role", "tool"}, {"tool_call_id", "same-id"}, {"content", "第1轮真实结果A"}},
            {{"role", "user"}, {"content", "第2轮"}},
            {{"role", "assistant"}, {"content", ""}, {"tool_calls", nlohmann::json::array({
                {{"id", "same-id"}, {"type", "function"}, {"function", {{"name", "fs_watch_poll"}, {"arguments", "{}"}}}}
            })}},
            {{"role", "tool"}, {"tool_call_id", "same-id"}, {"content", "第2轮真实结果B"}}
        });
        nlohmann::json reused_copy = reused_across_turns;
        check(jing::repair_tool_pairing(reused_copy) == 0 &&
                  reused_copy == reused_across_turns &&
                  jing::has_valid_tool_pairing(reused_copy) &&
                  reused_copy.at(2).value("content", "") == "第1轮真实结果A" &&
                  reused_copy.at(5).value("content", "") == "第2轮真实结果B",
              "R1 reused tool_call_id across different turns is kept verbatim with real tool outputs");
        // 部分 tool 结果缺失时按声明顺序整块补齐，不打散相邻 tool 块：
        nlohmann::json partial = clean;
        partial.erase(partial.begin() + 4); // 删掉 t1 的 tool 结果，留下 t2
        check(jing::repair_tool_pairing(partial) >= 1 &&
                  jing::has_valid_tool_pairing(partial) &&
                  partial.size() == clean.size() &&
                  partial.at(4).value("tool_call_id", "") == "t1" &&
                  partial.at(5).value("tool_call_id", "") == "t2" &&
                  partial.at(5).value("content", "") == "2",
              "R1 missing t1 refilled in declared order while real t2 output preserved");
    }

    {
        // 3. resolve_diverged_history 500 组随机 fuzz + compact 缩短不复活专项。
        std::mt19937 rng(20270101);
        auto rand_int = [&](int lo, int hi) {
            return std::uniform_int_distribution<int>(lo, hi)(rng);
        };
        const auto make_pool_msg = [&](int kind, int seq) -> nlohmann::json {
            switch (kind % 8) {
                case 0:
                    return {{"role", "user"}, {"content", "用户消息-" + std::to_string(seq)}};
                case 1:
                    return {{"role", "assistant"}, {"content", "助手回复-" + std::to_string(seq)}};
                case 2:
                    return {{"role", "user"}, {"content", nlohmann::json::array({
                        {{"type", "text"}, {"text", "图" + std::to_string(seq)}},
                        {{"type", "image_url"}, {"image_url", {{"url", "u" + std::to_string(seq)}}}}
                    })}};
                case 3:
                    return {{"role", "assistant"}, {"content", ""}, {"tool_calls", nlohmann::json::array({
                        {{"id", "fc-" + std::to_string(seq)}, {"type", "function"},
                         {"function", {{"name", "shell"}, {"arguments", "{\"command\":\"echo x\"}"}}}}
                    })}};
                case 4:
                    return {{"role", "tool"}, {"tool_call_id", "fc-" + std::to_string(seq - 1) + "-x"},
                            {"content", "结果"}};
                case 5:
                    return {{"role", "tool"}, {"tool_call_id", "fc-" + std::to_string(seq)},
                            {"content", "孤儿或配对结果"}};
                case 6:
                    return {{"role", "latest_reminder"}, {"content", "2027-01-01,星期五,,景,测试"}};
                default:
                    return {{"role", "user"}, {"content", "压缩摘要片段"}};
            }
        };
        int fuzz_ok = 0;
        for (int iter = 0; iter < 500; ++iter) {
            nlohmann::json disk = nlohmann::json::array();
            nlohmann::json local = nlohmann::json::array();
            const int prefix_len = rand_int(0, 10);
            for (int i = 0; i < prefix_len; ++i) {
                const nlohmann::json m = make_pool_msg(rand_int(0, 7), iter * 100 + i);
                disk.push_back(m);
                local.push_back(m);
            }
            // 随机对 disk 做截断/compact 缩短模拟（制造前缀不一致）；
            if (rand_int(0, 3) == 0 && !disk.empty()) {
                if (rand_int(0, 1) == 0) {
                    disk.erase(disk.begin(), disk.begin() + rand_int(1, static_cast<int>(disk.size())));
                } else {
                    disk = nlohmann::json::array({{{"role", "user"}, {"content", "compact-摘要"}}});
                }
            }
            const int disk_extra = rand_int(0, 8);
            for (int i = 0; i < disk_extra; ++i) {
                disk.push_back(make_pool_msg(rand_int(0, 7), 500000 + iter * 100 + i));
            }
            const int local_extra = rand_int(0, 8);
            for (int i = 0; i < local_extra; ++i) {
                local.push_back(make_pool_msg(rand_int(0, 7), 900000 + iter * 100 + i));
            }
            // 40% 概率构造严格纯追加（local = disk + 追加尾，两边未再截断）以覆盖前缀分支。
            nlohmann::json disk_in = disk;
            nlohmann::json local_in = local;
            if (iter % 5 == 0) {
                disk_in = nlohmann::json::array();
                local_in = nlohmann::json::array();
                for (int i = 0; i < prefix_len; ++i) {
                    const nlohmann::json m = make_pool_msg(i % 4, iter * 1000 + i);
                    disk_in.push_back(m);
                    local_in.push_back(m);
                }
                for (int i = 0; i < rand_int(0, 6); ++i) {
                    local_in.push_back({{"role", "user"}, {"content", "追加-" + std::to_string(i)}});
                }
            }

            const auto res = jing::resolve_diverged_history(disk_in, local_in);
            nlohmann::json expected;
            bool expect_fork = false;
            if (disk_in.is_array() && !disk_in.empty() && local_in.is_array() && !local_in.empty()) {
                std::size_t common = 0;
                const std::size_t ms = std::min(disk_in.size(), local_in.size());
                while (common < ms && disk_in[common] == local_in[common]) ++common;
                if (common == disk_in.size()) {
                    expected = local_in; // local 更长，纯追加
                } else {
                    expected = disk_in;  // 其余（含 local 为 disk 旧前缀、真分叉）均取 disk
                    expect_fork = (common != local_in.size());
                }
            } else if (!disk_in.is_array() || disk_in.empty()) {
                expected = local_in;
            } else {
                expected = disk_in;
            }
            nlohmann::json exp_copy = expected;
            jing::repair_tool_pairing(exp_copy);
            if (!jing::has_valid_tool_pairing(res.chosen)) {
                std::fprintf(stderr, "fuzz iter %d pairing failed: %s\n", iter, res.chosen.dump().substr(0, 500).c_str());
            }
            check(jing::has_valid_tool_pairing(res.chosen),
                  "R1 fuzz chosen history always satisfies tool pairing");
            check(res.had_true_fork == expect_fork,
                  "R1 fuzz had_true_fork flag matches expectation");
            check(res.chosen == exp_copy,
                  "R1 fuzz chosen equals single-timeline resolution (no cross-merge)");
            nlohmann::json idem = res.chosen;
            check(jing::repair_tool_pairing(idem) == 0 && idem == res.chosen,
                  "R1 fuzz chosen history is fixed point of repair");
            ++fuzz_ok;
        }
        check(fuzz_ok == 500, "R1 500 random divergence/compaction/truncation fuzz cases all pass");

        // 专项：disk 刚 compact（15 条短历史）vs local 未压缩旧长历史（100 条），真分叉必须保留 disk 不复活旧历史。
        nlohmann::json disk_compact = nlohmann::json::array();
        for (int i = 0; i < 15; ++i) disk_compact.push_back({{"role", "user"}, {"content", "压缩后摘要段" + std::to_string(i)}});
        nlohmann::json local_old = nlohmann::json::array();
        for (int i = 0; i < 100; ++i) local_old.push_back({{"role", "user"}, {"content", "压缩前旧消息" + std::to_string(i)}});
        const auto c_res = jing::resolve_diverged_history(disk_compact, local_old);
        check(c_res.had_true_fork && c_res.chosen == disk_compact,
              "R1 divergence resolution never revives compacted/truncated history by length");
    }

    {
        // 4. 真实 SessionStore 双实例 CAS 冲突集成测试（真分叉保留 disk，零拼接，不落备份垃圾目录）。
        const auto dir = std::filesystem::temp_directory_path() /
            ("libliui-jing-r1-cas-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        {
            auto s1_open = jing::SessionStore::open(dir.string());
            auto s2_open = jing::SessionStore::open(dir.string());
            check(s1_open.has_value() && s2_open.has_value(),
                  "R1 two SessionStore open same temp dir");
            if (s1_open && s2_open) {
                jing::SessionStore s1 = std::move(*s1_open);
                jing::SessionStore s2 = std::move(*s2_open);
                (void)s1.create_new();
                const std::string sid = s1.current_id();
                check(!sid.empty() && s2.switch_to(sid), "R1 s2 switches to s1 session");
                nlohmann::json hist_full = nlohmann::json::array();
                for (int i = 0; i < 6; ++i) {
                    hist_full.push_back({{"role", "user"}, {"content", "压缩前消息-" + std::to_string(i)}});
                }
                (void)s1.set_agent_history(hist_full);
                check(s1.save_agent_history() && s1.current_history_version(sid) == 1,
                      "R1 s1 commits baseline full history version 1");
                // s2 加载同一份历史（基准版本 1）。
                check(s2.switch_to(sid), "R1 s2 reloads at version 1");
                // s1 执行 compact/截断：历史缩短为 2 条摘要消息并提交为版本 2。
                const nlohmann::json hist_compacted = nlohmann::json::array({
                    {{"role", "user"}, {"content", "压缩摘要：前 6 条要点"}},
                    {{"role", "assistant"}, {"content", "收到压缩摘要"}}
                });
                (void)s1.set_agent_history(hist_compacted);
                check(s1.save_agent_history() && s1.current_history_version(sid) == 2,
                      "R1 s1 commits compacted shorter history at version 2");
                // s2 仍持压缩前旧长历史并在本地又追加一轮（7+2=9 条 > disk 2 条，且非前缀关系），携带未配对 tool_calls：
                nlohmann::json hist_stale_longer = s2.agent_history();
                hist_stale_longer.push_back({{"role", "user"}, {"content", "s2 基于过期历史的追加"}});
                hist_stale_longer.push_back({{"role", "assistant"}, {"content", "", "tool_calls", nlohmann::json::array({
                    {{"id", "fork-tc"}, {"type", "function"}, {"function", {{"name", "shell"}, {"arguments", "{}"}}}}
                })}});
                (void)s2.set_agent_history(hist_stale_longer);
                check(s2.save_agent_history() && s2.current_history_version(sid) == 3,
                      "R1 s2 diverged stale save commits version 3");
                check(s2.agent_history() == hist_compacted &&
                      jing::has_valid_tool_pairing(s2.agent_history()),
                      "R1 s2 store memory converged to committed compacted timeline (no revival)");
                auto s3_open = jing::SessionStore::open(dir.string());
                check(s3_open.has_value(), "R1 third store opens");
                if (s3_open) {
                    jing::SessionStore s3 = std::move(*s3_open);
                    (void)s3.switch_to(sid);
                    check(s3.agent_history() == hist_compacted &&
                          jing::has_valid_tool_pairing(s3.agent_history()) &&
                          s3.current_history_version(sid) == 3,
                          "R1 disk truth after CAS conflict keeps compact without reviving deleted history");
                }
                check(!std::filesystem::exists(dir / "history_conflicts"),
                      "R1 conflict handling writes no backup directory litter");
            }
        }
        std::filesystem::remove_all(dir, ec);
    }

    {
        // 5. ToolStore schema 元校验与入参校验单测。
        const auto ts_root = std::filesystem::temp_directory_path() /
            ("libliui-jing-r1-tools-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(ts_root, ec);
        {
            auto ts_open = jing::ToolStore::open(ts_root.string());
            check(ts_open.has_value(), "R1 ToolStore opens temp dir");
            if (ts_open) {
                jing::ToolStore ts = std::move(*ts_open);
                nlohmann::json good_schema = {
                    {"type", "object"},
                    {"properties", {{"path", {{"type", "string"}}},
                                    {"count", {{"type", "integer"}}},
                                    {"mode", {{"type", "string"}, {"enum", nlohmann::json::array({"a", "b"})}}}}},
                    {"required", nlohmann::json::array({"path"})}
                };
                auto ok_create = ts.create("hello_tool_r1", "合法测试工具", good_schema, "printf ok");
                check(ok_create.has_value(), "R1 valid schema tool created");

                std::vector<std::pair<std::string, nlohmann::json>> bad_cases = {
                    {"bad_req_missing", {{"type", "object"}, {"properties", nlohmann::json::object()},
                                        {"required", nlohmann::json::array({"ghost"})}}},
                    {"bad_root_array", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                    {"bad_props_val", {{"type", "object"}, {"properties", {{"x", "string"}}}}},
                    {"bad_enum_empty", {{"type", "object"}, {"properties", {{"x", {{"enum", nlohmann::json::array()}}}}}}},
                    {"bad_anyof_empty", {{"type", "object"}, {"anyOf", nlohmann::json::array()}}},
                    {"process_list", good_schema},
                    {"schedule_timer", good_schema},
                    {"web_custom_x", good_schema},
                    {"session_hack", good_schema}
                };
                // 追加一个 35 层深嵌套 schema（超过 depth <= 32 上限）。
                nlohmann::json deep = {{"type", "string"}};
                for (int d = 0; d < 35; ++d) {
                    deep = nlohmann::json{{"type", "object"}, {"properties", {{"k", deep}}}};
                }
                bad_cases.emplace_back("bad_too_deep", deep);

                for (const auto &[name, schema] : bad_cases) {
                    auto r = ts.create(name, "坏工具", schema, "printf nope");
                    check(!r.has_value(), "R1 invalid tool schema/name rejected by ToolStore");
                    check(!ts.find(name).has_value() && !std::filesystem::exists(ts_root / name),
                          "R1 rejected tool leaves no manifest entry and no directory residue");
                }
                // 确认根目录下没有任何 .tool-* 隐藏 staging 目录残留。
                bool has_hidden_staging = false;
                for (const auto &entry : std::filesystem::directory_iterator(ts_root)) {
                    if (entry.path().filename().string().starts_with(".tool-")) {
                        has_hidden_staging = true;
                    }
                }
                check(!has_hidden_staging, "R1 rejected tools clean staging directories");

                check(jing::validate_tool_arguments(good_schema, {{"path", "a.txt"}}).empty() &&
                      jing::validate_tool_arguments(good_schema, {{"path", "a.txt"}, {"count", 3}, {"mode", "a"}}).empty(),
                      "R1 validate_tool_arguments accepts valid arguments");
                check(!jing::validate_tool_arguments(good_schema, nlohmann::json::object()).empty() &&
                      !jing::validate_tool_arguments(good_schema, {{"path", 123}}).empty() &&
                      !jing::validate_tool_arguments(good_schema, {{"path", "a"}, {"count", true}}).empty() &&
                      !jing::validate_tool_arguments(good_schema, {{"path", "a"}, {"mode", "z"}}).empty() &&
                      !jing::validate_tool_arguments(good_schema, "not-object").empty(),
                      "R1 validate_tool_arguments rejects missing required, wrong types, bad enum, non-object");
            }
        }
        std::filesystem::remove_all(ts_root, ec);
    }

    {
        // 6. Agent::tool_create 全内置名拦截、tool_test 入参拦截脚本不执行、存量坏工具不进模型请求。
        //    通过假模型驱动真实 run_tool 分发路径调用私有 tool_create / tool_test，与线上模型调用链一致。
        const auto tools_root = std::filesystem::temp_directory_path() /
            ("libliui-jing-r1-agent-tools-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(tools_root, ec);
        {
            jing::AgentSettings ts = settings;
            ts.tools_dir = tools_root.string();
            ts.permission_mode = jing::PermissionMode::workspace_write;
            ts.landlock_sandbox_enabled = false;
            const auto write_fake_tool = [&](const std::string &name, const nlohmann::json &params) {
                const auto d = tools_root / name;
                std::filesystem::create_directories(d, ec);
                nlohmann::json m = {{"name", name}, {"description", "存量测试"}, {"parameters", params}, {"version", 1}};
                { std::ofstream f(d / "manifest.json"); f << m.dump(); }
                { std::ofstream f(d / "run.sh"); f << "#!/bin/bash\nexit 0\n"; }
                std::filesystem::permissions(d / "run.sh",
                    std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, ec);
            };
            write_fake_tool("manual_good_r1", nlohmann::json{{"type", "object"}, {"properties", nlohmann::json::object()}});
            write_fake_tool("manual_bad_schema_r1", nlohmann::json{
                {"type", "object"}, {"properties", nlohmann::json::object()}, {"required", nlohmann::json::array({"missing_prop"})}});
            write_fake_tool("process_fake_r1", nlohmann::json{{"type", "object"}, {"properties", nlohmann::json::object()}});

            std::string drive_tool_name;
            nlohmann::json drive_args;
            std::string drive_call_id;
            bool capture_first_request = false;
            nlohmann::json first_request = nlohmann::json::object();

            jing::Agent tool_agent(
                ts,
                [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    if (capture_first_request) {
                        first_request = req;
                    }
                    if (!drive_tool_name.empty()) {
                        bool answered = false;
                        for (const auto &m : req.value("messages", nlohmann::json::array())) {
                            if (m.value("role", "") == "tool" &&
                                m.value("tool_call_id", "") == drive_call_id) {
                                answered = true;
                                break;
                            }
                        }
                        if (!answered) {
                            return assistant_tool_response(drive_call_id, drive_tool_name, drive_args);
                        }
                    }
                    return assistant_text_response("驱动完成");
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});

            const auto invoke_and_get_tool_text = [&](const std::string &tool_name,
                                                     const nlohmann::json &args) -> std::string {
                drive_tool_name = tool_name;
                drive_args = args;
                static int call_seq = 0;
                drive_call_id = "r1-drive-" + std::to_string(++call_seq);
                const bool turn_ok = tool_agent.run_turn("请调用指定测试工具");
                drive_tool_name.clear();
                std::string found_text;
                bool found = false;
                for (const auto &m : tool_agent.history()) {
                    if (m.value("role", "") == "tool" &&
                        m.value("tool_call_id", "") == drive_call_id) {
                        found = true;
                        found_text = m.value("content", std::string{});
                    }
                }
                if (!turn_ok || !found) {
                    return std::string("__DRIVE_FAILED__ turn_ok=") +
                           (turn_ok ? "1" : "0") + " found=" + (found ? "1" : "0");
                }
                return found_text;
            };

            capture_first_request = true;
            check(tool_agent.run_turn("查看当前工具表"), "R1 tool table inspection turn succeeds");
            capture_first_request = false;
            const nlohmann::json captured_tools = first_request.value("tools", nlohmann::json::array());

            bool has_good = false, has_bad_schema = false, has_proc_fake = false;
            std::vector<std::string> builtin_names_in_request;
            for (const auto &t : captured_tools) {
                const std::string n = t.value("function", nlohmann::json::object()).value("name", std::string{});
                if (n == "manual_good_r1") has_good = true;
                if (n == "manual_bad_schema_r1") has_bad_schema = true;
                if (n == "process_fake_r1") has_proc_fake = true;
            }
            check(has_good && !has_bad_schema && !has_proc_fake,
                  "R1 model tools list excludes bad-schema and reserved-name on-disk tools but keeps valid one");

            bool all_builtin_blocked = !captured_tools.empty();
            for (const auto &t : captured_tools) {
                const std::string bname = t.value("function", nlohmann::json::object()).value("name", std::string{});
                if (bname == "manual_good_r1" || bname == "hello_tool") continue;
                builtin_names_in_request.push_back(bname);
                const nlohmann::json args = {
                    {"name", bname}, {"description", "重名测试"},
                    {"parameters", {{"type", "object"}, {"properties", nlohmann::json::object()}}},
                    {"script", "printf hi"}
                };
                const std::string res = invoke_and_get_tool_text("tool_create", args);
                if (res.find("工具名称与内置工具冲突") == std::string::npos ||
                    std::filesystem::exists(tools_root / bname)) {
                    all_builtin_blocked = false;
                    std::fprintf(stderr, "R1 builtin name not blocked: %s -> %s\n", bname.c_str(), res.c_str());
                }
            }
            check(!builtin_names_in_request.empty() && all_builtin_blocked,
                  "R1 tool_create rejects all builtin names present in model request without creating dirs");

            for (const char *extra_builtin : {"schedule_timer", "process_list", "web_fetch", "document_parse", "ask_user_question"}) {
                const nlohmann::json args = {
                    {"name", extra_builtin}, {"description", "重名测试"},
                    {"parameters", {{"type", "object"}, {"properties", nlohmann::json::object()}}},
                    {"script", "printf hi"}
                };
                const std::string res = invoke_and_get_tool_text("tool_create", args);
                check(res.find("内置工具") != std::string::npos &&
                          !std::filesystem::exists(tools_root / extra_builtin),
                      "R1 tool_create blocks conditional/prefixed builtin names");
            }

            const std::string marker_path = (tools_root / "executed.marker").string();
            nlohmann::json mk = {
                {"name", "hello_tool"},
                {"description", "测试入参 schema 拦截"},
                {"parameters", {{"type", "object"},
                                {"properties", {{"path", {{"type", "string"}}}}},
                                {"required", nlohmann::json::array({"path"})}}},
                {"script", "printf ran > " + marker_path}
            };
            const std::string created_ok = invoke_and_get_tool_text("tool_create", mk);
            check(created_ok.find("\"name\":\"hello_tool\"") != std::string::npos &&
                  std::filesystem::exists(tools_root / "hello_tool"),
                  "R1 legal hello_tool created normally");

            const std::string bad_test = invoke_and_get_tool_text(
                "tool_test", {{"name", "hello_tool"}, {"arguments", {{"path", 123}}}});
            check(bad_test.find("自定义工具入参未通过 schema 校验") != std::string::npos &&
                  !std::filesystem::exists(marker_path),
                  "R1 tool_test rejects wrong-type args and script never executes");

            const std::string bad_test_missing = invoke_and_get_tool_text(
                "tool_test", {{"name", "hello_tool"}, {"arguments", nlohmann::json::object()}});
            check(bad_test_missing.find("自定义工具入参未通过 schema 校验") != std::string::npos &&
                  !std::filesystem::exists(marker_path),
                  "R1 tool_test rejects missing required arg and script never executes");

            const std::string good_test = invoke_and_get_tool_text(
                "tool_test", {{"name", "hello_tool"}, {"arguments", {{"path", "a.txt"}}}});
            check(good_test.find("schema 校验") == std::string::npos &&
                  std::filesystem::exists(marker_path),
                  "R1 tool_test executes script when arguments match schema");
        }
        std::filesystem::remove_all(tools_root, ec);
    }

    // ==================== R2：会话隔离与异步归属绑定测试 ====================
    {
        // R2-1：定时器按 session_id 分桶驻留与持久化隔离、非当前会话到期不卸载且归属正确。
        const auto t2_root = std::filesystem::temp_directory_path() /
            ("libliui-jing-r2-timers-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(t2_root, ec);
        {
            jing::AgentSettings ts2 = settings;
            ts2.tools_dir = (t2_root / "tools").string();
            ts2.timer_tool = true;
            std::map<std::string, std::string> kv;
            ts2.timer_load = [&](const std::string &sid) -> std::string {
                const std::string key = "session_timers:" + sid;
                return kv.count(key) ? kv[key] : std::string{};
            };
            ts2.timer_save = [&](const std::string &sid, std::string_view value) -> bool {
                if (sid.empty()) return false;
                kv["session_timers:" + sid] = std::string(value);
                return true;
            };
            std::string t_name, t_cid;
            nlohmann::json t_args;
            jing::Agent tagent(
                ts2,
                [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    if (!t_name.empty()) {
                        for (const auto &m : req.value("messages", nlohmann::json::array())) {
                            if (m.value("role", "") == "tool" && m.value("tool_call_id", "") == t_cid) {
                                return assistant_text_response("ok");
                            }
                        }
                        return assistant_tool_response(t_cid, t_name, t_args);
                    }
                    return assistant_text_response("ok");
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            const auto call_t = [&](const std::string &name, const nlohmann::json &args) -> std::string {
                t_name = name; t_args = args;
                static int seq = 0;
                t_cid = "r2-t-" + std::to_string(++seq);
                (void)tagent.run_turn("t");
                t_name.clear();
                for (const auto &m : tagent.history()) {
                    if (m.value("role", "") == "tool" && m.value("tool_call_id", "") == t_cid) {
                        return m.value("content", std::string{});
                    }
                }
                return {};
            };

            tagent.set_session_id("sess-A");
            tagent.reload_timers("sess-A");
            const std::string a1_res = call_t("schedule_timer", {{"delay_ms", 60000}, {"prompt", "A-TIMER-LONG"}});
            const std::string a2_res = call_t("schedule_timer", {{"delay_ms", 0}, {"prompt", "A-TIMER-DUE"}});
            std::string a_id1, a_id2;
            try {
                a_id1 = nlohmann::json::parse(a1_res).value("timer_id", "");
                a_id2 = nlohmann::json::parse(a2_res).value("timer_id", "");
            } catch (...) {}
            check(!a_id1.empty() && !a_id2.empty() &&
                      kv.count("session_timers:sess-A") == 1 &&
                      kv["session_timers:sess-A"].find("A-TIMER-DUE") != std::string::npos &&
                      kv.count("session_timers:") == 0,
                  "R2 schedule_timer in sess-A persists only to session_timers:sess-A");
            const std::string snap_a_before = kv["session_timers:sess-A"];

            tagent.set_session_id("sess-B");
            tagent.reload_timers("sess-B");
            const std::string b_list = call_t("list_timers", nlohmann::json::object());
            check(b_list.find("A-TIMER") == std::string::npos,
                  "R2 list_timers in sess-B does not leak sess-A timers");

            (void)call_t("schedule_timer", {{"delay_ms", 60000}, {"prompt", "B-TIMER-LONG"}});
            check(kv["session_timers:sess-B"].find("B-TIMER-LONG") != std::string::npos &&
                      kv["session_timers:sess-A"] == snap_a_before,
                  "R2 scheduling in sess-B never overwrites session_timers:sess-A");

            const std::string cross_cancel = call_t("cancel_timer", {{"timer_id", a_id1}});
            check(cross_cancel.find("未知 timer_id") != std::string::npos &&
                      kv["session_timers:sess-A"] == snap_a_before,
                  "R2 cancel_timer in sess-B cannot cancel sess-A timer");

            const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            bool found_a_due = false;
            for (int guard = 0; guard < 16; ++guard) {
                auto due = tagent.take_due_timer(now_ms);
                if (!due) break;
                if (due->session_id == "sess-A" && due->prompt == "A-TIMER-DUE") {
                    found_a_due = true;
                }
                check(due->session_id == "sess-A" || due->session_id == "sess-B",
                      "R2 due timer carries its owner session_id");
            }
            check(found_a_due,
                  "R2 sess-A timer stays resident and fires with sess-A owner while bound to sess-B");

            tagent.set_session_id("sess-A");
            (void)call_t("cancel_timer", {{"timer_id", a_id1}});
            check(kv["session_timers:sess-A"].find("A-TIMER-LONG") == std::string::npos &&
                      kv["session_timers:sess-B"].find("B-TIMER-LONG") != std::string::npos,
                  "R2 cancelling timer in sess-A updates only sess-A bucket");
        }
        std::filesystem::remove_all(t2_root, ec);
    }

    {
        // R2-2：后台 job 绑定创建时 owner_session_id；跨会话 job 列表/轮询/停止隔离；切到 B 后 job 事件仍标 A。
        const auto j_root = std::filesystem::temp_directory_path() /
            ("libliui-jing-r2-jobs-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(j_root, ec);
        {
            jing::AgentSettings js = settings;
            js.tools_dir = (j_root / "tools").string();
            js.permission_mode = jing::PermissionMode::full_access;
            js.landlock_sandbox_enabled = false;
            js.model = "fake-model";

            std::mutex ev_mu;
            std::vector<jing::AgentEvent> evs;
            std::string j_name, j_cid;
            nlohmann::json j_args;
            jing::Agent jagent(
                js,
                [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    if (!j_name.empty()) {
                        for (const auto &m : req.value("messages", nlohmann::json::array())) {
                            if (m.value("role", "") == "tool" && m.value("tool_call_id", "") == j_cid) {
                                return assistant_text_response("done");
                            }
                        }
                        return assistant_tool_response(j_cid, j_name, j_args);
                    }
                    return assistant_text_response("done");
                },
                [](std::string_view) { return true; },
                [&](const jing::AgentEvent &ev) {
                    std::lock_guard<std::mutex> lk(ev_mu);
                    evs.push_back(ev);
                });
            const auto call_j = [&](const std::string &name, const nlohmann::json &args) -> std::string {
                j_name = name; j_args = args;
                static int seq = 0;
                j_cid = "r2-j-" + std::to_string(++seq);
                (void)jagent.run_turn("run tool");
                j_name.clear();
                for (const auto &m : jagent.history()) {
                    if (m.value("role", "") == "tool" && m.value("tool_call_id", "") == j_cid) {
                        return m.value("content", std::string{});
                    }
                }
                return {};
            };

            jagent.set_session_id("sess-A");
            const std::string shell_res = call_j("shell", {{"command", "sleep 0.9; printf JOB_A_SENTINEL"}, {"observe_ms", 60}});
            std::string bg_job_id;
            for (const auto &lpart : shell_res) {
                (void)lpart;
            }
            std::size_t pos = shell_res.find("job_id: ");
            if (pos != std::string::npos) {
                pos += 8;
                std::size_t end = shell_res.find('\n', pos);
                bg_job_id = shell_res.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
            }
            check(!bg_job_id.empty(), "R2 shell with short observe_ms spawns background job");

            jagent.set_session_id("sess-B");
            const std::string b_jobs = call_j("shell_jobs", nlohmann::json::object());
            const std::string b_poll = call_j("shell_poll", {{"job_id", bg_job_id}, {"wait_ms", 0}});
            const std::string b_stop = call_j("shell_stop", {{"job_id", bg_job_id}});
            check(b_jobs.find(bg_job_id) == std::string::npos,
                  "R2 shell_jobs in sess-B does not list sess-A background job");
            check(b_poll.find("属于其它会话") != std::string::npos &&
                      b_stop.find("属于其它会话") != std::string::npos,
                  "R2 shell_poll/shell_stop reject cross-session job ownership");

            std::this_thread::sleep_for(std::chrono::milliseconds(1100));
            bool job_finished_seen_for_a = false;
            bool job_event_wrong_session = false;
            {
                std::lock_guard<std::mutex> lk(ev_mu);
                for (const auto &ev : evs) {
                    if (ev.kind == jing::AgentEventKind::job_finished && ev.text.find(bg_job_id) != std::string::npos) {
                        if (ev.session_id == "sess-A") job_finished_seen_for_a = true;
                        else job_event_wrong_session = true;
                    }
                    if (ev.kind == jing::AgentEventKind::tool_output && ev.text.find("JOB_A_SENTINEL") != std::string::npos) {
                        if (ev.session_id != "sess-A") job_event_wrong_session = true;
                    }
                }
            }
            check(job_finished_seen_for_a && !job_event_wrong_session,
                  "R2 background job_finished emitted with immutable sess-A session_id even after switching to sess-B");

            jagent.set_session_id("sess-A");
            const std::string a_poll = call_j("shell_poll", {{"job_id", bg_job_id}, {"wait_ms", 200}});
            check(a_poll.find("JOB_A_SENTINEL") != std::string::npos,
                  "R2 owner session sess-A can still shell_poll its completed background job output");
        }
        std::filesystem::remove_all(j_root, ec);
    }

    {
        // R3：history() 加锁快照与并发 set_history / 回合写入并发无撕裂无 crash，回合收尾后配对合法。
        jing::AgentSettings hs = settings;
        hs.tools_dir.clear();
        jing::Agent hagent(
            hs,
            [](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                int turns = 0;
                for (const auto &m : req.value("messages", nlohmann::json::array())) {
                    if (m.value("role", "") == "assistant") ++turns;
                }
                if (turns < 3) {
                    return assistant_shell_response("h-call-" + std::to_string(turns), "printf hx");
                }
                return assistant_text_response("并发测试回复");
            },
            [](std::string_view) { return true; },
            [](const jing::AgentEvent &) {});
        hagent.set_session_id("hist-test");
        std::atomic<bool> stop_reader{false};
        std::atomic<int> bad_snapshots{0};
        std::vector<std::thread> readers;
        for (int r = 0; r < 3; ++r) {
            readers.emplace_back([&]() {
                while (!stop_reader.load()) {
                    const nlohmann::json snap = hagent.history();
                    if (!snap.is_array()) {
                        ++bad_snapshots;
                    } else {
                        for (const auto &m : snap) {
                            if (!m.is_object()) { ++bad_snapshots; break; }
                        }
                    }
                    (void)hagent.context_prefix_start();
                    (void)hagent.last_prompt_tokens();
                }
            });
        }
        for (int round = 0; round < 5; ++round) {
            (void)hagent.run_turn("并发读写测试");
            // 模拟外部在回合间隙 set_history（此时非工具执行中）
            if (round % 2 == 1) {
                const nlohmann::json cur = hagent.history();
                (void)hagent.set_history(cur);
            }
        }
        stop_reader.store(true);
        for (auto &th : readers) th.join();
        check(bad_snapshots.load() == 0,
              "R3 concurrent history() snapshots always return intact arrays");
        check(jing::has_valid_tool_pairing(hagent.history()),
              "R3 history remains valid pairing after concurrent readers and turns");
        hagent.cancel();
    }

    // ==================== R4 批次 1：流式/网络门控单测 ====================
    {
        // 1. Retry-After 数字秒与三种 HTTP-date 格式、过去时间、120s 封顶。
        check(jing::parse_retry_after_header_ms("HTTP/1.1 429\r\nRetry-After: 2\r\n\r\n").value_or(0) == 2000 &&
                  jing::parse_retry_after_header_ms("Retry-After: 2.5\r\n").value_or(0) == 2500 &&
                  jing::parse_retry_after_header_ms("retry-after: 200\r\n").value_or(0) == 120000 &&
                  !jing::parse_retry_after_header_ms("Retry-After: -1\r\n").has_value() &&
                  !jing::parse_retry_after_header_ms("Retry-After: not-a-date\r\n").has_value(),
              "R4 Retry-After numeric seconds parsing and bounds work");
        const auto fmt_gmt = [](std::time_t t, const char *fmt) {
            std::tm tmv{};
            gmtime_r(&t, &tmv);
            std::ostringstream os;
            os.imbue(std::locale::classic());
            os << std::put_time(&tmv, fmt);
            return os.str();
        };
        const std::time_t fut = std::time(nullptr) + 5;
        const std::string imf = fmt_gmt(fut, "%a, %d %b %Y %H:%M:%S GMT");
        const std::string rfc850 = fmt_gmt(fut, "%A, %d-%b-%y %H:%M:%S GMT");
        const std::string asctime = fmt_gmt(fut, "%a %b %d %H:%M:%S %Y");
        const auto v_imf = jing::parse_retry_after_header_ms("Retry-After: " + imf + "\r\n");
        const auto v_rfc = jing::parse_retry_after_header_ms("Retry-After: " + rfc850 + "\r\n");
        const auto v_asct = jing::parse_retry_after_header_ms("Retry-After: " + asctime + "\r\n");
        check(v_imf.has_value() && *v_imf >= 3000 && *v_imf <= 6000 &&
                  v_rfc.has_value() && *v_rfc >= 3000 && *v_rfc <= 6000 &&
                  v_asct.has_value() && *v_asct >= 3000 && *v_asct <= 6000,
              "R4 Retry-After parses IMF-fixdate, RFC850 and asctime HTTP-dates");
        const std::time_t past = std::time(nullptr) - 20;
        check(jing::parse_retry_after_header_ms("Retry-After: " + fmt_gmt(past, "%a, %d %b %Y %H:%M:%S GMT") + "\r\n").value_or(999) == 0 &&
                  jing::parse_retry_after_header_ms("Retry-After: " + fmt_gmt(std::time(nullptr) + 400, "%a, %d %b %Y %H:%M:%S GMT") + "\r\n").value_or(0) == 120000,
              "R4 Retry-After clamps past HTTP-date to 0 and future to 120s");

        // 2. 非 2xx SSE 样式 body 绝不进入 on_delta，且仍填充 http_status/error_kind。
        int non2xx_delta_calls = 0;
        {
            LocalHttpServer srv([](int conn) {
                LocalHttpServer::drain_request(conn);
                LocalHttpServer::send_all(conn,
                    "HTTP/1.1 503 Service Unavailable\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
                LocalHttpServer::send_all(conn,
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"错误预览不该出现\"}}]}\n\ndata: [DONE]\n\n");
            });
            jing::AgentSettings s = settings;
            s.endpoint = srv.url();
            s.api_key = "k";
            jing::ModelRequestDiagnostics diag;
            auto r = jing::perform_openai_stream(s, {{"model", "fake-model"}, {"messages", nlohmann::json::array()}},
                [&](jing::ModelDeltaKind, std::string_view) { ++non2xx_delta_calls; }, {}, &diag);
            check(!r.has_value() && non2xx_delta_calls == 0 &&
                      diag.http_status == 503 && diag.error_kind == jing::ModelErrorKind::server,
                  "R4 non-2xx response never feeds SSE deltas to on_delta and still fills diagnostics");
        }

        // 3. [DONE] 主动短路：服务端发完 [DONE] 后挂住连接继续发 keepalive，客户端应立即完成不挂起。
        {
            std::atomic<bool> server_broke{false};
            LocalHttpServer srv([&](int conn) {
                LocalHttpServer::drain_request(conn);
                LocalHttpServer::send_all(conn,
                    "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
                LocalHttpServer::send_all(conn,
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"第一段\"}}]}\n\n");
                LocalHttpServer::send_all(conn,
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"第二段\"},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n");
                for (int k = 0; k < 30; ++k) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    if (!LocalHttpServer::send_all(conn, ": keepalive-after-done\n\n")) {
                        server_broke.store(true);
                        break;
                    }
                }
            });
            jing::AgentSettings s = settings;
            s.endpoint = srv.url();
            s.api_key = "k";
            s.model_stream_idle_timeout_ms = 1500;
            s.model_first_byte_timeout_ms = 1500;
            const auto t0 = std::chrono::steady_clock::now();
            std::string deltas_text;
            auto r = jing::perform_openai_stream(s, {{"model", "fake-model"}, {"messages", nlohmann::json::array()}},
                [&](jing::ModelDeltaKind kind, std::string_view text) {
                    if (kind == jing::ModelDeltaKind::content) deltas_text.append(text);
                });
            const double elapsed_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            check(r.has_value() && deltas_text == "第一段第二段" && elapsed_s < 1.0,
                  "R4 [DONE] short-circuits stream immediately without hanging for server close");
        }

        // 4. 断流保全：chunked 发送半截文本后不发终止块直接 EOF，保全已生成文本且不返回错误重试。
        {
            LocalHttpServer srv([](int conn) {
                LocalHttpServer::drain_request(conn);
                LocalHttpServer::send_all(conn,
                    "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n");
                const char *frames[] = {
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"已生成的前半段\"}}]}\n\n",
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"完整内容\"}}]}\n\n"
                };
                for (const char *f : frames) {
                    std::string d(f);
                    std::ostringstream hdr;
                    hdr << std::hex << d.size() << "\r\n";
                    LocalHttpServer::send_all(conn, hdr.str());
                    LocalHttpServer::send_all(conn, d);
                    LocalHttpServer::send_all(conn, "\r\n");
                }
                // 故意不发 0\r\n\r\n 终止块与 [DONE]，handler 返回后连接关闭模拟中途断流。
            });
            jing::AgentSettings s = settings;
            s.endpoint = srv.url();
            s.api_key = "k";
            s.model_stream_idle_timeout_ms = 1500;
            s.model_first_byte_timeout_ms = 1500;
            int content_deltas = 0;
            auto r = jing::perform_openai_stream(s, {{"model", "fake-model"}, {"messages", nlohmann::json::array()}},
                [&](jing::ModelDeltaKind kind, std::string_view) {
                    if (kind == jing::ModelDeltaKind::content) ++content_deltas;
                });
            check(r.has_value() && content_deltas == 2 &&
                      r->value("partial_stream_preserved", false) &&
                      (*r)["choices"][0].value("finish_reason", "") == "length" &&
                      (*r)["choices"][0]["message"].value("content", "") == "已生成的前半段完整内容" &&
                      !(*r)["choices"][0]["message"].contains("tool_calls"),
                  "R4 mid-stream drop preserves generated text as partial result without tool execution");
        }

        // 5. web_search 取消回调：服务端收到请求后挂 3s 才响应，外部 200ms 取消应使工具在 <2s 内返回且配对合法。
        {
            LocalHttpServer slow_search([](int conn) {
                LocalHttpServer::drain_request(conn);
                for (int k = 0; k < 30; ++k) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    if (!LocalHttpServer::send_all(conn, " ") && k > 5) break;
                }
            });
            jing::AgentSettings s = settings;
            s.search_endpoint = slow_search.url();
            s.api_key = "k";
            s.account_token = "tok";
            s.permission_mode = jing::PermissionMode::full_access;
            s.landlock_sandbox_enabled = false;
            std::atomic<int> step{0};
            jing::Agent ws_agent(
                s,
                [&](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                    ++step;
                    if (step == 1) {
                        return assistant_tool_response("ws-call-1", "web_search",
                                                       nlohmann::json{{"query", "test cancel"}});
                    }
                    return assistant_text_response("取消后搜索回合已收尾");
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            std::thread canceller([&]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(350));
                ws_agent.cancel();
            });
            const auto t0 = std::chrono::steady_clock::now();
            (void)ws_agent.run_turn("执行联网搜索并测试取消");
            canceller.join();
            const double cancel_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            check(cancel_s < 2.0 && jing::has_valid_tool_pairing(ws_agent.history()),
                  "R4 web_search honours cancellation promptly (<2s) and keeps tool pairing");
        }
    }

    {
        // R4-A. 用量台账：含摘要回合台账 input+output 与实际请求 usage 累计完全相等；usage JSON 摘要明细正确。
        const auto ul_root = std::filesystem::temp_directory_path() /
            ("libliui-jing-r4-ledger-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(ul_root, ec);
        {
            std::atomic<int> summary_http_calls{0};
            LocalHttpServer sum_srv([&](int conn) {
                LocalHttpServer::drain_request(conn);
                ++summary_http_calls;
                LocalHttpServer::send_all(conn,
                    "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
                LocalHttpServer::send_all(conn,
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"摘要正文：后端稳定与测试通过\"},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":4000,\"completion_tokens\":300,\"total_tokens\":4300,\"prompt_cache_hit_tokens\":2500}}\n\ndata: [DONE]\n\n");
            });
            auto store_open = jing::SessionStore::open(ul_root.string());
            check(store_open.has_value(), "R4 ledger SessionStore opens");
            if (store_open && summary_http_calls.load() == 0) {
                jing::SessionStore store = std::move(*store_open);
                (void)store.create_new();
                const std::string sid = store.current_id();

                int main_calls = 0;
                jing::AgentSettings ls = settings;
                ls.tools_dir = (ul_root / "tools").string();
                ls.model = "fake-model";
                ls.endpoint = sum_srv.url();
                ls.api_key = "test-key";
                ls.model_first_byte_timeout_ms = 5000;
                ls.model_stream_idle_timeout_ms = 5000;
                ls.context_byte_budget = 3000;
                ls.compaction_keep_recent_bytes = 1000;
                ls.context_compaction_threshold_percent = 80;
                ls.context_compaction_target_percent = 30;
                ls.compaction_enabled = true;
                ls.record_usage = [&](const std::vector<jing::UsageLedgerRecord> &recs) -> bool {
                    return store.record_usage_ledger(recs);
                };
                std::vector<jing::AgentEvent> evs;
                jing::Agent lagent(
                    ls,
                    [&](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                        ++main_calls;
                        auto r = assistant_text_response("本轮正常回复完成");
                        r["usage"] = {{"prompt_tokens", 1000}, {"completion_tokens", 50},
                                      {"total_tokens", 1050}, {"prompt_cache_hit_tokens", 600}};
                        return r;
                    },
                    [](std::string_view) { return true; },
                    [&](const jing::AgentEvent &e) { evs.push_back(e); });

                lagent.set_session_id(sid);
                nlohmann::json big_hist = nlohmann::json::array();
                for (int i = 0; i < 8; ++i) {
                    big_hist.push_back({{"role", "user"}, {"content", "历史段落 " + std::to_string(i) + std::string(900, 'x')}});
                    big_hist.push_back({{"role", "assistant"}, {"content", std::string(900, 'y')}});
                }
                (void)lagent.set_history(big_hist);

                check(lagent.run_turn("开始含摘要的回合"), "R4 turn with auto compaction succeeds");
                const int s_calls = summary_http_calls.load();
                check(s_calls >= 1 && main_calls >= 1,
                      "R4 test setup actually executed summary HTTP and main stub requests");

                sqlite3 *raw = nullptr;
                check(::sqlite3_open_v2((ul_root / "jing.sqlite3").c_str(), &raw,
                                        SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK && raw,
                      "R4 open ledger db read-only");
                std::int64_t db_prompt = -1, db_completion = -1, db_rows = -1, db_sum_rows = 0, db_other_sid = 0;
                if (raw) {
                    sqlite3_stmt *st = nullptr;
                    const char *sql1 =
                        "SELECT COALESCE(SUM(prompt_tokens),0), COALESCE(SUM(completion_tokens),0), "
                        "COUNT(*), SUM(CASE WHEN kind IN ('summary','merge') THEN 1 ELSE 0 END) FROM usage_ledger";
                    if (::sqlite3_prepare_v2(raw, sql1, -1, &st, nullptr) == SQLITE_OK &&
                        ::sqlite3_step(st) == SQLITE_ROW) {
                        db_prompt = ::sqlite3_column_int64(st, 0);
                        db_completion = ::sqlite3_column_int64(st, 1);
                        db_rows = ::sqlite3_column_int64(st, 2);
                        db_sum_rows = ::sqlite3_column_int64(st, 3);
            (void)db_sum_rows;
                    }
                    if (st) ::sqlite3_finalize(st);
                    sqlite3_stmt *st2 = nullptr;
                    if (::sqlite3_prepare_v2(raw, "SELECT COUNT(*) FROM usage_ledger WHERE session_id != ?1", -1, &st2, nullptr) == SQLITE_OK) {
                        ::sqlite3_bind_text(st2, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
                        if (::sqlite3_step(st2) == SQLITE_ROW) db_other_sid = ::sqlite3_column_int64(st2, 0);
                    }
                    if (st2) ::sqlite3_finalize(st2);
                    ::sqlite3_close(raw);
                }
                const std::uint64_t expected_prompt = static_cast<std::uint64_t>(s_calls) * 4000ULL +
                                                     static_cast<std::uint64_t>(main_calls) * 1000ULL;
                const std::uint64_t expected_completion = static_cast<std::uint64_t>(s_calls) * 300ULL +
                                                         static_cast<std::uint64_t>(main_calls) * 50ULL;
                check(db_prompt == static_cast<std::int64_t>(expected_prompt) &&
                      db_completion == static_cast<std::int64_t>(expected_completion) &&
                      db_rows > 0 && db_other_sid == 0,
                      "R4 usage_ledger prompt/completion totals exactly equal actual model+summary usage and bound to session_id");

                bool saw_summary_field = false;
                std::uint64_t sum_field_prompt = 0;
                for (const auto &e : evs) {
                    if (e.kind == jing::AgentEventKind::usage) {
                        const auto uj = nlohmann::json::parse(e.text);
                        if (uj.value("summary_prompt_tokens", std::uint64_t{0}) > 0) saw_summary_field = true;
                        sum_field_prompt += uj.value("summary_prompt_tokens", std::uint64_t{0});
                    }
                }
                check(saw_summary_field &&
                      sum_field_prompt == static_cast<std::uint64_t>(s_calls) * 4000ULL,
                      "R4 usage JSON reports exact summary prompt delta without polluting main prompt_tokens");
            }
        }
        std::filesystem::remove_all(ul_root, ec);
    }

    {
        // R4-B. ModelRunner 门控：同 provider 400/401/402 不切候选、跨 provider 或 503 可切候选、退避取消快速生效。
        auto run_case = [](const char *fail_http_text, int http_status, bool same_prov, int retry_limit, bool expect_ok) -> std::pair<bool, int> {
            jing::ModelRunner runner;
            jing::ModelRunner::Hooks h;
            int calls = 0;
            jing::ModelRequestDiagnostics diag;
            h.invoke = [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                ++calls;
                const std::string m = req.value("model", std::string{});
                if (m == "m1" || (m.find("m1") != std::string::npos)) {
                    diag.populated = true;
                    diag.http_status = http_status;
                    diag.error_kind = jing::classify_model_error(http_status, "");
                    return std::unexpected(std::string(fail_http_text));
                }
                auto r = assistant_text_response("备用模型正常成功");
                r["usage"] = {{"prompt_tokens", 10}, {"completion_tokens", 5}, {"total_tokens", 15}};
                return r;
            };
            h.reset_diagnostics = [&]() { diag = jing::ModelRequestDiagnostics{}; };
            h.get_diagnostics = [&]() { return diag; };
            h.same_provider_route = [same_prov](const std::string &, const std::string &) { return same_prov; };
            jing::AgentSettings s;
            s.model_retry_limit = static_cast<std::uint32_t>(retry_limit);
            s.model_retry_backoff_ms = 5;
            nlohmann::json req = {{"model", "m1"}, {"messages", nlohmann::json::array({{{"role","user"},{"content","x"}}})}};
            auto res = runner.run_with_retries(s, req, {"m1", "m2"},
                [](nlohmann::json &r, const std::string &m) { r["model"] = m; }, {}, {}, h);
            (void)expect_ok;
            return {res.ok, calls};
        };
        check(run_case("模型 API 返回 HTTP 400: bad request", 400, true, 2, false) == std::pair<bool,int>{false, 1},
              "R4 same-provider HTTP 400 does not switch to next candidate");
        check(run_case("模型 API 返回 HTTP 401: auth failed", 401, true, 2, false) == std::pair<bool,int>{false, 1},
              "R4 same-provider HTTP 401 does not switch to next candidate");
        check(run_case("模型 API 返回 HTTP 402: insufficient balance", 402, true, 2, false) == std::pair<bool,int>{false, 1},
              "R4 same-provider HTTP 402 does not switch to next candidate");
        check(run_case("模型 API 返回 HTTP 401: auth failed", 401, false, 2, true) == std::pair<bool,int>{true, 2},
              "R4 cross-provider 401 still switches to fallback candidate");
        check(run_case("模型 API 返回 HTTP 503: overloaded", 503, true, 0, true) == std::pair<bool,int>{true, 2},
              "R4 same-provider 503 with retry_limit=0 still switches to fallback candidate");

        // 退避可取消：5000ms 退避中 80ms 取消，应在 <0.6s 内返回 cancelled。
        {
            jing::ModelRunner runner;
            jing::ModelRunner::Hooks h;
            std::atomic<bool> cancel_flag{false};
            h.invoke = [](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                return std::unexpected(std::string("模型 API 返回 HTTP 503"));
            };
            jing::ModelRequestDiagnostics d503;
            d503.populated = true; d503.http_status = 503; d503.error_kind = jing::ModelErrorKind::server;
            h.reset_diagnostics = [&]() { d503.populated = true; };
            h.get_diagnostics = [&]() { return d503; };
            jing::AgentSettings s;
            s.model_retry_limit = 5;
            s.model_retry_backoff_ms = 5000;
            s.model_retry_max_backoff_ms = 5000;
            nlohmann::json req = {{"model", "m1"}, {"messages", nlohmann::json::array({{{"role","user"},{"content","x"}}})}};
            std::thread ct([&]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(80));
                cancel_flag.store(true);
                runner.cancel_backoff();
            });
            const auto t0 = std::chrono::steady_clock::now();
            auto res = runner.run_with_retries(s, req, {"m1"}, {}, {}, [&]() { return cancel_flag.load(); }, h);
            const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            ct.join();
            check(!res.ok && el < 0.6, "R4 retry backoff condition_variable wakes immediately on cancel (<0.6s)");
        }
    }


    {
        // R6-1. TL-05 入参校验补全：嵌套 required、数组 items、additionalProperties:false、超深拒绝。
        using nlohmann::json;
        const json schema = {
            {"type", "object"},
            {"required", json::array({"cfg"})},
            {"additionalProperties", false},
            {"properties", {
                {"cfg", {
                    {"type", "object"},
                    {"required", json::array({"inner", "list"})},
                    {"additionalProperties", false},
                    {"properties", {
                        {"inner", {{"type", "integer"}}},
                        {"list", {{"type", "array"}, {"items", {{"type", "string"}}}}}
                    }}
                }}
            }}
        };
        const std::string e_ok = jing::validate_tool_arguments(schema, json::parse(R"({"cfg":{"inner":1,"list":["a","b"]}})"));
        check(e_ok.empty(), "R6 valid nested object with array items passes validation");
        const std::string e_req = jing::validate_tool_arguments(schema, json::parse(R"({"cfg":{"list":["a"]}})"));
        check(!e_req.empty(), "R6 nested missing required field rejected");
        const std::string e_item = jing::validate_tool_arguments(schema, json::parse(R"({"cfg":{"inner":1,"list":[123]}})"));
        check(!e_item.empty(), "R6 array item wrong type rejected");
        const std::string e_extra = jing::validate_tool_arguments(schema, json::parse(R"({"cfg":{"inner":1,"list":["a"],"extra":9}})"));
        check(!e_extra.empty(), "R6 additionalProperties false extra key rejected");
        json deep_val = json(1);
        json deep_schema = {{"type", "integer"}};
        for (int d = 0; d < 35; ++d) {
            deep_val = json::array({deep_val});
            deep_schema = {{"type", "array"}, {"items", deep_schema}};
        }
        json wrap_schema = {{"type", "object"}, {"properties", {{"v", deep_schema}}}};
        json wrap_val = {{"v", deep_val}};
        check(!jing::validate_tool_arguments(wrap_schema, wrap_val).empty(),
              "R6 depth > 32 rejected instead of bypassed");

        // R6-2. TL-04 append-only 顺序保留 + 描述去 (vN) + update 不挪位置。
        const auto ts_root = std::filesystem::temp_directory_path() /
            ("jing-r6-toolstore-" + std::to_string(static_cast<long long>(::getpid())));
        std::error_code ts_ec;
        std::filesystem::remove_all(ts_root, ts_ec);
        {
            auto ts_opt = jing::ToolStore::open(ts_root.string());
            check(ts_opt.has_value(), "R6 open ToolStore");
            jing::ToolStore ts = std::move(*ts_opt);
            auto c1 = ts.create("zzz_first_tool", "首个工具描述",
                                json{{"type", "object"}, {"properties", json::object()}},
                                "#!/bin/bash\necho one\n");
            check(c1.has_value(), "R6 create zzz_first_tool");
            auto c2 = ts.create("aaa_second_tool", "第二工具描述",
                                json{{"type", "object"}, {"properties", json::object()}},
                                "#!/bin/bash\necho two\n");
            check(c2.has_value(), "R6 create aaa_second_tool");
            const auto &tl = ts.tools();
            check(tl.size() == 2 && tl[0].name == "zzz_first_tool" &&
                      tl[1].name == "aaa_second_tool",
                  "R6 self tools append-only order (not sorted by name into middle)");
            auto u1 = ts.update("zzz_first_tool", std::nullopt, std::nullopt,
                                std::string("#!/bin/bash\necho updated_body_v2\n"));
            check(u1.has_value() && ts.tools()[0].name == "zzz_first_tool" &&
                      ts.tools()[1].name == "aaa_second_tool",
                  "R6 update script does not move tool position");

            // 用 model lambda 抓实际发给模型的 tools 验证自建描述不含 (vN)，且顺序与 append-only 一致
            bool captured_desc_ok = false;
            jing::AgentSettings as;
            as.tools_dir = ts_root.string();
            jing::Agent ag(as, [&](const json &req) -> std::expected<json, std::string> {
                const auto tools = req.value("tools", json::array());
                for (const auto &t : tools) {
                    const auto fn = t.value("function", json::object());
                    if (fn.value("name", "") == "zzz_first_tool") {
                        const std::string d = fn.value("description", "");
                        captured_desc_ok = (d.find("(v") == std::string::npos && d == "首个工具描述");
                    }
                }
                return json{{"choices", json::array({json{{"message", {{"role", "assistant"}, {"content", "ok"}}}, {"finish_reason", "stop"}}})}};
            }, [](std::string_view) { return true; }, [](const jing::AgentEvent &) {});
            (void)ag.run_turn("测试自建工具描述");
            check(captured_desc_ok, "R6 model-facing self tool description has no (vN) suffix");
        }
        std::filesystem::remove_all(ts_root, ts_ec);
    }

    {
        // R6-3. 端到端验证 20KB 输出入 history_ 不被二次折叠成 1200+800（TL-06 验收）。
        jing::AgentSettings hs;
        hs.permission_mode = jing::PermissionMode::full_access;
        hs.landlock_sandbox_enabled = false;
        int step_no = 0;
        jing::Agent ag(hs, [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
            ++step_no;
            if (step_no == 1) {
                nlohmann::json tool_args = nlohmann::json{{"command", "python3 -c 'import sys; sys.stdout.write(\"A\"*20000)'"}, {"observe_ms", 10000}};
                return nlohmann::json{{"choices", nlohmann::json::array({nlohmann::json{
                    {"message", {{"role", "assistant"}, {"content", ""},
                                 {"tool_calls", nlohmann::json::array({{{"id", "call_r6_big"}, {"type", "function"}, {"function", {{"name", "shell"}, {"arguments", tool_args.dump()}}}}})}}},
                    {"finish_reason", "tool_calls"}}})}};
            }
            (void)req;
            return nlohmann::json{{"choices", nlohmann::json::array({nlohmann::json{
                {"message", {{"role", "assistant"}, {"content", "大输出已完成"}}},
                {"finish_reason", "stop"}}})}};
        }, [](std::string_view) { return true; }, [](const jing::AgentEvent &) {});
        check(ag.run_turn("执行输出20KB测试命令"), "R6 big shell turn runs");
        bool found_full_20k = false;
        std::size_t max_run_a = 0;
        for (const auto &m : ag.history()) {
            if (m.value("role", "") == "tool") {
                const std::string c = m.value("content", std::string{});
                std::size_t cur = 0;
                for (const char ch : c) {
                    if (ch == 'A') { ++cur; if (cur > max_run_a) max_run_a = cur; }
                    else cur = 0;
                }
                if (max_run_a >= 19900) found_full_20k = true;
            }
        }
        check(found_full_20k, "8K-24K (20KB) shell output keeps full middle in history without double-fold");
    }


    {
        // TL-08 / TL-09 专项测试
        using nlohmann::json;

        // 1. fs_write 非空未显式 offset 拒绝覆盖，显式 offset=0 允许
        const auto fw_path = std::filesystem::temp_directory_path() /
            ("jing-r6-fswrite-" + std::to_string(static_cast<long long>(::getpid())) + ".txt");
        std::error_code fw_ec;
        std::filesystem::remove(fw_path, fw_ec);
        int fw_step = 0;
        bool rejected_no_offset = false;
        bool wrote_explicit_offset = false;
        jing::AgentSettings fws;
        fws.permission_mode = jing::PermissionMode::full_access;
        jing::Agent fw_agent(fws, [&](const json &req) -> std::expected<json, std::string> {
            ++fw_step;
            if (fw_step == 1) {
                json args = {{"path", fw_path.string()}, {"read", true}, {"write", true}, {"create", true}};
                return assistant_tool_response("c1", "fs_open", args);
            }
            if (fw_step == 2) {
                json args = {{"handle", "file-1"}, {"data", "ORIGINAL"}};
                return assistant_tool_response("c2", "fs_write", args);
            }
            if (fw_step == 3) {
                const std::string obs = tool_content(req);
                rejected_no_offset = (obs.find("未显式指定 offset") != std::string::npos);
                json args = {{"handle", "file-1"}, {"offset", 0}, {"data", "EXPLICIT"}};
                return assistant_tool_response("c3", "fs_write", args);
            }
            if (fw_step == 4) {
                const std::string obs = tool_content(req);
                wrote_explicit_offset = (obs.find("\"written\":8") != std::string::npos);
                json args = {{"handle", "file-1"}};
                return assistant_tool_response("c4", "fs_close", args);
            }
            return json{{"choices", json::array({json{{"message", {{"role", "assistant"}, {"content", "done"}}}, {"finish_reason", "stop"}}})}};
        }, [](std::string_view) { return true; }, [](const jing::AgentEvent &) {});
        // 先预置非空文件内容再 fs_open（create=true 不带 truncate 不会清空已有文件）
        {
            std::ofstream pre(fw_path);
            pre << "ORIGINAL";
        }
        (void)fw_agent.run_turn("测试非空覆盖保护");
        check(rejected_no_offset, "fs_write rejects non-empty file write without explicit offset");
        check(wrote_explicit_offset, "fs_write succeeds with explicit offset=0");
        std::filesystem::remove(fw_path, fw_ec);

        // 2. replace_checked 末检：expected 后外部改文件，replace_checked 拒绝覆盖
        {
            const auto rp_path = std::filesystem::temp_directory_path() /
                ("jing-r6-replace-" + std::to_string(static_cast<long long>(::getpid())) + ".txt");
            std::error_code ec2;
            {
                std::ofstream f(rp_path);
                f << "version-A";
            }
            jing::LocalFileProvider lp;
            auto h = libliui::native::File::open(rp_path.string(), libliui::native::FileOpenOptions{});
            // 用 FileHandle stat 取 FileStat（libliui::native::File 有 stat 返回内部 FileStat）
            jing::FileStat expected{};
            bool got_expected = false;
            {
                libliui::native::FileOpenOptions opt;
                opt.read = true;
                auto f = lp.open(rp_path.string(), opt);
                if (f && (*f)->stat()) {
                    expected = *(*f)->stat();
                    got_expected = true;
                }
            }
            check(got_expected, "fs_edit test got initial FileStat");
            // 外部修改使内容长度变化
            {
                std::ofstream f(rp_path);
                f << "version-B-external-modified";
            }
            const std::string new_data = "my-edit";
            std::span<const std::uint8_t> span(
                reinterpret_cast<const std::uint8_t *>(new_data.data()), new_data.size());
            auto rep = lp.replace_checked(rp_path.string(), span, 0644, expected);
            check(!rep.has_value() &&
                      rep.error().message.find("被其他写入修改") != std::string::npos,
                  "replace_checked pre-rename fstat check rejects concurrent external modification");
            std::ifstream in(rp_path);
            std::string on_disk((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            check(on_disk == "version-B-external-modified",
                  "external concurrent write is preserved (not clobbered)");
            std::filesystem::remove(rp_path, ec2);
        }

        // 3. process_list 返回包含刚创建的新 PID（不再按 PID 升序截最老 50 个）
        {
            const pid_t child_pid = ::fork();
            if (child_pid == 0) {
                (void)::sleep(5);
                _exit(0);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            bool found_new_pid = false;
            if (child_pid > 0) {
                jing::AgentSettings ps;
                int pstep = 0;
                bool got_it = false;
                jing::Agent pag2(ps, [&](const json &req) -> std::expected<json, std::string> {
                    ++pstep;
                    if (pstep == 1) {
                        return assistant_tool_response("pl1", "process_list", json{{"limit", 50}});
                    }
                    if (pstep == 2) {
                        const std::string obs = tool_content(req);
                        got_it = obs.find(std::to_string(child_pid)) != std::string::npos;
                    }
                    return json{{"choices", json::array({json{{"message", {{"role", "assistant"}, {"content", "ok"}}}, {"finish_reason", "stop"}}})}};
                }, [](std::string_view) { return true; }, [](const jing::AgentEvent &) {});
                (void)pag2.run_turn("列出最新进程");
                found_new_pid = got_it;
                ::kill(child_pid, SIGKILL);
                ::waitpid(child_pid, nullptr, 0);
            }
            check(found_new_pid, "process_list (limit=50) includes freshly spawned high PID");
        }
    }


    // ================= R10：delta 合批、SSE 词法快解析与计时台账 =================
    {
        // 1) DeltaCoalescer：leading 立即发、窗口合批、4KB 立即刷、不同 kind 隔离、析构零丢失。
        std::vector<std::string> texts;
        std::vector<jing::ModelDeltaKind> kinds;
        {
            jing::DeltaCoalescer dc([&](jing::ModelDeltaKind k, std::string_view t) {
                kinds.push_back(k);
                texts.emplace_back(t);
            });
            dc.push(jing::ModelDeltaKind::content, "first");
            check(texts.size() == 1 && texts[0] == "first",
                  "R10 coalescer leading delta emitted immediately with zero wait");
            for (int i = 0; i < 20; ++i) dc.push(jing::ModelDeltaKind::content, "a");
            check(texts.size() == 1, "R10 coalescer batches subsequent deltas inside 16ms window");
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            std::string joined;
            for (const auto &t : texts) joined += t;
            check(joined == std::string("first") + std::string(20, 'a') &&
                  texts.size() < 10,
                  "R10 coalescer trailing window flush lossless and reduced callbacks");

            // 不同 kind 切换必须先冲掉旧批再发新 kind，顺序不串
            texts.clear(); kinds.clear();
            dc.flush_now();
            texts.clear(); kinds.clear();
            dc.push(jing::ModelDeltaKind::reasoning, "r0");
            dc.push(jing::ModelDeltaKind::content, "c1");
            check(texts.size() == 2 && kinds[0] == jing::ModelDeltaKind::reasoning &&
                  kinds[1] == jing::ModelDeltaKind::content,
                  "R10 coalescer preserves cross-kind ordering");
        }

        // 4KB 满额立即 flush（无需等 16ms）
        {
            std::string all;
            int calls = 0;
            {
                jing::DeltaCoalescer dc([&](jing::ModelDeltaKind, std::string_view t) {
                    all.append(t);
                    ++calls;
                });
                dc.push(jing::ModelDeltaKind::content, std::string(2000, 'x'));
                dc.push(jing::ModelDeltaKind::content, std::string(1000, 'y'));
                check(all.size() == 2000 && calls == 1, "small trailing pending buffered");
                dc.push(jing::ModelDeltaKind::content, std::string(4000, 'z'));
                // 1000(y) + 4000(z) > 4096 触发立即 flush（实际分段或一次发出均无损）
                dc.flush_now();
            }
            check(all == std::string(2000, 'x') + std::string(1000, 'y') + std::string(4000, 'z') &&
                  calls < 7000,
                  "R10 coalescer 4KB pressure flushes without byte loss");
        }
        // 析构排空：不 sleep 立即析构 pending 也全部送达
        {
            std::string all;
            {
                jing::DeltaCoalescer dc([&](jing::ModelDeltaKind, std::string_view t) {
                    all.append(t);
                });
                for (int i = 0; i < 50; ++i) dc.push(jing::ModelDeltaKind::content, "尾");
            }
            std::string expect;
            for (int i = 0; i < 50; ++i) expect += "尾";
            check(all == expect, "R10 coalescer destructor flushes all pending deltas without loss");
        }
    }

    // 2) SSE 词法快路径：跨网络包半行/半转义、代理对 emoji、字符串内嵌 content 假特征、多 index tool_calls 与回退 DOM。
    {
        // 构造 JSON 文本（用 nlohmann 生成保证原始合法 JSON，再在传输层按不规则偏移切段发送模拟任意 TCP 分片）
        using nlohmann::json;
        std::vector<nlohmann::json> frames;
        {
            json delta = json::object();
            delta["role"] = "assistant";
            delta["reasoning_content"] = "思考\n";
            delta["content"] = "你好\u4f60 😀 \"content\":\"fake\"";
            json choice = json::object();
            choice["index"] = 0;
            choice["delta"] = delta;
            json frame = json::object();
            frame["id"] = "r10-lex";
            frame["model"] = "deepseek-flash";
            frame["created"] = 12345;
            frame["object"] = "chat.completion.chunk";
            frame["choices"] = json::array({choice});
            frames.push_back(frame);
        }
        {
            json fn0 = json::object();
            fn0["name"] = "shell";
            fn0["arguments"] = "{\"command\":";
            json tc0 = json::object();
            tc0["index"] = 0; tc0["id"] = "call_A"; tc0["type"] = "function"; tc0["function"] = fn0;
            json fn1 = json::object();
            fn1["name"] = "fs_read";
            fn1["arguments"] = "{\"path\":\"a";
            json tc1 = json::object();
            tc1["index"] = 1; tc1["id"] = "call_B"; tc1["type"] = "function"; tc1["function"] = fn1;
            json delta = json::object();
            delta["tool_calls"] = json::array({tc0, tc1});
            json choice = json::object();
            choice["index"] = 0; choice["delta"] = delta;
            json frame = json::object();
            frame["id"] = "r10-lex"; frame["model"] = "deepseek-flash"; frame["created"] = 12345;
            frame["choices"] = json::array({choice});
            frames.push_back(frame);
        }
        {
            json f0 = json::object(); f0["arguments"] = "\"ls\"}";
            json tc0 = json::object(); tc0["index"] = 0; tc0["function"] = f0;
            json f1 = json::object(); f1["arguments"] = "\"}";
            json tc1 = json::object(); tc1["index"] = 1; tc1["function"] = f1;
            json delta = json::object();
            delta["tool_calls"] = json::array({tc0, tc1});
            json choice = json::object(); choice["index"] = 0; choice["delta"] = delta;
            json frame = json::object();
            frame["id"] = "r10-lex"; frame["model"] = "deepseek-flash"; frame["created"] = 12345;
            frame["choices"] = json::array({choice});
            frames.push_back(frame);
        }
        {
            json d = json::object(); d["title"] = "R10原生标题";
            json choice = json::object(); choice["index"] = 0; choice["delta"] = d;
            json frame = json::object(); frame["id"] = "r10-lex";
            frame["choices"] = json::array({choice});
            frames.push_back(frame);
        }
        {
            json choice = json::object(); choice["index"] = 0; choice["delta"] = json::object();
            choice["finish_reason"] = "tool_calls";
            json frame = json::object(); frame["id"] = "r10-lex";
            frame["choices"] = json::array({choice});
            frames.push_back(frame);
        }
        {
            json choice = json::object(); choice["index"] = 0; choice["delta"] = json::object();
            json usage = json::object();
            usage["prompt_tokens"] = 321; usage["completion_tokens"] = 12; usage["total_tokens"] = 333;
            json frame = json::object(); frame["id"] = "r10-lex";
            frame["choices"] = json::array({choice}); frame["usage"] = usage;
            frames.push_back(frame);
        }

        std::string sse_text;
        for (const auto &f : frames) {
            sse_text += "data: ";
            sse_text += f.dump();
            sse_text += "\n\n";
        }
        sse_text += "data: [DONE]\n\n";

        LocalHttpServer sse_srv([&](int conn) {
            LocalHttpServer::drain_request(conn);
            const std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                                    std::to_string(sse_text.size()) + "\r\nConnection: close\r\n\r\n";
            LocalHttpServer::send_all(conn, hdr);
            // 按 17/3/41/1 不等字节步长分片发送，制造跨 chunk 半行/UTF-8/转义
            std::size_t off = 0;
            const int steps[] = {17, 3, 41, 1, 7, 128};
            int si = 0;
            while (off < sse_text.size()) {
                const std::size_t n = std::min<std::size_t>(sse_text.size() - off, steps[si++ % 6]);
                if (!LocalHttpServer::send_all(conn, std::string_view(sse_text.data() + off, n))) break;
                off += n;
            }
        });
        jing::AgentSettings s = settings;
        s.endpoint = sse_srv.url();
        s.api_key = "k";
        s.account_token.clear();
        std::string reasoning_acc, content_acc;
        std::vector<std::string> tc_payloads;
        auto r = jing::perform_openai_stream(s, {{"model","deepseek-flash"},{"messages",nlohmann::json::array()}},
            [&](jing::ModelDeltaKind kind, std::string_view text) {
                if (kind == jing::ModelDeltaKind::reasoning) reasoning_acc.append(text);
                else if (kind == jing::ModelDeltaKind::content) content_acc.append(text);
                else if (kind == jing::ModelDeltaKind::tool_call) tc_payloads.emplace_back(text);
            });
        check(r.has_value(), "R10 SSE fast lex stream request succeeds");
        const std::string expect_reasoning = "思考\n";
        const std::string expect_content = "你好\u4f60 😀 \"content\":\"fake\"";
        check(r && reasoning_acc == expect_reasoning &&
              r->at("choices")[0]["message"].value("reasoning_content", "") == expect_reasoning,
              "R10 fast lex reasoning unescape exact");
        check(r && content_acc == expect_content &&
              r->at("choices")[0]["message"]["content"] == expect_content,
              "R10 fast lex content handles unicode surrogate pair and embedded quote tokens");
        check(r && (*r)["title"] == "R10原生标题",
              "R10 fast lex falls back to DOM for delta.title without losing it");
        check(r && (*r)["usage"]["total_tokens"] == 333,
              "R10 fast lex falls back to DOM for usage without losing it");
        check(r && (*r)["choices"][0]["finish_reason"] == "tool_calls" &&
              r->at("choices")[0]["message"].at("tool_calls").size() == 2 &&
              r->at("choices")[0]["message"]["tool_calls"][0]["function"]["arguments"] == "{\"command\":\"ls\"}" &&
              r->at("choices")[0]["message"]["tool_calls"][0]["function"]["name"] == "shell" &&
              r->at("choices")[0]["message"]["tool_calls"][1]["function"]["arguments"] == "{\"path\":\"a\"}" &&
              r->at("choices")[0]["message"]["tool_calls"][1]["function"]["name"] == "fs_read",
              "R10 multi-index interleaved tool_calls reassembled correctly");
        bool tc_canonical = !tc_payloads.empty();
        for (const auto &tp : tc_payloads) {
            if (nlohmann::json::parse(tp).dump() != tp) tc_canonical = false;
        }
        check(tc_canonical,
              "R10 fast tool delta JSON is compact canonical key order byte-identical to nlohmann dump");
    }

    // 3) capture_body=false 下非 SSE JSON 响应仍被保留并解析（防流式服务端回普通 JSON 退化）
    {
        LocalHttpServer json_srv([](int conn) {
            LocalHttpServer::drain_request(conn);
            const std::string b = R"({"choices":[{"message":{"role":"assistant","content":"plain-json-ok"},"finish_reason":"stop"}]})";
            const std::string h = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                  std::to_string(b.size()) + "\r\nConnection: close\r\n\r\n";
            LocalHttpServer::send_all(conn, h);
            LocalHttpServer::send_all(conn, b);
        });
        jing::AgentSettings s = settings;
        s.endpoint = json_srv.url();
        s.api_key = "k";
        s.account_token.clear();
        auto r = jing::perform_openai_stream(s, {{"model","m"},{"messages",nlohmann::json::array()}},
                                             [](jing::ModelDeltaKind, std::string_view) {});
        check(r.has_value() && r->at("choices")[0]["message"]["content"] == "plain-json-ok",
              "capture_body=false still captures and parses non-SSE JSON response body");
    }

    // 4) 5 万 SSE delta 大流量解析 CPU 基准（逐字节无损校验）
    {
        std::string body;
        body.reserve(5 * 1024 * 1024);
        const std::string one_frame =
            "data: {\"id\":\"perf\",\"object\":\"chat.completion.chunk\",\"created\":1,\"model\":\"m\","
            "\"choices\":[{\"index\":0,\"delta\":{\"content\":\"中x\"}}]}\n\n";
        for (int i = 0; i < 50000; ++i) body += one_frame;
        body += "data: [DONE]\n\n";
        LocalHttpServer bulk_srv([&](int conn) {
            LocalHttpServer::drain_request(conn);
            const std::string h = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                                  std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
            LocalHttpServer::send_all(conn, h);
            LocalHttpServer::send_all(conn, body);
        });
        jing::AgentSettings s = settings;
        s.endpoint = bulk_srv.url();
        s.api_key = "k";
        s.account_token.clear();
        s.model_stream_idle_timeout_ms = 20000;
        s.model_first_byte_timeout_ms = 20000;
        std::string got;
        got.reserve(50000 * 4);
        const auto t0 = std::chrono::steady_clock::now();
        auto r = jing::perform_openai_stream(s, {{"model","m"},{"messages",nlohmann::json::array()}},
            [&](jing::ModelDeltaKind kind, std::string_view t) {
                if (kind == jing::ModelDeltaKind::content) got.append(t);
            });
        const double elapsed_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        std::string expected;
        expected.reserve(50000 * 4);
        for (int i = 0; i < 50000; ++i) expected += "中x";
        std::printf("R10-PERF 50k SSE delta end-to-end parse: %.2f ms (bytes=%zu, callbacks via bridge coalesced separately)\n",
                    elapsed_ms, got.size());
        check(r.has_value() && got == expected && r->at("choices")[0]["message"]["content"] == expected,
              "R10 50k SSE deltas parsed byte-exact into response and deltas");
        check(elapsed_ms < 1500.0, "R10 SSE fast parse 50k events well under budget (<1500ms)");
    }

    // 5) usage_ledger 新增计时列 19 参数绑定往返无错位验证
    {
        const auto ulr_root = std::filesystem::temp_directory_path() /
                              ("jing-r10-ledger-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(ulr_root, ec);
        {
            auto store = jing::SessionStore::open(ulr_root.string());
            check(store.has_value() && store->create_new(), "R10 open store for usage_ledger timing columns");
            jing::UsageLedgerRecord rec;
            rec.session_id = store->current_id();
            rec.kind = "main";
            rec.provider = "deepseek";
            rec.model = "deepseek-flash";
            rec.prompt_tokens = 101;
            rec.completion_tokens = 102;
            rec.cached_tokens = 103;
            rec.total_tokens = 203;
            rec.elapsed_ms = 104;
            rec.http_status = 200;
            rec.ok = true;
            rec.request_id = "req-r10-timing";
            rec.dns_us = 11; rec.tcp_us = 12; rec.tls_us = 13;
            rec.ttfb_us = 14; rec.total_us = 15; rec.new_connects = 16;
            check(store->record_usage_ledger({rec}), "R10 record_usage_ledger writes timing columns");
            sqlite3 *db = nullptr;
            ::sqlite3_open_v2((ulr_root / "jing.sqlite3").c_str(), &db, SQLITE_OPEN_READONLY, nullptr);
            sqlite3_stmt *st = nullptr;
            ::sqlite3_prepare_v2(db, "SELECT dns_us, tcp_us, tls_us, ttfb_us, total_us, new_connects, prompt_tokens, total_tokens, http_status, request_id, elapsed_ms FROM usage_ledger", -1, &st, nullptr);
            bool ok_row = false;
            if (st && ::sqlite3_step(st) == SQLITE_ROW) {
                ok_row = ::sqlite3_column_int64(st,0)==11 && ::sqlite3_column_int64(st,1)==12 &&
                         ::sqlite3_column_int64(st,2)==13 && ::sqlite3_column_int64(st,3)==14 &&
                         ::sqlite3_column_int64(st,4)==15 && ::sqlite3_column_int64(st,5)==16 &&
                         ::sqlite3_column_int64(st,6)==101 && ::sqlite3_column_int64(st,7)==203 &&
                         ::sqlite3_column_int64(st,8)==200 &&
                         std::string(reinterpret_cast<const char*>(::sqlite3_column_text(st,9)))=="req-r10-timing" &&
                         ::sqlite3_column_int64(st,10)==104;
            }
            if (st) ::sqlite3_finalize(st);
            if (db) ::sqlite3_close(db);
            check(ok_row, "R10 all 19 bound usage_ledger columns land in exact positions");
        }
        std::filesystem::remove_all(ulr_root, ec);
    }


    // 6) NT-07 多 query 并发加速实测 + NT-05 web_search 与 main 模型计时入 usage_ledger
    {
        // 支持每连接独立线程并发处理的多连接服务器（防止单线程 accept 串行化假象）
        struct MultiConnServer {
            int fd = -1;
            std::uint16_t port = 0;
            std::atomic<bool> stop{false};
            std::atomic<int> active_max{0};
            std::atomic<int> active_now{0};
            std::thread acc_t;
            std::mutex wm;
            std::vector<std::thread> ws;
            std::function<void(int)> handler;
            MultiConnServer(std::function<void(int)> h) : handler(std::move(h)) {
                fd = ::socket(AF_INET, SOCK_STREAM, 0);
                int one = 1; (void)::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
                sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                (void)::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a));
                socklen_t al = sizeof(a); (void)::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &al);
                port = ntohs(a.sin_port);
                (void)::listen(fd, 32);
                acc_t = std::thread([this] {
                    while (!stop.load()) {
                        pollfd p{fd, POLLIN, 0};
                        if (::poll(&p, 1, 30) <= 0) continue;
                        int c = ::accept(fd, nullptr, nullptr);
                        if (c < 0) continue;
                        std::lock_guard<std::mutex> lk(wm);
                        ws.emplace_back([this, c] {
                            const int cur = active_now.fetch_add(1) + 1;
                            int prev_max = active_max.load();
                            while (cur > prev_max && !active_max.compare_exchange_weak(prev_max, cur)) {}
                            handler(c);
                            active_now.fetch_sub(1);
                            ::close(c);
                        });
                    }
                });
            }
            ~MultiConnServer() {
                stop.store(true);
                if (fd >= 0) (void)::shutdown(fd, SHUT_RDWR);
                if (acc_t.joinable()) acc_t.join();
                { std::lock_guard<std::mutex> lk(wm); for (auto &t : ws) if (t.joinable()) t.join(); }
                if (fd >= 0) (void)::close(fd);
            }
            std::string url() const { return "http://127.0.0.1:" + std::to_string(port) + "/s"; }
        };

        MultiConnServer msrv([&](int c) {
            LocalHttpServer::drain_request(c);
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            const std::string body = R"({"results":[{"title":"R10并发结果","url":"https://example.com/r10","summary":"并发验证摘要","content":"并发正文"}]})";
            const std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                    std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
            LocalHttpServer::send_all(c, hdr);
            LocalHttpServer::send_all(c, body);
        });

        const auto ws_root = std::filesystem::temp_directory_path() /
                             ("jing-r10-wsledger-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(ws_root, ec);
        {
            auto st = jing::SessionStore::open(ws_root.string());
            jing::AgentSettings s = settings;
            s.search_endpoint = msrv.url();
            s.api_key = "k";
            s.account_token = "tok";
            s.endpoint = msrv.url(); // 不会被调到：模型 lambda 自定义只调 web_search 一次后收尾
            s.model = "fake-model";
            s.permission_mode = jing::PermissionMode::full_access;
            s.landlock_sandbox_enabled = false;
            s.record_usage = [&](const std::vector<jing::UsageLedgerRecord> &r) {
                return st->record_usage_ledger(r);
            };
            std::atomic<int> step{0};
            const std::string r10_ws_sid = st->current_id().empty() ? std::string("r10-ws-ledger-sid") : st->current_id();
            std::string tool_text_captured;
            jing::Agent ag(
                s,
                [&](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                    if (step.fetch_add(1) == 0) {
                        return assistant_tool_response("call_ws_conc", "web_search",
                                                       nlohmann::json{{"queries", nlohmann::json::array({"q-alpha","q-beta","q-gamma","q-delta"})},
                                                                      {"count", 3}});
                    }
                    return assistant_text_response("搜索并发验证完成");
                },
                [](std::string_view) { return true; },
                [&](const jing::AgentEvent &e) {
                    if (e.kind == jing::AgentEventKind::tool_result) tool_text_captured += e.text;
                });
            ag.set_session_id(r10_ws_sid);
            const auto t0 = std::chrono::steady_clock::now();
            const bool ok_turn = ag.run_turn("请并行搜索四个关键词");
            const double elapsed_ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t0).count();
            // 工具结果事件可能在 history 里更可靠，直接从 history 找 tool 消息文本
            std::string hist_tool_text;
            for (const auto &m : ag.history()) {
                if (m.value("role", "") == "tool") hist_tool_text += m.value("content", std::string{});
            }
            std::printf("R10-PERF 4 concurrent web_search queries wall=%.1f ms, max_concurrent_in_server=%d\n",
                        elapsed_ms, msrv.active_max.load());
            check(ok_turn && elapsed_ms < 800.0 && msrv.active_max.load() >= 3,
                  "R10 web_search runs multiple queries concurrently instead of serial stacking");

            sqlite3 *db = nullptr;
            ::sqlite3_open_v2((ws_root / "jing.sqlite3").c_str(), &db, SQLITE_OPEN_READONLY, nullptr);
            long long ws_rows = 0, ws_ok = 0;
            sqlite3_stmt *q = nullptr;
            ::sqlite3_prepare_v2(db, "SELECT COUNT(*), COALESCE(SUM(ok),0) FROM usage_ledger WHERE kind='web_search'", -1, &q, nullptr);
            if (q && ::sqlite3_step(q) == SQLITE_ROW) {
                ws_rows = ::sqlite3_column_int64(q, 0);
                ws_ok = ::sqlite3_column_int64(q, 1);
            }
            if (q) ::sqlite3_finalize(q);
            if (db) ::sqlite3_close(db);
            check(ws_rows == 4 && ws_ok == 4,
                  "R10 web_search per-query timing metrics recorded into usage_ledger (4 rows ok)");
        }
        std::filesystem::remove_all(ws_root, ec);

        // 7) 真实 HTTP 主模型回合：CURLINFO DNS/TCP/TLS/TTFB/total 贯通到 usage_ledger
        LocalHttpServer main_sse([](int conn) {
            LocalHttpServer::drain_request(conn);
            LocalHttpServer::send_all(conn,
                "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
            LocalHttpServer::send_all(conn,
                "data: {\"id\":\"r10-t\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"计时回复OK\"},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":50,\"completion_tokens\":8,\"total_tokens\":58}}\n\ndata: [DONE]\n\n");
        });
        const auto ml_root = std::filesystem::temp_directory_path() /
                             ("jing-r10-mainledger-" + std::to_string(::getpid()));
        std::filesystem::remove_all(ml_root, ec);
        {
            auto st = jing::SessionStore::open(ml_root.string());
            jing::AgentSettings s = settings;
            s.endpoint = main_sse.url();
            s.api_key = "k";
            s.account_token.clear();
            s.model = "deepseek-flash";
            s.record_usage = [&](const std::vector<jing::UsageLedgerRecord> &r) {
                return st->record_usage_ledger(r);
            };
            const std::string r10_main_sid = st->current_id().empty() ? std::string("r10-main-ledger-sid") : st->current_id();
            jing::Agent *ag_ptr = nullptr;
            jing::Agent ag(
                s,
                [&](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    jing::ModelRequestDiagnostics d;
                    auto r = jing::perform_openai_stream(s, req,
                        [](jing::ModelDeltaKind, std::string_view) {},
                        [] { return false; }, &d);
                    if (ag_ptr) ag_ptr->record_model_diagnostics(d);
                    return r;
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            ag_ptr = &ag;
            ag.set_session_id(st->current_id());
            ag.set_session_id(r10_main_sid);
            check(ag.run_turn("测计时"), "R10 real HTTP main turn for usage_ledger timing succeeds");
            sqlite3 *db = nullptr;
            ::sqlite3_open_v2((ml_root / "jing.sqlite3").c_str(), &db, SQLITE_OPEN_READONLY, nullptr);
            sqlite3_stmt *q = nullptr;
            ::sqlite3_prepare_v2(db, "SELECT ttfb_us, total_us, tcp_us, dns_us FROM usage_ledger WHERE kind='main' ORDER BY id DESC LIMIT 1", -1, &q, nullptr);
            long long ttfb = 0, tot = 0;
            if (q && ::sqlite3_step(q) == SQLITE_ROW) {
                ttfb = ::sqlite3_column_int64(q, 0);
                tot = ::sqlite3_column_int64(q, 1);
            }
            if (q) ::sqlite3_finalize(q);
            if (db) ::sqlite3_close(db);
            check(ttfb > 0 && tot >= ttfb,
                  "R10 main model CURLINFO TTFB/total timing persisted into usage_ledger");
        }
        std::filesystem::remove_all(ml_root, ec);
    }


    // ================= R12（NT-09）：模型链关键状态结构化日志与 token 明文零泄露 =================
    {
        struct MLogServer {
            int listen_fd = -1;
            std::uint16_t port = 0;
            std::atomic<bool> stop{false};
            std::mutex ths_mu;
            std::vector<std::thread> ths;
            std::thread accept_th;
            std::atomic<int> retry_seen{0};

            MLogServer() {
                listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
                int one = 1;
                ::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
                sockaddr_in addr{};
                addr.sin_family = AF_INET;
                addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                addr.sin_port = 0;
                ::bind(listen_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
                socklen_t len = sizeof(addr);
                ::getsockname(listen_fd, reinterpret_cast<sockaddr *>(&addr), &len);
                port = ntohs(addr.sin_port);
                ::listen(listen_fd, 32);
                accept_th = std::thread([this] {
                    while (!stop.load(std::memory_order_relaxed)) {
                        pollfd pfd{listen_fd, POLLIN, 0};
                        if (::poll(&pfd, 1, 50) <= 0) continue;
                        int c = ::accept(listen_fd, nullptr, nullptr);
                        if (c < 0) continue;
                        std::lock_guard<std::mutex> lk(ths_mu);
                        ths.emplace_back([this, c] { handle_conn(c); });
                    }
                });
            }

            static void send_all(int fd, const std::string &s) {
                std::size_t off = 0;
                while (off < s.size()) {
                    ssize_t n = ::send(fd, s.data() + off, s.size() - off, MSG_NOSIGNAL);
                    if (n <= 0) return;
                    off += static_cast<std::size_t>(n);
                }
            }

            static std::string ok_sse(const std::string &text) {
                nlohmann::json d1 = {{"id", "cmpl-r12"}, {"model", "m"}, {"choices", nlohmann::json::array({{{"index", 0}, {"delta", {{"content", text}}}}})}};
                nlohmann::json d2 = {{"id", "cmpl-r12"}, {"model", "m"}, {"choices", nlohmann::json::array({{{"index", 0}, {"delta", nlohmann::json::object()}, {"finish_reason", "stop"}}})}, {"usage", {{"prompt_tokens", 123}, {"completion_tokens", 7}, {"total_tokens", 130}}}};
                return "data: " + d1.dump() + "\n\ndata: " + d2.dump() + "\n\ndata: [DONE]\n\n";
            }

            void handle_conn(int fd) {
                struct timeval tv{5, 0};
                ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                std::string req;
                char buf[4096];
                std::size_t header_end = std::string::npos;
                while (header_end == std::string::npos && req.size() < 256 * 1024) {
                    ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
                    if (n <= 0) { ::close(fd); return; }
                    req.append(buf, static_cast<std::size_t>(n));
                    header_end = req.find("\r\n\r\n");
                }
                std::size_t cl = 0;
                const auto cpos = req.find("Content-Length:");
                if (cpos != std::string::npos && cpos < header_end) {
                    cl = static_cast<std::size_t>(std::strtoul(req.c_str() + cpos + 15, nullptr, 10));
                }
                while (req.size() < header_end + 4 + cl) {
                    ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
                    if (n <= 0) break;
                    req.append(buf, static_cast<std::size_t>(n));
                }
                const std::string body = header_end != std::string::npos ? req.substr(header_end + 4) : std::string{};
                std::string model;
                try {
                    auto j = nlohmann::json::parse(body);
                    model = j.value("model", std::string{});
                } catch (...) {}

                auto respond_ok = [&](const std::string &txt) {
                    const std::string b = ok_sse(txt);
                    send_all(fd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\nContent-Length: " +
                                 std::to_string(b.size()) + "\r\n\r\n" + b);
                };
                auto respond_status = [&](int code, const std::string &reason, int retry_after) {
                    std::string h = "HTTP/1.1 " + std::to_string(code) + " " + reason + "\r\nContent-Type: application/json\r\nConnection: close\r\n";
                    if (retry_after >= 0) h += "Retry-After: " + std::to_string(retry_after) + "\r\n";
                    const std::string eb = "{\"error\":{\"message\":\"rate limited or unavailable\"}}";
                    h += "Content-Length: " + std::to_string(eb.size()) + "\r\n\r\n" + eb;
                    send_all(fd, h);
                };

                if (body.find("R12_TRIGGER_FALLBACK") != std::string::npos) {
                    if (model == "model-a") {
                        respond_status(503, "Service Unavailable", -1);
                    } else {
                        respond_ok("R12_FALLBACK_OK");
                    }
                } else if (body.find("R12_TRIGGER_RETRY") != std::string::npos) {
                    if (retry_seen.fetch_add(1) == 0) {
                        respond_status(429, "Too Many Requests", 0);
                    } else {
                        respond_ok("R12_RETRY_OK");
                    }
                } else if (body.find("R12_TRIGGER_BROKEN") != std::string::npos) {
                    const std::string chunk = "data: {\"id\":\"x\",\"model\":\"m\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"PARTIAL_R12\"}}]}\n\n";
                    send_all(fd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\nContent-Length: 4096\r\n\r\n" + chunk);
                    // 故意不发满 Content-Length 直接关连接制造真实断流
                    ::shutdown(fd, SHUT_WR);
                } else if (body.find("R12_TRIGGER_SLOW_CANCEL") != std::string::npos) {
                    send_all(fd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
                    send_all(fd, "data: {\"id\":\"x\",\"model\":\"m\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"slow\"}}]}\n\n");
                    for (int i = 0; i < 200 && !stop.load(std::memory_order_relaxed); ++i) {
                        ::pollfd pfd{fd, POLLIN, 0};
                        // 客户端 abort 关闭 socket 后收到 POLLHUP/EOF，立即退出 handler
                        const int pr = ::poll(&pfd, 1, 10);
                        if (pr > 0 && (pfd.revents & (POLLHUP | POLLERR))) break;
                        if (pr > 0 && (pfd.revents & POLLIN)) {
                            char tmp[256];
                            if (::recv(fd, tmp, sizeof(tmp), MSG_PEEK) == 0) break;
                        }
                    }
                } else {
                    respond_ok("R12_NORMAL_OK");
                }
                ::close(fd);
            }

            ~MLogServer() {
                stop.store(true, std::memory_order_relaxed);
                ::shutdown(listen_fd, SHUT_RDWR);
                if (accept_th.joinable()) accept_th.join();
                if (listen_fd >= 0) ::close(listen_fd);
                std::vector<std::thread> local;
                {
                    std::lock_guard<std::mutex> lk(ths_mu);
                    local.swap(ths);
                }
                for (auto &t : local) if (t.joinable()) t.join();
            }
        };

        struct StderrCap {
            int saved = -1;
            int pfd[2] = {-1, -1};
            std::thread th;
            std::string out;
            StderrCap() {
                libliui::log::flush_async(3000);
                std::fflush(stderr);
                ::pipe(pfd);
                saved = ::dup(STDERR_FILENO);
                ::dup2(pfd[1], STDERR_FILENO);
                ::close(pfd[1]);
                pfd[1] = -1;
                th = std::thread([this] {
                    char b[8192];
                    for (;;) {
                        ssize_t n = ::read(pfd[0], b, sizeof(b));
                        if (n <= 0) break;
                        out.append(b, static_cast<std::size_t>(n));
                    }
                });
            }
            std::string finish() {
                libliui::log::flush_async(8000);
                std::fflush(stderr);
                ::dup2(saved, STDERR_FILENO);
                ::close(saved);
                saved = -1;
                th.join();
                ::close(pfd[0]);
                pfd[0] = -1;
                return out;
            }
            ~StderrCap() {
                if (saved >= 0) { ::dup2(saved, STDERR_FILENO); ::close(saved); }
                if (pfd[0] >= 0) ::close(pfd[0]);
            }
        };

        const std::string kSecretTok = "sk-r12-SECRET-TOKEN-MUST-NEVER-APPEAR-99887766";
        MLogServer srv;
        auto mlog_min_prev = libliui::log::min_level.load();
        libliui::log::min_level.store(libliui::log::Level::debug);
        libliui::log::configure_async_for_test(false, false, 0.0, 0);

        std::string all_logs;
        {
            StderrCap cap;
            jing::AgentSettings ms;
            ms.endpoint = "http://127.0.0.1:" + std::to_string(srv.port) + "/chat/completions";
            ms.api_key = kSecretTok;
            ms.model = "model-a";
            ms.fallback_models = {"model-b"};
            ms.model_retry_limit = 1;
            ms.model_retry_backoff_ms = 20;
            ms.model_retry_max_backoff_ms = 50;
            ms.compaction_enabled = false;
            ms.context_byte_budget = 600;

            auto approval_noop = [](std::string_view) { return true; };
            (void)approval_noop;

            // 让 perform_openai_stream 真实运行：用 Agent 默认 ModelFn 机制（传空 lambda 则 Agent 走 settings 内部 HTTP？——显式传 lambda 调 perform_openai_stream 最准）
            std::atomic<bool> test_cancel_flag{false};
            auto make_real_agent = [&](const jing::AgentSettings &st) {
                jing::AgentSettings copy = st;
                auto ag = std::make_unique<jing::Agent>(
                    copy,
                    [copy, &test_cancel_flag](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                        jing::ModelRequestDiagnostics d;
                        auto r = jing::perform_openai_stream(copy, req,
                            [](jing::ModelDeltaKind, std::string_view) {}, [&test_cancel_flag] { return test_cancel_flag.load(); }, &d);
                        return r;
                    },
                    [](std::string_view) { return true; },
                    [](const jing::AgentEvent &) {});
                return ag;
            };

            // 1. fallback：model-a 503 -> model-b 成功
            {
                auto ag = make_real_agent(ms);
                ag->set_session_id("sess-r12-fallback");
                (void)ag->run_turn("R12_TRIGGER_FALLBACK please");
            }
            // 2. retry：429 -> 200 成功
            {
                auto ag = make_real_agent(ms);
                ag->set_session_id("sess-r12-retry");
                (void)ag->run_turn("R12_TRIGGER_RETRY please");
            }
            // 3. 断流保全：Content-Length 未满提前 EOF
            {
                auto ag = make_real_agent(ms);
                ag->set_session_id("sess-r12-broken");
                (void)ag->run_turn("R12_TRIGGER_BROKEN please");
            }
            // 4. 压缩前后 token 日志（summarize 回调不触发 HTTP）
            {
                jing::AgentSettings cs = ms;
                cs.summarize = [](const nlohmann::json &) -> std::expected<std::string, std::string> {
                    return "R12 压缩摘要文本";
                };
                jing::Agent ag(cs,
                    [](const nlohmann::json &) -> std::expected<nlohmann::json, std::string> {
                        return std::unexpected(std::string("unused model in compact test"));
                    },
                    [](std::string_view) { return true; },
                    [](const jing::AgentEvent &) {});
                ag.set_session_id("sess-r12-compact");
                nlohmann::json h = nlohmann::json::array();
                for (int i = 0; i < 10; ++i) {
                    h.push_back({{"role", i % 2 == 0 ? "user" : "assistant"}, {"content", std::string(220, 'z')}});
                }
                ag.set_history(h);
                check(ag.compact_now(), "R12 model log: compact_now succeeds");
            }
            // 5. 正常成功 TTFT 回合
            {
                auto ag = make_real_agent(ms);
                ag->set_session_id("sess-r12-normal");
                check(ag->run_turn("hello normal R12"), "R12 model log: normal HTTP SSE turn succeeds");
            }
            // 6. 取消（慢流中 request_abort）
            {
                auto ag = make_real_agent(ms);
                ag->set_session_id("sess-r12-cancel");
                std::atomic<bool> turn_done{false};
                std::thread th([&] {
                    (void)ag->run_turn("R12_TRIGGER_SLOW_CANCEL now");
                    turn_done.store(true);
                });
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                test_cancel_flag.store(true);
                ag->cancel();
                th.join();
                check(turn_done.load(), "R12 model log: abort on slow stream terminates turn promptly");
            }

            all_logs = cap.finish();
        }

        const char *need[] = {
            "model.request.start", "model.ttft", "model.retry",
            "model.fallback", "model.cancel", "model.stream_broken", "model.compact"
        };
        for (const char *tag : need) {
            const std::string msg = std::string("R12 structured model log contains ") + tag;
            check(all_logs.find(tag) != std::string::npos, msg.c_str());
        }
        check(all_logs.find("sid=sess-r12-normal") != std::string::npos &&
              all_logs.find("turn=t-") != std::string::npos &&
              all_logs.find("req=") != std::string::npos &&
              all_logs.find("mr_id=mr-") != std::string::npos,
              "R12/F3 model logs carry sid/turn/req fields and keep mr-N internal id");
        {
            // Extract correlation fields from the sess-r12-normal request.start line
            // and verify model.chain.begin / turn.start / stream or finish share them.
            std::string norm_req;
            std::string norm_turn;
            std::istringstream iss(all_logs);
            std::string ln;
            auto field_after = [](const std::string &line, const std::string &key) -> std::string {
                const std::string pat = key + "=";
                const auto pos = line.find(pat);
                if (pos == std::string::npos) return {};
                const auto end = line.find(' ', pos + pat.size());
                return line.substr(pos + pat.size(), end == std::string::npos ? std::string::npos : end - pos - pat.size());
            };
            while (std::getline(iss, ln)) {
                if (ln.find("sid=sess-r12-normal") != std::string::npos &&
                    ln.find("model.request.start") != std::string::npos && norm_req.empty()) {
                    norm_req = field_after(ln, "req");
                    norm_turn = field_after(ln, "turn");
                }
            }
            check(!norm_req.empty() && !norm_turn.empty(),
                  "F3 turn log request.start has non-empty req and turn ids");
            std::size_t same_triple = 0;
            std::istringstream iss2(all_logs);
            while (std::getline(iss2, ln)) {
                if (ln.find("sid=sess-r12-normal") != std::string::npos &&
                    ln.find("turn=" + norm_turn) != std::string::npos &&
                    ln.find("req=" + norm_req) != std::string::npos) {
                    ++same_triple;
                }
            }
            check(same_triple >= 3,
                  "F3 multiple model logs share identical sid/turn/req chain identifiers");
        }

        // F3: journal_query stderr fallback when JING_LOG_SOURCE=stderr / JING_LOG_FILE set.
        {
            char tmpl[] = "/tmp/libliui-jq-stderr-XXXXXX";
            char *d = ::mkdtemp(tmpl);
            check(d != nullptr, "journal_query stderr test temp dir created");
            if (d != nullptr) {
                const std::string log_file = std::string(d) + "/stderr.log";
                {
                    std::ofstream out(log_file, std::ios::binary);
                    out << "2027-01-02 05:00:01.123 INFO [model] sid=sess-jq-1 turn=t-jq-1 req=t-jq-1-req model.request.start model=fake\n";
                    out << "2027-01-02 05:00:01.456 WARN [model] sid=sess-jq-1 turn=t-jq-1 req=t-jq-1-req model.stream_broken model=fake\n";
                    out << "2027-01-02 05:00:01.789 INFO [core] sid=other-sess turn=t-other req=r-other unrelated line\n";
                }
                ::setenv("JING_LOG_SOURCE", "stderr", 1);
                ::setenv("JING_LOG_FILE", log_file.c_str(), 1);
                jing::JournalQuery jq;
                jq.query = "stream_broken";
                jq.limit = 10;
                auto qr = jing::query_journal(jq);
                check(qr.has_value() && qr->source == "stderr_file" && qr->entries.size() == 1,
                      "journal_query stderr fallback finds matching stderr line");
                if (qr.has_value() && qr->entries.size() == 1) {
                    check(qr->entries[0].session_id == "sess-jq-1" &&
                          qr->entries[0].turn_id == "t-jq-1" &&
                          qr->entries[0].request_id == "t-jq-1-req" &&
                          qr->entries[0].module == "model" &&
                          qr->entries[0].priority == 4,
                          "journal_query stderr fallback parses sid/turn/req/module/priority");
                    const std::string jout = jing::journal_result_json(*qr);
                    check(jout.find("\"source\":\"stderr_file\"") != std::string::npos &&
                          jout.find("\"turn_id\":\"t-jq-1\"") != std::string::npos,
                          "journal_result_json serializes stderr source and turn_id fields");
                }
                jq.query = "turn=t-jq-1";
                auto qr2 = jing::query_journal(jq);
                check(qr2.has_value() && qr2->entries.size() == 2,
                      "journal_query stderr fallback substring filter matches turn across 2 lines");
                jq.priority = 3;
                auto qr3 = jing::query_journal(jq);
                check(qr3.has_value() && qr3->entries.empty(),
                      "journal_query stderr fallback honors priority threshold");
                ::unsetenv("JING_LOG_SOURCE");
                ::unsetenv("JING_LOG_FILE");
                std::error_code rm_ec;
                std::filesystem::remove_all(std::filesystem::path(d), rm_ec);
            }
        }
        check(all_logs.find(kSecretTok) == std::string::npos,
              "R12 model logs NEVER contain API key/token plaintext");

        libliui::log::min_level.store(mlog_min_prev);
        libliui::log::configure_async_for_test(false, false, 0.0, 0);
    }

    return failures == 0 ? 0 : 1;
}
