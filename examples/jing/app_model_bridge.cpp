#include "app_model_bridge.hpp"

#include "app_common.hpp"
#include "deepseek_account.hpp"
#include "delta_coalescer.hpp"
#include "model_runner.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <cstdlib>
#include <fstream>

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
    DeltaCoalescer coalescer(on_delta);
    const jing::ModelDeltaFn batched_delta =
        on_delta ? jing::ModelDeltaFn(
                       [&coalescer](jing::ModelDeltaKind kind,
                                    std::string_view text) {
                           coalescer.push(kind, text);
                       })
                 : jing::ModelDeltaFn{};
    jing::ModelTurnResult turn =
        runner.run_once(current, request, batched_delta, is_cancelled);
    coalescer.flush_now();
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

void configure_landlock_sandbox(jing::AgentSettings &settings) {
    const std::string v = env_or("JING_LANDLOCK_SANDBOX");
    if (v == "0" || v == "off" || v == "false" || v == "no") {
        settings.landlock_sandbox_enabled = false;
    }
}

void configure_native_image_adapter(jing::AgentSettings &settings) {
    // DS-C1：默认 auto 按模型目录 input_modalities 自动开启原生视觉；
    // JING_MODEL_IMAGE=1/on/true/yes 强制开启，=0/off/false/no 强制关闭并全部转文本占位。
    // 默认不再注入简化 media_encoder，统一走 Agent 内置像素预算缩放/缓存/量子 offload 管线。
    const std::string enabled = env_or("JING_MODEL_IMAGE");
    if (enabled == "0" || enabled == "off" || enabled == "false" ||
        enabled == "no") {
        settings.image_input_mode = "off";
        settings.model_media.native_image = false;
    } else if (enabled == "1" || enabled == "true" || enabled == "on" ||
               enabled == "yes") {
        settings.image_input_mode = "on";
        settings.model_media.native_image = true;
    } else {
        settings.image_input_mode = "auto";
        // auto 模式下是否开启由 image_capability_lookup（模型目录）决定；
        // 若未设置 lookup 则保留 settings.model_media.native_image 作为兼容回退。
        settings.model_media.native_image = true;
    }
    const std::string detail = env_or("JING_MODEL_IMAGE_DETAIL");
    if (detail == "low" || detail == "high" || detail == "auto") {
        settings.image_detail = detail;
    }
    const std::string max_side = env_or("JING_MODEL_IMAGE_MAX_SIDE");
    if (!max_side.empty()) {
        char *end = nullptr;
        const long v = std::strtol(max_side.c_str(), &end, 10);
        if (end != max_side.c_str() && *end == '\0' && v >= 256 &&
            v <= 4096) {
            settings.image_max_side = static_cast<std::uint32_t>(v);
        }
    }
}

std::pair<std::uint32_t, std::uint32_t> image_dimensions_from_bytes(
    std::string_view b) {
    const auto *d = reinterpret_cast<const unsigned char *>(b.data());
    const std::size_t n = b.size();
    auto be32 = [&](std::size_t o) -> std::uint32_t {
        return (static_cast<std::uint32_t>(d[o]) << 24) |
               (static_cast<std::uint32_t>(d[o + 1]) << 16) |
               (static_cast<std::uint32_t>(d[o + 2]) << 8) |
               static_cast<std::uint32_t>(d[o + 3]);
    };
    auto be16 = [&](std::size_t o) -> std::uint32_t {
        return (static_cast<std::uint32_t>(d[o]) << 8) |
               static_cast<std::uint32_t>(d[o + 1]);
    };
    if (n >= 24 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') {
        return {be32(16), be32(20)};
    }
    if (n >= 4 && d[0] == 0xFF && d[1] == 0xD8) {
        std::size_t pos = 2;
        while (pos + 9 < n) {
            if (d[pos] != 0xFF) {
                ++pos;
                continue;
            }
            const unsigned char marker = d[pos + 1];
            if (marker == 0xD8 || marker == 0x01 ||
                (marker >= 0xD0 && marker <= 0xD7)) {
                pos += 2;
                continue;
            }
            const std::uint32_t seg_len = be16(pos + 2);
            if (seg_len < 2) {
                break;
            }
            if ((marker >= 0xC0 && marker <= 0xC3) ||
                (marker >= 0xC5 && marker <= 0xC7) ||
                (marker >= 0xC9 && marker <= 0xCB) ||
                (marker >= 0xCD && marker <= 0xCF)) {
                return {be16(pos + 7), be16(pos + 5)};
            }
            pos += 2 + seg_len;
        }
    }
    if (n >= 30 && std::memcmp(d, "RIFF", 4) == 0 &&
        std::memcmp(d + 8, "WEBP", 4) == 0 &&
        std::memcmp(d + 12, "VP8X", 4) == 0) {
        const auto le24 = [&](std::size_t o) -> std::uint32_t {
            return static_cast<std::uint32_t>(d[o]) |
                   (static_cast<std::uint32_t>(d[o + 1]) << 8) |
                   (static_cast<std::uint32_t>(d[o + 2]) << 16);
        };
        return {1u + le24(24), 1u + le24(27)};
    }
    return {0, 0};
}

std::expected<std::vector<jing::AgentMediaDescriptor>, std::string>
prompt_image_attachment(const nlohmann::json &command,
                        jing::SessionStore &store) {
    constexpr std::uint64_t max_image_bytes = 16u * 1024u * 1024u;
    const bool has_artifact = command.contains("image_artifact_id");
    const bool has_path = command.contains("image_path");
    if (!has_artifact && !has_path) {
        return std::vector<jing::AgentMediaDescriptor>{};
    }
    if (has_artifact == has_path) {
        return std::unexpected(
            "prompt 只能指定一个 image_artifact_id 或 image_path");
    }
    std::string artifact_id;
    std::string mime;
    std::pair<std::uint32_t, std::uint32_t> dims{0, 0};
    if (has_artifact) {
        if (const auto head = store.read_artifact(command["image_artifact_id"].get<std::string>(), 0, 65536);
            head.has_value()) {
            dims = image_dimensions_from_bytes(std::string_view(*head));
        }
        if (!command["image_artifact_id"].is_string()) {
            return std::unexpected("image_artifact_id 必须是字符串");
        }
        artifact_id = command["image_artifact_id"].get<std::string>();
        const auto info = store.artifact_info(artifact_id);
        if (!info || info->size == 0 || info->size > max_image_bytes) {
            return std::unexpected("图片 artifact 不存在、为空或超过 16 MiB");
        }
        mime = info->media_type;
    } else {
        if (!command["image_path"].is_string()) {
            return std::unexpected("image_path 必须是字符串");
        }
        const std::string path = command["image_path"].get<std::string>();
        if (path.empty()) {
            return std::unexpected("image_path 不能为空");
        }
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input) {
            return std::unexpected("无法打开图片文件: " + path);
        }
        const auto end = input.tellg();
        if (end <= 0 || static_cast<std::uint64_t>(end) > max_image_bytes) {
            return std::unexpected("图片文件为空或超过 16 MiB");
        }
        std::string bytes(static_cast<std::size_t>(end), '\0');
        input.seekg(0);
        input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!input || static_cast<std::size_t>(input.gcount()) != bytes.size()) {
            return std::unexpected("图片文件读取失败: " + path);
        }
        const auto *data =
            reinterpret_cast<const unsigned char *>(bytes.data());
        if (bytes.size() >= 8 && data[0] == 0x89 && data[1] == 'P' &&
            data[2] == 'N' && data[3] == 'G' && data[4] == 0x0d &&
            data[5] == 0x0a && data[6] == 0x1a && data[7] == 0x0a) {
            mime = "image/png";
        } else if (bytes.size() >= 3 && data[0] == 0xff && data[1] == 0xd8 &&
                   data[2] == 0xff) {
            mime = "image/jpeg";
        } else if (bytes.size() >= 12 && std::memcmp(data, "RIFF", 4) == 0 &&
                   std::memcmp(data + 8, "WEBP", 4) == 0) {
            mime = "image/webp";
        } else {
            return std::unexpected(
                "仅支持 PNG、JPEG、WebP 图片；raw BGRA8 请先编码为 PNG/JPEG");
        }
        auto stored = store.put_artifact(bytes, mime);
        if (!stored) {
            return std::unexpected("图片 artifact 保存失败: " + stored.error());
        }
        artifact_id = stored->id;
        dims = image_dimensions_from_bytes(bytes);
    }
    if (mime != "image/png" && mime != "image/jpeg" && mime != "image/webp") {
        return std::unexpected(
            "模型图片 artifact 需要 image/png、image/jpeg 或 image/webp；raw BGRA8 请先编码");
    }
    jing::AgentMediaDescriptor media;
    media.kind = jing::AgentMediaKind::image;
    media.transport = jing::AgentMediaTransport::artifact;
    media.artifact_id = std::move(artifact_id);
    media.mime = std::move(mime);
    media.width = dims.first;
    media.height = dims.second;
    return std::vector<jing::AgentMediaDescriptor>{std::move(media)};
}

} // namespace jing::app
