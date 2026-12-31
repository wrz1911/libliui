#pragma once

// 景应用层模型回调装配桥（ARCH-1 目标 2：app_model_bridge）。
// 统一原 main.cpp 中 RPC 模式与 GUI（前台/后台会话 tag）两处重复的
// “复制 settings -> 刷账号 token -> 同步 Agent provider/kimi key -> 按模型名校正
// provider -> 读 deepseek_auth_mode -> 流式请求 -> 回写 ModelRequestDiagnostics ->
// 401 清除被拒账号凭据”装配逻辑（应用层内部接口，零公共 C ABI）。

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent.hpp"
#include "session_store.hpp"

namespace jing {

class DeepSeekAccount;

namespace app {

struct ModelBridgeOptions {
    // 动态获取当前 Agent 实例（每次回调与流式取消检查时现取，兼容 tag->agent 动态切换）；
    // 返回 nullptr 表示当前无绑定 Agent。
    std::function<jing::Agent *()> agent_getter;
    // 额外的外部取消条件（例如宿主 App 正在关闭）；与 agent->stop_requested() 取 OR。
    std::function<bool()> external_cancelled;
    // 获取 deepseek_auth_mode 设置值；空函数或返回空串时回退为 "auto"。
    std::function<std::string()> auth_mode_getter;
};

// 纯装配辅助：按既定顺序构造本次请求生效的 AgentSettings（不修改 base）。
[[nodiscard]] jing::AgentSettings build_bridge_settings(
    const jing::AgentSettings &base, std::string_view request_model,
    jing::DeepSeekAccount *account, jing::Agent *agent,
    const std::string &auth_mode);

// 执行一次流式模型请求：经 ModelRunner::run_once 走 perform_openai_stream，
// 完成后回写诊断到当前 Agent 并在 401 且使用账号 token 时清除被拒凭据。
// 成功返回完整响应 JSON（与原 perform_openai_stream 返回值完全一致），失败返回错误字符串。
[[nodiscard]] std::expected<nlohmann::json, std::string> run_bridge_model(
    const jing::AgentSettings &base, const nlohmann::json &request,
    jing::DeepSeekAccount *account, const ModelBridgeOptions &opts,
    const jing::ModelDeltaFn &on_delta = {});


// 环境变量配置辅助（原 main.cpp 匿名 namespace 移出共用）：Landlock 沙箱开关与原生图片输入适配。
void configure_landlock_sandbox(jing::AgentSettings &settings);
void configure_native_image_adapter(jing::AgentSettings &settings);

// 从 PNG/JPEG/WebP 字节头解析像素宽高（不支持的格式返回 {0, 0}）。
std::pair<std::uint32_t, std::uint32_t>
image_dimensions_from_bytes(std::string_view b);

// 解析 RPC prompt 的图片附件参数（image_artifact_id 或 image_path 二选一）并入库为 artifact。
std::expected<std::vector<jing::AgentMediaDescriptor>, std::string>
prompt_image_attachment(const nlohmann::json &command,
                        jing::SessionStore &store);

} // namespace app
} // namespace jing
