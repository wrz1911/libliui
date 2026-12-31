#include "app_model_bridge.hpp"

#include "app_common.hpp"
#include "deepseek_account.hpp"
#include "model_runner.hpp"

namespace jing::app {
namespace {

constexpr const char *kAuthInvalidatedReason =
    "DeepSeek 返回 HTTP 401：账号登录态已失效或过期，已自动清除失效凭据，"
    "请前往设置→账号重新连接，或切换认证方式使用 API Key。";

} // namespace

jing::AgentSettings build_bridge_settings(
    const jing::AgentSettings &base, std::string_view request_model,
    jing::DeepSeekAccount *account, jing::Agent *agent,
    const std::string &auth_mode) {
    jing::AgentSettings current = base;
    if (account) {
        current.account_token = account->token();
    }
    if (agent) {
        current.provider = agent->provider();
        current.kimi_api_key = agent->kimi_api_key();
    }
    // fallback 切换 candidate 时 Agent 只改 request["model"]：
    // 按本次实际模型校正 provider，确保 endpoint 与凭据同步切换。
    current.provider = is_kimi_model(request_model) ? "kimi" : "deepseek";
    current.auth_mode = auth_mode.empty() ? "auto" : auth_mode;
    return current;
}

std::expected<nlohmann::json, std::string> run_bridge_model(
    const jing::AgentSettings &base, const nlohmann::json &request,
    jing::DeepSeekAccount *account, const ModelBridgeOptions &opts,
    const jing::ModelDeltaFn &on_delta) {
    const auto current_agent = [&]() -> jing::Agent * {
        return opts.agent_getter ? opts.agent_getter() : nullptr;
    };
    const auto is_cancelled = [&]() -> bool {
        if (opts.external_cancelled && opts.external_cancelled()) {
            return true;
        }
        jing::Agent *ag = current_agent();
        return ag && ag->stop_requested();
    };
    if (is_cancelled()) {
        return std::unexpected(std::string("已取消"));
    }

    const std::string auth_mode =
        opts.auth_mode_getter ? opts.auth_mode_getter() : std::string{};
    const std::string request_model =
        request.value("model", std::string{});
    jing::AgentSettings current = build_bridge_settings(
        base, request_model, account, current_agent(), auth_mode);

    jing::ModelRunner runner;
    jing::ModelTurnResult turn = runner.run_once(current, request, on_delta,
                                                 is_cancelled);
    jing::ModelRequestDiagnostics diag = turn.last_diagnostics;
    if (jing::Agent *ag = current_agent()) {
        ag->record_model_diagnostics(diag);
    }
    if (diag.http_status == 401 && account &&
        !diag.used_account_token.empty()) {
        (void)account->invalidate_rejected_token(diag.used_account_token,
                                                 kAuthInvalidatedReason);
    }
    if (!turn.ok) {
        return std::unexpected(turn.error.empty() ? std::string("模型请求失败")
                                                  : turn.error);
    }
    return turn.response;
}

} // namespace jing::app
