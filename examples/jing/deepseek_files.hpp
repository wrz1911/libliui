#pragma once

// DeepSeek Files API 客户端与本地 file_id 复用索引（景应用层内部模块，不进公共 ABI）。
// 参考 DSH llm-deepseek file-store/files-api 策略并按 OpenAI 兼容 /files 端点实现：
// - multipart 表单 purpose/expires_after 字段严格排在 file 字段之前；
// - file_id 缓存按 scope（files_base_url + 凭据哈希）与 content_key（SHA-256 内容哈希 + purpose）隔离；
// - 默认请求 7 天有效期，本地复用到期前 1 小时主动刷新重传；
// - singleflight 合并同一 (scope, content_key) 的并发上传；
// - 配额错误只清理本地索引记录过且文件名以 "jing-" 开头的最旧自有文件；
// - 429 遵循 Retry-After 有限重试；连续上传超时触发 1,2,4,8... 指数退避跳过回退内联。

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace jing {

struct FileUploadConnection {
    std::string files_base_url;  // 例如 https://api.deepseek.com 或 .../files；支持 JING_FILES_ENDPOINT 覆盖
    std::string api_key;
    std::string account_token;
    std::string client_version = "0.3.0-rc.2";
};

struct FileStorePolicy {
    std::uint32_t expires_after_seconds = 7 * 24 * 3600;  // 默认 7 天（合法范围 3600..2592000 秒）
    std::uint32_t refresh_margin_seconds = 3600;          // 到期前 1 小时主动刷新重传
    std::size_t quota_cleanup_batch = 50;                 // 每次配额恢复最多删除的自有旧文件数
    std::uint32_t upload_timeout_ms = 30000;              // 单次上传 HTTP 超时（默认 30s）
    std::uint32_t upload_max_retries = 2;                 // 额外重试上限（不含首次尝试）
    std::uint32_t upload_retry_delay_ms = 1000;           // 429 未带 Retry-After 时的默认等待毫秒
    std::uint32_t max_consecutive_timeouts_for_backoff = 2;  // 连续传输超时达到该次数后启动跳过退避
};

struct FileRecord {
    std::string scope;
    std::string content_key;
    std::string file_id;
    std::string filename;
    std::uint64_t bytes = 0;
    std::int64_t created_at_epoch_ms = 0;
    std::int64_t expires_at_epoch_ms = 0;
    std::string purpose = "user_data";
};

struct EnsureFileResult {
    bool ok = false;
    bool uploaded = false;
    bool recovered_from_remote_list = false;  // 上传响应中断后通过 GET /files 查重认领（未重复上传计费）
    FileRecord record;
    std::string error;
};

[[nodiscard]] std::string infer_file_purpose(std::string_view filename,
                                             std::string_view mime = {},
                                             std::string_view requested = "auto");

[[nodiscard]] std::string document_mime_for_filename(std::string_view filename);

[[nodiscard]] std::uint64_t max_upload_bytes_for_purpose(std::string_view purpose,
                                                         std::string_view filename);

[[nodiscard]] bool validate_document_file_input(
    std::string_view path, std::string_view requested_purpose,
    std::string &effective_purpose_out, std::uint64_t &size_out,
    std::string &error_out);

[[nodiscard]] std::string owned_remote_filename(std::string_view filename,
                                                std::string_view fallback_key);

[[nodiscard]] std::string sha256_hex(std::string_view data);

[[nodiscard]] std::string files_base_url_from_chat(std::string_view chat_endpoint,
                                                   std::string_view override_base = {});

[[nodiscard]] std::string file_scope_key(std::string_view files_base_url,
                                         std::string_view api_key,
                                         std::string_view account_token);

[[nodiscard]] std::string content_key_for(std::string_view bytes,
                                          std::string_view purpose);

// 构造 multipart/form-data body：expires_after[anchor]、expires_after[seconds]、purpose 均先于 file。
[[nodiscard]] std::string build_files_multipart(
    std::string_view purpose, std::string_view filename, std::string_view mime,
    std::string_view file_bytes, std::uint32_t expires_after_seconds,
    std::string &out_boundary);

// 配额错误判定（按 error.code/type/message 组合 detail 中的关键词识别，与 DSH 一致）。
[[nodiscard]] bool is_files_quota_error(int http_status, std::string_view detail);

// 模型请求报“file_id 不存在/过期/无效”判定（用于触发本地缓存失效与单次重传）。
[[nodiscard]] bool is_stale_file_id_error(int http_status, std::string_view detail);

class DeepSeekFileStore {
public:
    explicit DeepSeekFileStore(std::string cache_file_path = {});
    ~DeepSeekFileStore() = default;

    DeepSeekFileStore(const DeepSeekFileStore &) = delete;
    DeepSeekFileStore &operator=(const DeepSeekFileStore &) = delete;

    void load_from_disk();
    void save_to_disk() const;

    // 仅查询本地有效缓存（考虑到期前 refresh_margin 提前刷新策略），不发网络请求。
    [[nodiscard]] bool lookup_valid(const std::string &scope,
                                    const std::string &content_key,
                                    std::int64_t now_ms,
                                    const FileStorePolicy &policy,
                                    FileRecord &out) const;

    [[nodiscard]] EnsureFileResult ensure_uploaded(
        const FileUploadConnection &conn, std::string_view bytes,
        std::string_view mime, std::string_view filename,
        std::string_view purpose = "user_data",
        const FileStorePolicy &policy = {},
        std::function<bool()> cancelled = {},
        std::function<std::int64_t()> now_ms_fn = {});

    // 连续上传超时后的指数退避跳过判断；若返回 true 应跳过本次上传走内联回退。
    bool should_skip_upload_by_backoff(const std::string &scope);

    // 模型请求报 stale file_id 后使本地映射失效：错误文本点名具体 file_id 时只失效那些，否则失效候选全部。
    void invalidate_rejected_files(
        const std::string &scope,
        const std::vector<std::pair<std::string, std::string>> &candidates,
        std::string_view error_detail);

    // 配额恢复：只删除本地索引记录过且文件名带 "jing-" 前缀的最旧 max_count 个文件（远端 404 也清理本地记录）。
    std::size_t reclaim_oldest_owned(
        const FileUploadConnection &conn, const std::string &scope,
        std::size_t max_count, std::function<bool()> cancelled = {});

    [[nodiscard]] std::size_t local_record_count(const std::string &scope) const;

    [[nodiscard]] std::vector<FileRecord> list_remote_files(
        const FileUploadConnection &conn, std::string_view purpose_filter = {},
        int max_pages = 3, std::function<bool()> cancelled = {});

    // 文档上传+解析专用（防重复计费）：本地缓存命中直接复用；本地未命中最多发 1 次上传
    // （仅 429 可额外重试至多 1 次），超时/断流/408/5xx 模糊失败绝不盲目重传，而是调用 GET /files
    // 按文件名+字节数+时间窗口查重认领已落盘的 file_id，认领不到才返回失败。
    [[nodiscard]] EnsureFileResult ensure_parsed_document_uploaded(
        const FileUploadConnection &conn, std::string_view bytes,
        std::string_view mime, std::string_view filename,
        std::string_view purpose = "text_recognition",
        const FileStorePolicy &policy = {},
        std::function<bool()> cancelled = {});

private:
    struct InFlight;
    struct ScopeBackoff {
        std::uint32_t consecutive_timeouts = 0;
        std::uint64_t skip_interval = 0;
        std::uint64_t remaining_skips = 0;
    };

    EnsureFileResult do_ensure_uploaded(
        const FileUploadConnection &conn, std::string_view bytes,
        std::string_view mime, std::string_view filename,
        std::string_view purpose, const FileStorePolicy &policy,
        const std::string &scope, const std::string &content_key,
        std::function<bool()> cancelled,
        const std::function<std::int64_t()> &now_fn);

    bool parse_and_commit_upload(const std::string &scope,
                                 const std::string &content_key,
                                 std::uint64_t expected_bytes,
                                 std::string_view filename,
                                 std::string_view purpose,
                                 std::uint32_t expires_sec,
                                 const std::string &response_body,
                                 std::int64_t now_ms,
                                 FileRecord &out_rec,
                                 std::string &err);

    void note_upload_success(const std::string &scope);
    void note_upload_timeout(const std::string &scope, const FileStorePolicy &policy);

    std::string cache_file_path_;
    mutable std::mutex mutex_;
    std::map<std::string, FileRecord> records_;  // key = scope + "\n" + content_key
    std::map<std::string, std::shared_ptr<InFlight>> inflight_;
    std::map<std::string, ScopeBackoff> backoffs_;
};

} // namespace jing
