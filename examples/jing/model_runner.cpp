#include "model_runner.hpp"
#include "core/log.hpp"
#include <atomic>

#include <condition_variable>
#include <mutex>

#include <algorithm>
#include <chrono>
#include <thread>
#include <utility>

namespace jing {
namespace {

double splitmix64_unit(std::uint64_t &state) {
    std::uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    z = (z ^ (z >> 31));
    return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
}

std::string truncate_utf8_local(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string(text);
    }
    std::size_t end = max_bytes;
    while (end > 0) {
        const unsigned char c = static_cast<unsigned char>(text[end - 1]);
        if ((c & 0xC0u) == 0x80u) {
            --end;
            continue;
        }
        std::size_t need = 1;
        if ((c & 0xE0u) == 0xC0u) need = 2;
        else if ((c & 0xF0u) == 0xE0u) need = 3;
        else if ((c & 0xF8u) == 0xF0u) need = 4;
        if (end - 1 + need > max_bytes) {
            --end;
            continue;
        }
        break;
    }
    return std::string(text.substr(0, end));
}

std::string message_text_for_empty_check(const nlohmann::json &msg) {
    if (!msg.is_object() || !msg.contains("content") ||
        msg["content"].is_null() || !msg["content"].is_string()) {
        return {};
    }
    return msg["content"].get<std::string>();
}

ModelErrorKind infer_error_kind(const ModelRequestDiagnostics &diag,
                                std::string_view error, bool empty_response) {
    if (diag.error_kind != ModelErrorKind::none) {
        return diag.error_kind;
    }
    if (empty_response) return ModelErrorKind::empty_response;
    if (error.find("已取消") != std::string_view::npos) {
        return ModelErrorKind::cancelled;
    }
    if (diag.idle_timeout) return ModelErrorKind::timeout_idle;
    if (diag.transport_error) return ModelErrorKind::network;
    if (diag.http_status > 0) {
        return classify_model_error(diag.http_status, {}, false, false, false);
    }
    return ModelErrorKind::unknown;
}

} // namespace

std::uint64_t model_retry_delay_ms(
    std::uint32_t base_ms, std::uint32_t cap_ms,
    std::uint32_t attempt_1_based,
    const ModelRequestDiagnostics &diag, std::uint64_t &rng_state) {
    if (diag.has_retry_after) {
        return diag.retry_after_ms;
    }
    const std::uint64_t base = base_ms;
    const std::uint64_t cap = cap_ms;
    std::uint64_t backoff = base;
    const std::uint32_t shift = std::min<std::uint32_t>(
        attempt_1_based == 0 ? 0u : attempt_1_based - 1u, 8u);
    if (cap > 0 && base > (cap >> shift)) {
        backoff = cap;
    } else {
        backoff = base << shift;
        if (cap > 0) backoff = std::min(backoff, cap);
    }
    const double jitter = 0.9 + 0.2 * splitmix64_unit(rng_state);
    return static_cast<std::uint64_t>(static_cast<double>(backoff) * jitter);
}

bool is_empty_model_completion(const nlohmann::json &response) {
    if (!response.is_object() || !response.contains("choices") ||
        !response["choices"].is_array() || response["choices"].empty() ||
        !response["choices"][0].is_object() ||
        !response["choices"][0].contains("message") ||
        !response["choices"][0]["message"].is_object()) {
        return false;
    }
    const auto &choice = response["choices"][0];
    const auto &msg = choice["message"];
    const std::string finish = choice.value("finish_reason", std::string{});
    const bool no_tools =
        !msg.contains("tool_calls") || !msg["tool_calls"].is_array() ||
        msg["tool_calls"].empty();
    return finish != "content_filter" &&
           message_text_for_empty_check(msg).empty() && no_tools;
}

ModelRunner::ModelRunner(StreamFn stream) : stream_(std::move(stream)) {}

namespace {
// R12 日志去重守卫：景 GUI 的 run_bridge_model 会在外层 ModelRunner 内再调内层 ModelRunner::run_once，
// 若不按线程最外层去重，一次真实模型尝试会被嵌套打两套 model.request.start / model.ttft。
thread_local bool t_in_model_log_scope = false;
struct ModelLogScopeGuard {
    bool outer;
    ModelLogScopeGuard() : outer(!t_in_model_log_scope) {
        if (outer) t_in_model_log_scope = true;
    }
    ~ModelLogScopeGuard() {
        if (outer) t_in_model_log_scope = false;
    }
};
} // namespace

ModelTurnResult ModelRunner::run_once(
    const AgentSettings &settings, const nlohmann::json &request,
    const ModelDeltaFn &on_delta, std::function<bool()> cancelled,
    const Hooks &hooks) const {
    ModelLogScopeGuard log_scope_guard;
    ModelTurnResult out;
    ModelRequestDiagnostics local_diag;
    const auto t0 = std::chrono::steady_clock::now();
    std::expected<nlohmann::json, std::string> r;
    std::size_t req_msg_count = 0;
    if (request.is_object() && request.contains("messages") &&
        request["messages"].is_array()) {
        req_msg_count = request["messages"].size();
    }
    if (log_scope_guard.outer) {
        libliui::log::info_mod("model",
                               "model.request.start model={} msgs={} has_tool_choice={}",
                               request.value("model", settings.model), req_msg_count,
                               request.is_object() && request.contains("tool_choice"));
    }
    if (hooks.invoke) {
        if (hooks.reset_diagnostics) hooks.reset_diagnostics();
        r = hooks.invoke(request);
        if (hooks.get_diagnostics) {
            local_diag = hooks.get_diagnostics();
        }
    } else {
        auto fn = stream_ ? stream_
                          : static_cast<StreamFn>(perform_openai_stream);
        r = fn(settings, request, on_delta, cancelled, &local_diag);
    }
    out.last_elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
    out.last_diagnostics = local_diag;
    out.request_id = local_diag.request_id;
    out.trace_id = local_diag.trace_id;
    ModelRequestDiagnostics snapshot = local_diag;
    snapshot.used_account_token.clear();
    out.attempts.push_back(snapshot);
    if (hooks.on_attempt) {
        hooks.on_attempt(snapshot);
    }

    bool empty_response = false;
    if (r.has_value()) {
        empty_response = is_empty_model_completion(*r);
    }
    if (r.has_value() && log_scope_guard.outer) {
        libliui::log::info_mod(
            "model", "model.ttft model={} ttfb_us={} http_status={} total_ms={} num_connects={}",
            request.value("model", settings.model), local_diag.ttfb_us,
            local_diag.http_status, out.last_elapsed_ms, local_diag.num_connects);
        if (log_scope_guard.outer && r->value("partial_stream_preserved", false)) {
            libliui::log::warn_mod(
                "model", "model.stream_broken preserved=1 model={} http_status={} elapsed_ms={} mr_id=runner-preserved",
                request.value("model", settings.model), local_diag.http_status,
                out.last_elapsed_ms);
        }
    } else if (log_scope_guard.outer && local_diag.http_status == 200 &&
               local_diag.error_kind != ModelErrorKind::cancelled && !empty_response) {
        // HTTP 200 流式响应建立后中断（断流/EOF/流内错误，区别于连接阶段失败）
        libliui::log::warn_mod(
            "model",
            "model.stream_broken model={} http_status={} ttfb_us={} elapsed_ms={} error_kind={}",
            request.value("model", settings.model), local_diag.http_status,
            local_diag.ttfb_us, out.last_elapsed_ms,
            static_cast<int>(out.last_diagnostics.error_kind));
    }

    if (r.has_value() && !empty_response) {
        out.ok = true;
        out.response = std::move(*r);
        out.error_kind = ModelErrorKind::none;
        if (out.response.is_object() && out.response.contains("choices") &&
            out.response["choices"].is_array() &&
            !out.response["choices"].empty() &&
            out.response["choices"][0].is_object()) {
            const auto &choice = out.response["choices"][0];
            out.finish_reason = choice.value("finish_reason", std::string{});
            if (choice.contains("message") && choice["message"].is_object()) {
                out.message = choice["message"];
            }
        }
        if (out.response.is_object() && out.response.contains("usage") &&
            out.response["usage"].is_object()) {
            out.usage = out.response["usage"];
        }
        out.title = out.response.value("title", std::string{});
        if (out.title.empty() && out.message.is_object()) {
            out.title = out.message.value("title", std::string{});
        }
        return out;
    }

    if (hooks.on_failed_attempt) {
        hooks.on_failed_attempt();
    }
    out.ok = false;
    out.error = empty_response
                    ? std::string("模型返回空响应（EMPTY_RESPONSE）")
                    : r.error();
    out.error_kind = infer_error_kind(local_diag, out.error, empty_response);
    return out;
}

ModelTurnResult ModelRunner::run_with_retries(
    const AgentSettings &settings, nlohmann::json &request,
    const std::vector<std::string> &candidate_models,
    const std::function<void(nlohmann::json &, const std::string &)>
        &apply_candidate_route,
    const ModelDeltaFn &on_delta, std::function<bool()> cancelled,
    const Hooks &hooks, std::string_view correlation_id) const {
    std::vector<std::string> candidates = candidate_models;
    if (candidates.empty()) {
        candidates.push_back(request.value("model", settings.model));
    }
    std::string current_model = candidates.front();
    std::string last_error = "模型请求失败";
    ModelRequestDiagnostics last_diag;
    ModelTurnResult last_result;
    std::vector<ModelRequestDiagnostics> all_attempts;
    std::uint64_t rng_state =
        static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count()) ^
        0x9e3779b97f4a7c15ULL;

    auto finish_fail = [&](std::string err, ModelErrorKind kind) {
        last_result.ok = false;
        last_result.resolved_model = current_model;
        last_result.error =
            err.empty() ? std::string("模型请求失败") : std::move(err);
        last_result.error_kind =
            kind != ModelErrorKind::none
                ? kind
                : infer_error_kind(last_diag, last_result.error, false);
        last_result.attempts = std::move(all_attempts);
        return last_result;
    };

    static std::atomic<std::uint64_t> mr_turn_seq{1};
    const std::string mr_internal_id =
        "mr-" + std::to_string(mr_turn_seq.fetch_add(1, std::memory_order_relaxed));
    // Use the caller-supplied correlation id (turn_req_id) as request_id so
    // model requests, retries and stream_broken share one correlation chain.
    const std::string corr_req_id = correlation_id.empty() ? mr_internal_id
                                                           : std::string(correlation_id);
    libliui::log::ContextScope mr_log_ctx("", "", corr_req_id);
    libliui::log::info_mod("model", "model.chain.begin mr_id={} candidates={}",
                           mr_internal_id, candidates.size());
    backoff_cancelled_.store(false, std::memory_order_relaxed);
    for (std::size_t ci = 0; ci < candidates.size(); ++ci) {
        const std::string candidate = candidates[ci];
        if (candidate != current_model) {
            current_model = candidate;
            if (apply_candidate_route) {
                apply_candidate_route(request, current_model);
            }
        }
        std::uint32_t context_retries = 0;
        std::uint32_t attempt = 0;
        bool candidate_done = false;
        for (;;) {
            ModelTurnResult r =
                run_once(settings, request, on_delta, cancelled, hooks);
            r.resolved_model = current_model;
            for (auto &item : r.attempts) {
                all_attempts.push_back(std::move(item));
            }
            r.attempts.clear();
            last_diag = r.last_diagnostics;
            last_error = r.error;
            last_result = std::move(r);
            last_result.attempts = all_attempts;
            if (hooks.on_attempt_result) {
                hooks.on_attempt_result(last_result, current_model);
            }

            if (last_result.ok) {
                candidate_done = true;
                break;
            }
            if ((cancelled && cancelled()) ||
                last_error.find("已取消") != std::string::npos) {
                libliui::log::info_mod(
                    "model", "model.cancel model={} attempt={} http_status={}",
                    current_model, attempt, last_diag.http_status);
                return finish_fail("已取消", ModelErrorKind::cancelled);
            }

            if (hooks.on_recoverable_failure &&
                hooks.on_recoverable_failure(last_error, request,
                                             context_retries)) {
                continue;
            }

            if (attempt >= settings.model_retry_limit ||
                !model_error_retryable_diag(last_error, last_diag)) {
                libliui::log::warn_mod(
                    "model",
                    "model.request.fail model={} attempt={} http_status={} error_kind={}",
                    current_model, attempt, last_diag.http_status,
                    static_cast<int>(last_result.error_kind));
                break;
            }
            ++attempt;
            const std::uint64_t delay_ms = model_retry_delay_ms(
                settings.model_retry_backoff_ms,
                settings.model_retry_max_backoff_ms, attempt, last_diag,
                rng_state);
            libliui::log::info_mod(
                "model",
                "model.retry attempt={} model={} http_status={} error_kind={} backoff_ms={} retry_after={}",
                attempt, current_model, last_diag.http_status,
                static_cast<int>(last_result.error_kind), delay_ms,
                last_diag.has_retry_after);
            std::string retry_reason =
                last_error.find("EMPTY_RESPONSE") != std::string::npos
                    ? "模型返回空响应（EMPTY_RESPONSE），准备重试"
                    : (last_diag.has_retry_after
                           ? "模型请求被限流/要求等待（遵循 Retry-After），准备重试"
                           : "模型请求失败，准备重试");
            if (!last_diag.request_id.empty()) {
                retry_reason += "（request_id: " + last_diag.request_id + "）";
            }
            if (!last_diag.trace_id.empty() &&
                last_diag.trace_id != last_diag.request_id) {
                retry_reason += "（trace_id: " + last_diag.trace_id + "）";
            }
            if (hooks.on_retry_notice) {
                hooks.on_retry_notice(
                    retry_reason + "，第 " + std::to_string(attempt) + "/" +
                    std::to_string(settings.model_retry_limit) +
                    " 次重试（等待 " + std::to_string(delay_ms) +
                    " ms）：" + last_error);
            }
            const auto deadline =
                std::chrono::steady_clock::now() +
                std::chrono::milliseconds(delay_ms);
            {
                std::unique_lock<std::mutex> lock(backoff_mutex_);
                backoff_cv_.wait_until(lock, deadline, [&] {
                    return backoff_cancelled_.load(std::memory_order_relaxed) ||
                           (cancelled && cancelled());
                });
            }
            if (backoff_cancelled_.load(std::memory_order_relaxed)) {
                backoff_cancelled_.store(false, std::memory_order_relaxed);
                return finish_fail("已取消", ModelErrorKind::cancelled);
            }
            if (cancelled && cancelled()) {
                return finish_fail("已取消", ModelErrorKind::cancelled);
            }
        }

        if (candidate_done || (cancelled && cancelled())) {
            last_result.attempts = std::move(all_attempts);
            last_result.resolved_model = current_model;
            return last_result;
        }
        if (last_error.find("已取消") != std::string::npos ||
            ci + 1 >= candidates.size()) {
            break;
        }
        // NT-04：同 provider 的 400/401/402 属确定性参数/鉴权/余额错误，换同账号下一候选
        // 只会重复失败并掩盖主根因——直接终止候选链保留当前根因错误。
        if (last_diag.http_status == 400 || last_diag.http_status == 401 ||
            last_diag.http_status == 402) {
            if (hooks.same_provider_route &&
                hooks.same_provider_route(current_model, candidates[ci + 1])) {
                break;
            }
        }
        libliui::log::warn_mod(
            "model",
            "model.fallback from_model={} to_model={} http_status={} error_kind={}",
            current_model, candidates[ci + 1], last_diag.http_status,
            static_cast<int>(last_result.error_kind));
        if (hooks.on_retry_notice) {
            hooks.on_retry_notice(
                "模型 " + current_model + " 请求失败，切换到备用模型 " +
                candidates[ci + 1] + "：" +
                truncate_utf8_local(last_error, 300));
        }
    }

    return finish_fail(last_error, ModelErrorKind::none);
}

void ModelRunner::cancel_backoff() noexcept {
    {
        std::lock_guard<std::mutex> lock(backoff_mutex_);
        backoff_cancelled_.store(true, std::memory_order_relaxed);
    }
    backoff_cv_.notify_all();
}

} // namespace jing
