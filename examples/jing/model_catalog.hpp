#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace jing {

// DeepSeek `GET /models` 返回的单个模型条目（同时兼容内置兜底目录与 Kimi 静态目录）。
struct ModelCatalogEntry {
    std::string id;
    std::string display_name;
    std::string provider = "deepseek";
    std::uint64_t context_window = 0;
    std::uint64_t max_output_tokens = 0;
    bool supports_image = false;
    std::vector<std::string> effort_levels;
    std::string default_effort;
    std::string system_prompt_update;
    std::string tool_update;
};

// 一次解析得到的不可变模型能力快照（应用层轻量结构，不涉及公共 ABI）。
// context_window 为 0 表示未知（调用方应回退到自己的默认窗口配置）。
struct ResolvedModelProfile {
    std::string model;
    std::string provider = "deepseek";
    std::uint64_t context_window = 0;
    std::uint64_t max_output_tokens = 0;
    bool supports_image = false;
    bool supports_latest_reminder = false;
    bool system_prompt_in_history = true;
    std::string default_effort;
    std::vector<std::string> effort_levels;
    bool from_remote_catalog = false;
};

// 由聊天补全 endpoint 推导 GET /models 地址：
// https://api.deepseek.com/chat/completions -> https://api.deepseek.com/models
// https://api.deepseek.com/v1/chat/completions -> https://api.deepseek.com/v1/models
[[nodiscard]] std::string
models_endpoint_from_chat_url(std::string_view chat_endpoint);

// 生成凭据对应的不可逆缓存分桶键（FNV-1a 64 位哈希十六进制，不含明文 token/key）。
// 同一安装同一凭据恒定；不同 token/key 分桶隔离，支持服务端按账号灰度模型。
[[nodiscard]] std::string
credential_cache_key(std::string_view api_key,
                     std::string_view account_token);

// 判断字符串是否是合法可透传的模型 id（非空、<=128 字节、无空白/控制字符，
// 仅允许字母数字及 _ - . / :）。目录未列出的模型 id 也允许手动透传。
[[nodiscard]] bool is_valid_model_id(std::string_view model);

class ModelCatalog {
public:
    struct Options {
        // 非空时优先作为 GET /models 地址（测试或 JING_MODELS_ENDPOINT 覆盖）。
        std::string models_endpoint_override;
        // 磁盘缓存 JSON 路径；空字符串表示纯内存不读写磁盘。
        std::string cache_file_path;
        // modelsMaxAgeMs：默认 10 分钟 TTL。
        std::chrono::milliseconds max_age{std::chrono::minutes(10)};
        // modelsTimeoutMs：单次拉取超时，默认 5 秒。
        std::uint32_t timeout_ms = 5000;
        // 拉取失败后重试节流，默认 30 秒（避免每帧触发狂刷接口）。
        std::chrono::milliseconds failure_cooldown{std::chrono::seconds(30)};
    };

    ModelCatalog();
    explicit ModelCatalog(Options options);

    static std::vector<ModelCatalogEntry> builtin_deepseek_models();
    static std::vector<ModelCatalogEntry> builtin_kimi_models();

    // 解析 GET /models 的 JSON body 为条目列表；格式不合法返回空 optional 风格
    // （这里用 bool + out 参数区分“服务端返回空列表”与“JSON 解析失败”）。
    static bool parse_models_json(const nlohmann::json &root,
                                  std::vector<ModelCatalogEntry> &out);

    // 当前凭据应使用的 DeepSeek 模型列表：远端缓存非空则用远端，否则内置兜底。
    [[nodiscard]] std::vector<ModelCatalogEntry>
    deepseek_models_for(std::string_view cred_key) const;

    // 菜单模型列表：DeepSeek 模型（远端优先或兜底）+ 内置 Kimi 模型（去重保序）。
    [[nodiscard]] std::vector<ModelCatalogEntry>
    menu_models_for(std::string_view cred_key) const;

    // 是否需要后台刷新：从未成功拉取、缓存已过期（max_age），或失败冷却已结束。
    [[nodiscard]] bool needs_refresh(std::string_view cred_key) const;

    // 同步拉取一次（调用方应放在后台工作线程中调用）。
    // 成功且返回非空列表时更新该凭据缓存并原子写磁盘；
    // 失败（网络错误、非 2xx、解析失败）或空列表保留原缓存不变。
    bool refresh(std::string_view cred_key,
                 std::string_view chat_endpoint,
                 std::string_view api_key,
                 std::string_view account_token,
                 std::string_view client_version = "0.3.0-rc.2",
                 std::function<bool()> cancelled = {});

    [[nodiscard]] std::size_t
    cached_remote_count(std::string_view cred_key) const;

    [[nodiscard]] ResolvedModelProfile
    resolve_profile(std::string_view model,
                    std::string_view cred_key) const;

    void load_from_disk();
    void save_to_disk() const;

private:
    struct CacheEntry {
        std::vector<ModelCatalogEntry> models;
        std::chrono::steady_clock::time_point fetched_steady{};
        std::chrono::steady_clock::time_point last_attempt_steady{};
        std::int64_t fetched_epoch_ms = 0;
        bool attempted = false;
        bool valid = false;
    };

    Options options_;
    mutable std::mutex mutex_;
    std::map<std::string, CacheEntry, std::less<>> cache_;
};

} // namespace jing
