#pragma once

#include "agent.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <functional>
#include <string>
#include <vector>

namespace jing {

// ARCH-5 ModelRunner 组件：独立可单测的模型请求生命周期执行器（不依赖 Agent 实例）。
//
// 职责边界：
// - 单次流式请求执行（默认直调 perform_openai_stream 完成 SSE 解析、流空闲超时、
//   reasoning_content 拼接、title、usage/request_id/trace_id 收集与结构化 ModelErrorKind）；
// - 完整重试退避与候选模型 fallback 循环：Retry-After 优先、指数封顶加抖动、
//   EMPTY_RESPONSE 重试、可插拔“非配额自愈”钩子（file_id 刷新、title/latest_reminder
//   剥离、上下文超长压缩等由调用方注入），以及候选模型原子切换与退避期取消响应。
// - 不触碰 history_、审批、UI 事件循环；历史与路由重建通过参数引用与回调交由调用方完成。

struct ModelTurnResult {
    bool ok = false;
    nlohmann::json response;          // 成功时的完整响应 JSON
    nlohmann::json message;           // 成功时的 choices[0].message（若非对象则为 null）
    nlohmann::json usage;             // 成功时的 usage（若有）
    std::string finish_reason;        // choices[0].finish_reason（若有）
    std::string title;                // 原生标题（response.title 或 message.title）
    std::string resolved_model;       // 实际最终使用的模型
    std::string error;                // 最终失败错误文本（成功时为空）
    ModelErrorKind error_kind = ModelErrorKind::none;
    std::string request_id;
    std::string trace_id;
    ModelRequestDiagnostics last_diagnostics;
    std::int64_t last_elapsed_ms = 0; // 最后一次尝试耗时（毫秒）
    // 每次尝试的诊断快照（均已清除 used_account_token 敏感字段），顺序即尝试顺序。
    std::vector<ModelRequestDiagnostics> attempts;
};

// 纯函数：计算第 attempt_1_based 次重试（从 1 开始计数）的等待毫秒数。
// - diag.has_retry_after 为真时直接返回 diag.retry_after_ms（尊重 Retry-After，不加抖动）；
// - 否则计算 base << min(attempt-1, 8) 并封顶 cap_ms，再乘 [0.9, 1.1] 均匀抖动；
//   抖动使用 splitmix64 就地推进 rng_state（确定性、可测试、无全局随机状态竞争）。
[[nodiscard]] std::uint64_t model_retry_delay_ms(
    std::uint32_t base_ms, std::uint32_t cap_ms,
    std::uint32_t attempt_1_based,
    const ModelRequestDiagnostics &diag, std::uint64_t &rng_state);

// 纯函数：判断是否为 EMPTY_RESPONSE 空响应（finish_reason != content_filter 且正文为空且无工具调用）。
[[nodiscard]] bool is_empty_model_completion(const nlohmann::json &response);

class ModelRunner {
public:
    // 单次流式传输函数签名（默认空则使用 jing::perform_openai_stream）。
    using StreamFn = std::function<std::expected<nlohmann::json, std::string>(
        const AgentSettings &, const nlohmann::json &, const ModelDeltaFn &,
        std::function<bool()> cancelled, ModelRequestDiagnostics *diag)>;

    struct Hooks {
        // 宿主自定义模型调用回调（如 Agent 的 model_ 测试桩或带路由组装的 lambda）。
        // 为空时 ModelRunner 直接通过 StreamFn / perform_openai_stream 发 HTTP 流式请求。
        ModelFn invoke;
        // 与 invoke 配套：每次调用 invoke 前清零宿主侧诊断缓存，调用后读取最新诊断。
        std::function<void()> reset_diagnostics;
        std::function<ModelRequestDiagnostics()> get_diagnostics;
        // 每次尝试完成后立即回调（snapshot 已清除 used_account_token）。
        std::function<void(const ModelRequestDiagnostics &snapshot)> on_attempt;
        // 每次确认失败（含空响应转失败后）回调一次，供上层累计 turn_failed_attempts。
        std::function<void()> on_failed_attempt;
        // 每次 HTTP/模型尝试结束后回调（含成功与失败尝试），附本次实际请求模型名，供用量台账逐次记录。
        std::function<void(const ModelTurnResult &result, const std::string &model)> on_attempt_result;
        // 可选：判断两个候选模型是否同一 provider（用于同 provider 400/401/402 不盲目切候选门控）。
        std::function<bool(const std::string &, const std::string &)> same_provider_route;
        // 非配额自愈钩子：在普通重试退避判定之前调用。返回 true 表示调用方已完成
        // 原地修复（如压缩历史、重建 request["messages"]、剥离不兼容参数）并要求立即重试，
        // 不消耗 attempt 重试配额。context_retries 由 ModelRunner 按候选模型重置并传入。
        std::function<bool(const std::string &error, nlohmann::json &request,
                           std::uint32_t &context_retries)>
            on_recoverable_failure;
        // 重试/候选切换提示文案（宿主通常 emit AgentEventKind::model_retry，测试可收集到 vector）。
        std::function<void(std::string_view notice)> on_retry_notice;
    };

    explicit ModelRunner(StreamFn stream = {});

    // 立即中断正在进行的退避等待（线程安全，锁内改标志后 notify_all）。
    void cancel_backoff() noexcept;

    // 单次流式请求（不重试）。支持通过可选 hooks.invoke 走宿主回调，或默认直走流式 HTTP。
    [[nodiscard]] ModelTurnResult run_once(
        const AgentSettings &settings, const nlohmann::json &request,
        const ModelDeltaFn &on_delta = {},
        std::function<bool()> cancelled = {},
        const Hooks &hooks = {}) const;

    // 候选模型 + 重试退避完整生命周期。
    // apply_candidate_route：当实际尝试模型切换为非首候选时调用，原子刷新 req 的路由字段。
    [[nodiscard]] ModelTurnResult run_with_retries(
        const AgentSettings &settings, nlohmann::json &request,
        const std::vector<std::string> &candidate_models,
        const std::function<void(nlohmann::json &, const std::string &)>
            &apply_candidate_route,
        const ModelDeltaFn &on_delta,
        std::function<bool()> cancelled, const Hooks &hooks = {},
        std::string_view correlation_id = {}) const;

private:
    StreamFn stream_;
    mutable std::mutex backoff_mutex_;
    mutable std::condition_variable backoff_cv_;
    mutable std::atomic<bool> backoff_cancelled_{false};
};

} // namespace jing
