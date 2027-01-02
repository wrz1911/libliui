#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <optional>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "libliui/unix/file.hpp"
#include "libliui/unix/unix.hpp"
#include "agent_media.hpp"
#include "session_inbox.hpp"
#include "deepseek_files.hpp"
#include "file_provider.hpp"
#include "session_store.hpp"
#include "tool_store.hpp"

namespace jing {

struct ModelTurnResult;
class ModelRunner;

enum class PermissionMode {
    read_only,
    workspace_write,
    full_access,
};

inline std::string_view permission_mode_key(PermissionMode mode) noexcept {
    switch (mode) {
    case PermissionMode::read_only:
        return "read_only";
    case PermissionMode::workspace_write:
        return "workspace_write";
    case PermissionMode::full_access:
        return "full_access";
    }
    return "workspace_write";
}

inline std::optional<PermissionMode>
parse_permission_mode(std::string_view key) noexcept {
    if (key == "read_only") {
        return PermissionMode::read_only;
    }
    if (key == "workspace_write") {
        return PermissionMode::workspace_write;
    }
    if (key == "full_access") {
        return PermissionMode::full_access;
    }
    return std::nullopt;
}

// 单次模型请求的结构化传输诊断（应用层内部使用，不进入公共 C ABI）。
// 由真实传输 perform_openai_stream 写入，调用方通过 record_model_diagnostics
// 交给对应 Agent 实例，避免多会话并发共享同一可变诊断状态。
// 模型请求路由与能力统一快照（ARCH-2）：由模型 id、配置 provider 与思考档位统一解析，
// 消除散落的 provider == "kimi" 字符串比较与 fallback 时字段不同步。
struct ModelRouteProfile {
    std::string provider = "deepseek";  // 规范化路由："deepseek" 或 "kimi"
    bool is_kimi = false;
    bool send_user_id = false;           // DeepSeek 顶层 user_id 是否发送
    bool supports_reminder_role = false; // latest_reminder 角色
    bool supports_document_file = false; // DeepSeek file_id 文档引用块
    bool supports_web_tools = false;     // 服务端联网工具
    bool supports_native_title = false;  // 首轮 title.enabled
    std::string reasoning_effort;        // 映射后的思考档位（Kimi 不支持 none 自动提升 low）
};

// 返回 true 仅表示该工具属于经过审计的无副作用纯只读白名单（底层查询自带锁、不触发 Agent emit、
// 不改 Agent 可变成员），可在同一相邻只读批次内并发执行。其余工具一律视为需串行/审批。
[[nodiscard]] bool is_parallel_safe_readonly_tool(std::string_view name);

[[nodiscard]] ModelRouteProfile resolve_model_route(
    std::string_view model, std::string_view configured_provider,
    std::string_view configured_effort = {});

// 结构化模型错误类别（ARCH-3）：传输与 Agent 重试只依据该枚举与 http_status 判断，
// 不再通过扫描人类可读错误文案中的数字或子串猜测控制流。
enum class ModelErrorKind {
    none, cancelled, missing_credential, auth, quota, rate_limit,
    context_length, invalid_request, content_risk, refusal,
    empty_response, invalid_tool_arguments, server, timeout_idle,
    timeout_connect, network, protocol, unknown,
};

struct ModelRequestDiagnostics {
    bool populated = false;
    bool transport_error = false;
    bool idle_timeout = false;
    bool has_retry_after = false;
    int http_status = 0;
    std::uint32_t retry_after_ms = 0;
    std::uint64_t namelookup_us = 0;
    std::uint64_t connect_us = 0;
    std::uint64_t tls_us = 0;
    std::uint64_t ttfb_us = 0;
    std::uint64_t total_us = 0;
    std::uint64_t num_connects = 0;
    std::string request_id;
    std::string trace_id;
    ModelErrorKind error_kind = ModelErrorKind::none;
    std::string error_detail_excerpt;  // 有界错误体/详情摘录（供 UI 展开详情，不用于控制流）
    // 本次请求实际发送的账号 token，仅内存用于防误删匹配，严禁写入日志。
    std::string used_account_token;
};

struct AgentSettings {
    std::string endpoint = "https://api.deepseek.com/chat/completions";
    std::string provider = "deepseek";
    std::string kimi_endpoint =
        "https://api.moonshot.cn/v1/chat/completions";
    std::string kimi_base_url = "https://api.moonshot.cn/v1";
    std::string kimi_api_key;
    // Kimi context cache TTL for repeated request prefixes. 1h keeps a
    // coding session warm across human pauses; 5m is cheaper to write when
    // requests are continuous. Entries are TTL-locked once written.
    std::string kimi_cache_ttl = "1h";
    std::string model = "deepseek-flash";
    std::string reasoning_effort = "high";
    PermissionMode permission_mode = PermissionMode::workspace_write;
    std::filesystem::path workspace_root;
    std::optional<std::filesystem::path> file_workspace_root;
    std::shared_ptr<FileProvider> file_provider;
    std::string account_token;
    std::string account_client_version = "0.3.0-rc.2";
    std::string api_key;
    std::string search_endpoint =
        "https://api.deepseek.com/v1/tools/search";
    std::string fetch_endpoint =
        "https://api.deepseek.com/v1/tools/fetch";
    std::string system_prompt;
    // Total wall-clock timeout for one shell command in milliseconds.
    // 0 means no total limit (the default): long-running builds/downloads
    // stay alive and are controlled with shell_poll/shell_stop. Tools can
    // override per call with timeout_ms.
    std::uint32_t shell_timeout_ms = 0;
    std::uint32_t shell_observe_ms = 2000;
    std::uint32_t shell_poll_wait_ms = 5000;
    std::string tools_dir;
    // 0 derives the history budget from context_window_tokens
    // (context_compaction_threshold_percent * effective bytes per token),
    // subtracting the system prompt and filtered tool schema. A positive
    // value sets an explicit history budget in UTF-8 bytes.
    std::size_t context_byte_budget = 0;
    // Compaction triggers at context_compaction_threshold_percent of the
    // window and folds the kept tail toward context_compaction_target_percent
    // of the window (default 65% -> 25%: lower post-compaction target cuts the
    // cold-cache rebuild cost and pays back much faster in cache re-reads).
    std::uint64_t context_compaction_threshold_percent = 65;
    std::uint64_t context_compaction_target_percent = 25;
    // 0 derives the kept tail from the compaction target watermark. A
    // positive value caps the kept recent bytes.
    std::size_t compaction_keep_recent_bytes = 0;
    bool compaction_enabled = true;
    // In workspace_write mode, shell commands that pass
    // shell_command_read_only() skip the approval prompt. Set false to
    // require approval for every shell command.
    bool readonly_shell_auto_approve = true;
    // Linux Landlock 执行沙箱（ARCH-7）：默认开启（内核 ABI >= 3 可用时生效）。
    // 开启后 read_only 模式 shell 在只读内核沙箱内免审批执行（无需字符串白名单证明）；
    // workspace_write 模式的白名单免审批只读命令进只读内核沙箱（白名单仅作额外收窄而非唯一安全边界），
    // 非白名单命令仍弹审批，批准后走原执行器（保留用户授权写 /tmp 等临时目录的合理预期与全部交互/后台机制）。
    // 设为 false 或内核不支持（ABI < 3）时回退为字符串只读分类器 + 原审批策略。
    bool landlock_sandbox_enabled = true;
    // Per-stream ceiling for buffered shell output that shell_poll has not
    // drained yet. When a command floods stdout/stderr without polling, only
    // the newest bytes are kept and the dropped count is reported. 0 means
    // unlimited.
    std::uint64_t shell_pending_limit_bytes = 1u << 20;
    // cgroup v2 limits applied to local shell jobs: memory.max in bytes and
    // pids.max in tasks. 0 disables that limit; when the current user's
    // cgroup tree is not writable the limits are skipped silently.
    std::uint64_t shell_memory_limit_bytes = 4ull << 30;
    std::uint32_t shell_pids_limit = 512;
    // Offer schedule_timer/cancel_timer/list_timers. The host (the Jing
    // window loop) polls take_due_timer()/next_timer_due_unix_ms() and
    // starts a new turn when a timer is due; without a host that does so
    // the tools are meaningless, hence off by default.
    bool timer_tool = false;
    // Persistence hooks for pending timers (JSON object with next_id and
    // timers[]). The host binds these to SessionStore per session; empty
    // callbacks keep the legacy in-memory-only behavior.
    std::function<std::string(const std::string &session_id)> timer_load;
    std::function<bool(const std::string &session_id, std::string_view value)> timer_save;
    std::function<std::expected<std::string, std::string>(
        const nlohmann::json &)>
        summarize;
    // 用量台账批量写入回调（回合结束/手动压缩结束统一冲刷，记录内携带归属 session_id）。
    std::function<bool(const std::vector<UsageLedgerRecord> &)> record_usage;
    // TL-07：后台 ShellJob 持久化到 jobs 表与历史查询回调（可选，未设置时保持纯内存行为）。
    std::function<std::string(const std::string &request_json,
                              const std::string &session_id,
                              const std::string &job_id)> job_store_create;
    std::function<void(const std::string &store_job_id, bool ok,
                       const std::string &result_json,
                       const std::string &error)> job_store_finish;
    std::function<nlohmann::json(const std::string &session_id,
                                 std::size_t limit)> job_store_recent;
    std::function<std::string(std::string_view, std::string_view,
                              std::size_t, std::int64_t, std::int64_t,
                              std::string_view, std::string_view)>
        search_sessions;
    std::function<std::string(std::string_view, std::string_view,
                              std::size_t)>
        compare_sessions;
    std::function<std::string(std::string_view, std::string_view,
                              std::optional<std::int64_t>,
                              std::optional<std::int64_t>, std::size_t)>
        merge_sessions;
    std::function<std::string(std::string_view, std::uint64_t, std::size_t)>
        read_session;
    std::function<std::string(std::string_view, std::uint64_t,
                              std::uint64_t)>
        read_artifact;
    std::function<std::string(std::string_view, std::string_view,
                              std::int64_t, std::int64_t, std::size_t)>
        search_operations;
    std::function<std::string(std::size_t)> backup_status;
    std::function<std::string()> memory_status;
    std::function<std::string(std::string_view, std::string_view,
                              std::uint64_t, std::size_t)>
        backup_search;
    std::function<std::string(std::uint64_t, std::string_view,
                              std::size_t)>
        backup_inspect;
    std::function<std::string(std::uint64_t, std::uint64_t,
                              std::size_t)>
        backup_compare;
    std::function<std::string(std::uint64_t, std::size_t)>
        recovery_preview;
    std::function<std::string(std::uint64_t,
                              const std::vector<std::string> &, bool,
                              std::string_view)>
        recovery_apply;
    std::function<std::string(std::string_view, std::string_view)>
        backup_run;
    std::function<std::string(std::string_view, std::string_view)>
        goal_tool;
    // Persistent notes shared across sessions (memory_note tool: actions
    // add/list/delete) and the per-session todo list (todo_write /
    // todo_read). Both take the tool name and its raw JSON arguments.
    std::function<std::string(std::string_view, std::string_view)>
        memory_note_tool;
    std::function<std::string(std::string_view, std::string_view)>
        todo_tool;
    std::function<std::string(std::uint64_t, std::string_view)>
        backup_verify;
    std::function<std::string(std::uint64_t, std::string_view)>
        backup_drill;
    std::function<std::string(std::string_view, std::size_t,
                              std::int64_t, std::int64_t)>
        memory_search;
    std::function<std::string(std::uint64_t, std::size_t)>
        operation_context;
    std::function<void(std::string_view, std::string_view,
                       std::string_view)>
        before_tool;
    std::function<std::string(std::string_view)> job_poll;
    std::function<std::string(std::string_view)> job_cancel;
    std::function<std::string(std::string_view)> job_retry;
    std::function<std::string(std::string_view)> check_shell_command;
    std::function<std::string(std::string_view)> check_write_path;
    std::function<std::string()> desktop_control_status;
    std::function<std::string()> desktop_hide_window;
    std::function<std::string()> desktop_restore_window;
    std::function<std::string(std::string_view)> desktop_windows;
    std::function<std::string(std::string_view)> desktop_observe;
    std::function<std::string(std::string_view)> desktop_input;
    std::function<std::string(std::string_view)> desktop_activate_window;
    // Optional per-session/per-turn tool exposure filter. A missing callback
    // exposes every built-in tool; the host can omit irrelevant tool schemas
    // to keep model requests small.
    std::function<bool(std::string_view)> tool_filter;
    // Optional hook for replacing a tool result in model history with a
    // compact preview/reference. The full result is still emitted to the UI
    // and session event log; an empty return keeps the original result.
    std::function<std::string(std::string_view, std::string_view)>
        tool_result_preview;
    // Optional: persist a text blob as an artifact and return its id
    // (empty when storing failed/unavailable). When shell stdout/stderr is
    // truncated to its head+tail, the complete output is saved through this
    // so the result can point at it with artifact_id.
    std::function<std::string(std::string_view, std::string_view)>
        store_artifact;
    // Reserved native multimodal boundary. A future DeepSeek adapter sets
    // model_media + media_encoder; the current text-only loop leaves these
    // empty and does not inject media into requests.
    AgentModelMediaSupport model_media;
    AgentMediaEncoder media_encoder;
    // 图片输入模式（DS-C1）："auto" 按模型目录 input_modalities 自动决定（默认）；
    // "on" 强制发送原生图片（JING_MODEL_IMAGE=1）；"off" 强制全部转文本占位（JING_MODEL_IMAGE=0）。
    std::string image_input_mode = "auto";
    // 可选模型视觉能力查询回调（由 ModelCatalog 提供）；未设置时回退 model_media.native_image。
    std::function<bool(std::string_view model)> image_capability_lookup;
    // OpenAI/DeepSeek image_url detail 档位："high"（默认，实测识别准确）/ "low" / "auto"（不传 detail）。
    std::string image_detail = "high";
    // 单图发送前像素边长预算：默认 1302（总像素 <= 1302^2，对应官方约 1024 token 网格且 <4096 边长限制）。
    std::uint32_t image_max_side = 1302;
    // 分阶量子 offload 高水位与步长：默认 20 张高水位、10 张量子步长（一旦 offload 不回退）。
    std::size_t image_keep_recent_max = 20;
    std::size_t image_offload_quantum = 10;
    // 内联图片原始字节预算（默认 20 MiB，超预算按阶梯释放到 75% 水位）。
    std::uint64_t image_inline_byte_budget = 20ULL * 1024ULL * 1024ULL;
    // 单张图片原始字节硬上限（官方 inline base64 上限 32 MiB）。
    std::uint64_t image_max_single_bytes = 32ULL * 1024ULL * 1024ULL;
    // 允许 desktop_observe 等工具结果图片作为 tool 消息图片输入给视觉模型（默认 true）。
    bool tool_result_images = true;
    // 内置文档解析工具 document_parse（默认开启）：上传本地 PDF/Office/文本到 DeepSeek Files 解析并引用。
    bool document_parse_tool = true;
    // 独立联网问答模式（DS-C4）：只声明服务端联网工具，不与本地工具或 title 混用。
    bool web_chat_mode = false;
    // 文档上传+服务端解析的总 HTTP 超时（默认 300s，覆盖官方上传 120s + 解析 120s 限制）。
    std::uint32_t document_upload_timeout_ms = 300000;
    // Files API 图片上传复用（DS-C2）："auto" 默认优先上传复用 file_id，失败整份请求回退内联；
    // "inline" 强制只用内联 base64 不走 Files API。
    std::string image_file_mode = "auto";
    std::shared_ptr<DeepSeekFileStore> file_store;
    // 每次上传时回调获取最新的 files_base_url 与鉴权凭据快照（支持账号 token 刷新与认证模式切换）。
    std::function<FileUploadConnection()> file_upload_context;
    FileStorePolicy file_store_policy;
    // Execution host recorded into operations.exec_host_* for every tool
    // call. main() sets it to this machine by default and to unixd's
    // identity when --unix-socket routes shell/fs to a daemon.
    ExecHostInfo exec_host;
    // 认证凭据偏好："auto"（账号优先，无账号回退 API key）/ "account"（仅账号）
    // / "api_key"（仅 API Key）。由上层在每次模型请求前按用户设置填入。
    std::string auth_mode = "auto";
    // 稳定的匿名 user_id（[A-Za-z0-9_-] 字符集），DeepSeek 请求顶层发送用于缓存/调度隔离。
    std::string anonymous_user_id;
    std::uint32_t http_timeout_ms = 120000;
    // 模型流式请求不使用 http_timeout_ms 作为总时长上限，而是按数据活性判定：
    // 首字节（含服务端 SSE keep-alive 字节）前最长等待毫秒数，默认 600 秒
    // 对齐官方推理前 10 分钟保活；0 表示不单独限制首字节等待。
    std::uint32_t model_first_byte_timeout_ms = 600000;
    // 收到流字节后相邻字节间的最大空闲毫秒数，只要持续有数据或 keep-alive
    // 到达就不中断长思考/长输出；默认 300 秒。0 表示关闭流空闲超时。
    std::uint32_t model_stream_idle_timeout_ms = 300000;
    // Retry policy for failed model requests: HTTP 408/409/425/429/5xx
    // and transport failures (timeouts, resets) are retried
    // model_retry_limit extra times with exponential backoff starting at
    // model_retry_backoff_ms.
    std::uint32_t model_retry_limit = 2;
    std::uint32_t model_retry_backoff_ms = 800;
    // 本地指数退避单次等待上限（毫秒，默认 15 秒），防止退避左移膨胀到数分钟；
    // 服务端有效 Retry-After 优先于本地退避（并单独封顶 120 秒防呆）。
    std::uint32_t model_retry_max_backoff_ms = 15000;
    // Fallback model names tried in order (after the primary `model` and
    // its retries are exhausted) when a model request still fails. Once a
    // fallback succeeds it stays active for the remaining steps of the
    // current turn; the next turn starts from `model` again.
    std::vector<std::string> fallback_models;
    // 0 means no fixed per-turn step budget. Jing intentionally mirrors the
    // DSH agent-loop model: a turn continues while the model requests tools
    // or steering, until the host stops it. Set a positive value only when
    // running with an explicit policy cap.
    std::size_t max_steps = 0;
    // Per-turn budgets (0 = unlimited, the default).
    //   max_tool_calls_per_turn: total tool executions allowed in one turn.
    //   turn_time_budget_ms: wall-clock budget checked before each step.
    //   turn_token_budget: cumulative prompt+completion tokens per turn,
    //     taken from response usage.
    std::size_t max_tool_calls_per_turn = 0;
    // ARCH-5 只读工具并发度：同一批连续相邻的并发安全只读工具允许最多 N 路并发执行，
    // 但 tool 消息写入 history_ 与 tool_result 事件严格按 tool_calls 原始顺序回写；
    // 写操作/shell/需审批工具严格串行，绝不与并发批重叠（任何时刻最多 1 个审批挂起）。
    // 设为 0 或 1 关闭并发（回退原串行执行）；内部硬上限钳制为 8。
    std::uint32_t readonly_tool_concurrency = 3;
    std::uint64_t turn_time_budget_ms = 0;
    std::uint64_t turn_token_budget = 0;
    // Extra model requests allowed after a HTTP 400 context-length error:
    // compact the history (and halve the history byte budget when nothing
    // is compactable) and retry the same step.
    std::uint32_t context_overflow_retry_limit = 2;
    // 压缩摘要请求的最大输出 token 上限（默认 8192，替代原先硬编码 2048 防止长摘要被截断）。
    std::uint32_t summary_max_tokens = 8192;
    // 首轮从 DeepSeek 原生 title.enabled 拿到免费会话标题时的通知回调（可选，线程安全由调用方保证）。
    std::function<void(std::string_view title)> native_title;
    std::uint64_t context_window_tokens = 1048576;
    // 可选：按当前模型 id 从模型目录解析上下文窗口（token 数）。
    // 返回 0 时回退使用上面的 context_window_tokens 默认值。
    std::function<std::uint64_t(std::string_view model)> context_window_provider;
    // 应用层模型目录保活对象（仅 main/RPC 内部使用，Agent 不解读其内容）。
    std::shared_ptr<void> model_catalog_keepalive;
    std::shared_ptr<void> catalog_refresh_keepalive;
};

enum class AgentEventKind {
    assistant_message,
    assistant_delta,
    reasoning_delta,
    tool_call_delta,
    usage,
    compaction,
    model_started,
    model_retry,
    tool_call,
    tool_output,
    tool_result,
    queued_message,
    turn_cancelled,
    job_finished,
    error,
    turn_finished,
    server_tool,  // 联网问答模式的服务端搜索/网页阅读过程事件
};

struct AgentEvent {
    AgentEventKind kind = AgentEventKind::turn_finished;
    std::string title;
    std::string text;
    nlohmann::json history;
    std::string call_id;
    std::string session_id;
};

using ApprovalFn = std::function<bool(std::string_view command)>;
struct UserQuestionOption {
    std::string label;
    std::string description;
};

struct UserQuestion {
    std::string header;
    std::string question;
    std::vector<UserQuestionOption> options;
    bool allow_free_text = false;
};

struct UserQuestionAnswer {
    bool skipped = false;
    std::string selected;
    // Optional custom answer when UserQuestion::allow_free_text is true.
    std::string text;
};

using QuestionFn =
    std::function<std::optional<UserQuestionAnswer>(const UserQuestion &)>;
using EventFn = std::function<void(AgentEvent event)>;
using ModelFn = std::function<std::expected<nlohmann::json, std::string>(
    const nlohmann::json &request)>;
enum class ModelDeltaKind {
    reasoning,
    content,
    tool_call,
    server_tool,  // DeepSeek 服务端联网工具过程事件（搜索/读网页进度提示）
};
using ModelDeltaFn = std::function<void(ModelDeltaKind, std::string_view)>;
using ShellStream = std::function<bool(bool stderr,
                                       std::string_view chunk)>;
using ShellContinue = std::function<bool()>;

struct ShellControl {
    std::function<std::expected<void, std::string>(std::string_view data,
                                                   bool eof)>
        input;
    std::function<std::expected<void, std::string>(std::string_view signal)>
        signal;
    // Optional: reports the child pid once known. Remote unixd sessions
    // only reveal the pid on the first shell.poll, so the runner calls this
    // to fill job->pid (which otherwise comes from the local spawn).
    std::function<void(std::int32_t pid)> started;
};

struct ShellRequest {
    std::string command;
    std::uint32_t timeout_ms = 30000;
    bool tty = false;
    bool stdin = false;
    int rows = 24;
    int cols = 80;
};

using ShellRunner = std::function<std::expected<
    libliui::native::RunResult, std::string>(
    const ShellRequest &request, ShellStream stream,
    ShellContinue continue_run, ShellControl &control)>;

/*
 * OpenAI-compatible chat-completions request. The caller owns endpoint/model/
 * key settings; this function only performs one HTTP request.
 */
[[nodiscard]] std::expected<nlohmann::json, std::string>
perform_openai(const AgentSettings &settings,
               const nlohmann::json &request);

// 判断 endpoint 是否允许携带 DeepSeek 账号 token（仅 https://*.deepseek.com 或 http 回环）。
[[nodiscard]] bool endpoint_allows_account_token(const std::string &url);

// 判断模型是否支持 latest_reminder 角色（线上实测仅 deepseek-flash 系支持，
// deepseek-v4-pro 返回 HTTP 400 unavailable）。
[[nodiscard]] bool model_supports_latest_reminder(std::string_view model);

// 判断模型是否支持首轮原生 title.enabled（线上实测仅 deepseek-flash 支持，
// deepseek-v4-pro 返回 400 提示 title generation feature unavailable）。
[[nodiscard]] bool model_supports_native_title(std::string_view model);

// 服务端联网工具（deepseek_web_search / deepseek_read_url）支持模型白名单（官方指定 deepseek-flash）。
[[nodiscard]] bool model_supports_web_chat_tools(std::string_view model);

// 按单边像素预算计算等比缩放后的目标尺寸（绝不放大，结果 <= max_side）。
[[nodiscard]] std::pair<std::uint32_t, std::uint32_t>
image_budget_dimensions(std::uint32_t w, std::uint32_t h,
                        std::uint32_t max_side);

[[nodiscard]] std::expected<nlohmann::json, std::string>
perform_openai_stream(const AgentSettings &settings,
                      const nlohmann::json &request,
                      const ModelDeltaFn &on_delta,
                      std::function<bool()> cancelled = {},
                      ModelRequestDiagnostics *diagnostics = nullptr);

// 由 HTTP 状态码 + 响应体 JSON error.code/type 结构化字段推导错误类别（不扫描数字字符）。
// 解析响应头中的 Retry-After（支持数字秒及 IMF-fixdate/RFC850/asctime HTTP-date），范围 [0, 120000] ms。
[[nodiscard]] std::optional<std::uint32_t>
parse_retry_after_header_ms(std::string_view headers);

[[nodiscard]] ModelErrorKind classify_model_error(
    int http_status, std::string_view response_body,
    bool transport_error = false, bool idle_timeout = false,
    bool cancelled = false);

// 回退文本分类器与结构化诊断重试判定（ModelRunner 与 Agent 共用，ARCH-5 提升为内部共享链接符号）。
[[nodiscard]] bool model_error_context_overflow(std::string_view error);
[[nodiscard]] bool model_error_retryable(std::string_view error);
[[nodiscard]] bool model_error_retryable_diag(
    const std::string &error, const ModelRequestDiagnostics &diag);

// 结构化错误是否值得重试（402 余额不足 quota、401 auth、普通 400 invalid_request 不盲目重试）。
[[nodiscard]] bool model_error_kind_retryable(ModelErrorKind kind,
                                              int http_status = 0);

/*
 * Conservative read-only shell command classifier used by workspace_write
 * mode to skip the approval prompt for inspection commands. Only
 * allowlisted programs (ls/cat/rg/git status/...), pipelines and && / || / ;
 * chains are accepted; redirection, command substitution, backgrounding,
 * subshells and write/exec flags (find -delete/-exec, sed -i, sort -o,
 * git --output, rg --pre, ...) are rejected.
 */
[[nodiscard]] bool shell_command_read_only(std::string_view command);

/*
 * True when this process can create child cgroups under the delegated
 * cgroup v2 tree (used by shell_memory_limit_bytes / shell_pids_limit).
 */
[[nodiscard]] bool shell_cgroup_supported();

/*
 * Extract the text of a compaction summary response. Rejects malformed
 * responses, truncated replies (finish_reason "length"), content-filtered
 * replies, and empty content so a partial summary is never committed to
 * history.
 */
[[nodiscard]] std::expected<std::string, std::string>
summary_response_text(const nlohmann::json &response);

/*
 * Synchronous minimal Agent loop. It is intended to run on a worker thread;
 * the UI must marshal events and approvals to its own thread.
 */
class Agent {
public:
    Agent(AgentSettings settings, ModelFn model, ApprovalFn approval,
          EventFn event, ShellRunner shell = {},
          QuestionFn question = {});

    Agent(const Agent &) = delete;
    Agent &operator=(const Agent &) = delete;
    ~Agent();

    [[nodiscard]] bool run_turn(std::string_view wish);
    [[nodiscard]] bool run_turn_with_media(
        std::string_view wish,
        std::vector<AgentMediaDescriptor> media);
    // Manual /compact entry: uses the current context budget and target
    // watermark, and works even when automatic compaction is disabled.
    [[nodiscard]] bool compact_now();
    // 加载指定会话（默认当前绑定会话）的持久化定时器：只替换该会话桶，保留其它会话已驻留桶。
    void reload_timers(std::string_view session_id = {});
    void set_session_id(std::string_view session_id);
    [[nodiscard]] std::string current_session_id() const;
    // M1：优先取本回合 active_turn_sid_，空则回退 current_session_id()。

    void request_abort();
    void cancel() noexcept;
    void stop_all_shells();
    [[nodiscard]] const std::shared_ptr<FileProvider> &
    file_provider() const noexcept {
        return file_provider_;
    }
    [[nodiscard]] bool abort_requested() const noexcept {
        return abort_requested_.load();
    }
    [[nodiscard]] bool stop_requested() const noexcept {
        return cancelled_.load() || abort_requested_.load();
    }
    [[nodiscard]] bool cancelled() const noexcept {
        return cancelled_.load();
    }
    [[nodiscard]] bool turn_loop_active() const noexcept {
        return turn_loop_active_.load(std::memory_order_relaxed);
    }
    // R12：供宿主（RPC 主循环）在 spawn worker 线程前同步标记回合循环已开始。
    void mark_turn_loop_starting() noexcept {
        turn_loop_active_.store(true, std::memory_order_relaxed);
    }
    [[nodiscard]] nlohmann::json history() const {
        std::lock_guard<std::recursive_mutex> lock(history_mutex_);
        return history_;
    }
    void record_model_diagnostics(const ModelRequestDiagnostics &d) {
        last_model_diagnostics_ = d;
    }
    bool set_history(const nlohmann::json &history);
    void set_last_prompt_tokens(std::uint64_t tokens) {
        std::lock_guard<std::recursive_mutex> lock(history_mutex_);
        last_prompt_tokens_ = tokens;
    }
    [[nodiscard]] std::uint64_t last_prompt_tokens() const {
        std::lock_guard<std::recursive_mutex> lock(history_mutex_);
        return last_prompt_tokens_;
    }
    // 恢复按会话持久化的裁剪窗口起点与字节/token 校准系数（在 set_history
    // 加载持久化 history 后调用）。起点会归一化到不落在孤儿工具结果上的
    // 合法位置，越界或 0 则回到完整窗口起点。
    void restore_context_window_cursor(std::size_t prefix_start,
                                       double bytes_per_token);
    [[nodiscard]] std::size_t context_prefix_start() const {
        std::lock_guard<std::recursive_mutex> lock(history_mutex_);
        return context_prefix_start_;
    }
    [[nodiscard]] double context_bytes_per_token() const {
        std::lock_guard<std::recursive_mutex> lock(history_mutex_);
        return context_bytes_per_token_;
    }
    void set_model(std::string model) {
        if (!model.empty()) {
            settings_.model = std::move(model);
        }
    }
    void set_provider(std::string provider) {
        settings_.provider = std::move(provider);
    }
    void set_kimi_api_key(std::string key) {
        settings_.kimi_api_key = std::move(key);
    }
    [[nodiscard]] const std::string &provider() const noexcept {
        return settings_.provider;
    }
    [[nodiscard]] const std::string &kimi_api_key() const noexcept {
        return settings_.kimi_api_key;
    }
    void set_reasoning_effort(std::string effort) {
        if (!effort.empty()) {
            settings_.reasoning_effort = std::move(effort);
        }
    }
    void set_web_chat_mode(bool enabled) {
        settings_.web_chat_mode = enabled;
    }
    [[nodiscard]] bool web_chat_mode() const noexcept {
        return settings_.web_chat_mode;
    }
    void set_permission_mode(PermissionMode mode) {
        settings_.permission_mode = mode;
    }
    void set_workspace_root(std::filesystem::path root);
    void apply_timeout_overrides(const AgentSettings &src);
    void set_account_token(std::string token) {
        settings_.account_token = std::move(token);
    }
    [[nodiscard]] std::size_t running_shell_job_count() const;
    bool enqueue_message(std::string message);
    // M3：绑定每会话共享 SessionInbox（RPC/GUI 共享同一收件箱存储真源）。
    void set_session_inbox(std::shared_ptr<SessionInbox> inbox);
    [[nodiscard]] std::shared_ptr<SessionInbox> session_inbox() const;
    std::vector<std::string> take_pending_messages();

    // 本回合每一次模型 HTTP 尝试的诊断快照（按尝试顺序记录，含成功、重试与最终失败；
    // 其中的 used_account_token 在保存时已清空，绝不随历史/日志持久化）。
    // 将请求副本中的 media 字段按当前模型视觉能力编码为 image_url content parts
    // （或文本占位与量子 offload），不修改持久化历史本身。
    [[nodiscard]] std::expected<void, std::string>
    encode_media_messages(nlohmann::json &messages,
                          const std::string &model = {});

    // 读取本地文档（PDF/Office/文本/表格/电子书）上传到 DeepSeek Files API 解析并返回
    // kind=file 的 AgentMediaDescriptor（metadata 含 file_id/filename/purpose，原始文件字节另存本地 artifact）。
    [[nodiscard]] std::expected<AgentMediaDescriptor, std::string>
    prepare_document_media(std::string_view file_path,
                           std::string_view purpose = "auto");

    [[nodiscard]] const std::vector<ModelRequestDiagnostics> &
    last_turn_attempts() const {
        return turn_attempts_;
    }
    [[nodiscard]] const std::string &model() const noexcept {
        return settings_.model;
    }
    [[nodiscard]] const std::string &reasoning_effort() const noexcept {
        return settings_.reasoning_effort;
    }
    [[nodiscard]] PermissionMode permission_mode() const noexcept {
        return settings_.permission_mode;
    }
    [[nodiscard]] const std::filesystem::path &
    workspace_root() const noexcept {
        return settings_.workspace_root;
    }

    [[nodiscard]] const ExecHostInfo &exec_host() const noexcept {
        return settings_.exec_host;
    }

    // Lightweight snapshot of a shell job for the UI job view and the
    // agency world; shell_job_snapshot() returns these in job-id order.
    struct ShellJobInfo {
        std::string id;
        std::string command;
        std::int32_t pid = 0;
        bool tty = false;
        bool finished = false;
        bool background = false;
        bool stop_requested = false;
        std::int64_t started_unix_ms = 0;
        std::uint64_t pending_stdout_bytes = 0;
        std::uint64_t pending_stderr_bytes = 0;
        std::int32_t exit_code = 0;
        bool has_exit_code = false;
    };
    [[nodiscard]] std::vector<ShellJobInfo> shell_job_snapshot();
    // Ask a running job to stop without waiting for it (safe on the UI
    // thread); returns false for an unknown job id.
    bool request_stop_job(std::string_view job_id);
    // FE-09 右栏终端卡片 PTY 输入行使用的 public 转发（内部复用 shell_input 校验与写入）。
    [[nodiscard]] std::string write_shell_input(std::string_view job_id,
                                               std::string_view data);
    // Re-run one historical shell command from the operation ledger only
    // when it is on the read-only allowlist and would not prompt for
    // approval. Safe for the UI thread; no operation/ledger row is created.
    [[nodiscard]] std::string
    replay_read_only_command(std::string_view command);

    // One-shot timer scheduled by the schedule_timer tool. The host removes
    // a due timer with take_due_timer() and starts a fresh turn using its
    // prompt text.
    struct Timer {
        std::string id;
        std::string prompt;
        std::int64_t due_unix_ms = 0;
        std::int64_t every_ms = 0;
        // Number of future deliveries left; 0 means unlimited (periodic
        // timers only). One-shot timers use 1.
        std::uint64_t remaining_runs = 1;
        bool paused = false;
        std::string session_id;
    };
    [[nodiscard]] std::optional<Timer> take_due_timer(
        std::int64_t now_unix_ms);
    [[nodiscard]] std::optional<std::int64_t>
    next_timer_due_unix_ms() const;
    [[nodiscard]] std::size_t pending_timer_count() const;

private:
    struct ShellJob;
    struct WatchJob;
    bool job_belongs_to_current_session(
        const std::shared_ptr<ShellJob> &job) const;

    void emit(AgentEventKind kind, std::string title, std::string text,
              nlohmann::json history = {},
              std::string call_id = {},
              std::string session_id = {}) const;
    [[nodiscard]] bool run_turn_impl(
        std::string_view wish,
        const std::vector<AgentMediaDescriptor> &media,
        std::string_view turn_req_id);
    // 执行一轮 assistant 消息携带的全部 tool_calls（ARCH-5 从 run_turn_impl 拆出）：
    // 相邻白名单只读工具并发执行、按原始顺序落历史；其余工具原串行语义执行。
    // 返回 true 继续下一 step，返回 false 终止整个 run_turn_impl。
    [[nodiscard]] bool execute_tool_calls(
        const nlohmann::json &tool_calls, std::string_view finish_reason,
        std::size_t &turn_tool_calls, std::uint32_t &length_tool_skips);
    [[nodiscard]] bool run_web_chat_turn_impl(
        std::string_view wish,
        const std::vector<AgentMediaDescriptor> &media);
    [[nodiscard]] std::string run_tool(std::string_view name,
                                       std::string_view arguments,
                                       std::string_view call_id);
    [[nodiscard]] std::string run_shell(std::string_view arguments);
    [[nodiscard]] std::string shell_tty(std::string_view arguments);
    [[nodiscard]] std::string poll_shell(std::string_view arguments);
    [[nodiscard]] std::string stop_shell(std::string_view arguments);
    [[nodiscard]] std::string shell_input(std::string_view arguments);
    [[nodiscard]] std::string shell_signal(std::string_view arguments);
    [[nodiscard]] std::string list_shell_jobs(std::string_view arguments);
    [[nodiscard]] std::string fs_open(std::string_view arguments);
    [[nodiscard]] std::string fs_edit(std::string_view arguments);
    [[nodiscard]] std::string fs_read(std::string_view arguments);
    [[nodiscard]] std::string fs_write(std::string_view arguments);
    [[nodiscard]] std::string fs_truncate(std::string_view arguments);
    [[nodiscard]] std::string fs_stat(std::string_view arguments);
    [[nodiscard]] std::string fs_close(std::string_view arguments);
    [[nodiscard]] std::string fs_list(std::string_view arguments);
    [[nodiscard]] std::string fs_sync(std::string_view arguments);
    [[nodiscard]] std::string fs_watch(std::string_view arguments);
    [[nodiscard]] std::string fs_watch_poll(std::string_view arguments);
    [[nodiscard]] std::string fs_watch_close(std::string_view arguments);
    [[nodiscard]] std::string fs_watch_list(std::string_view arguments);
    [[nodiscard]] std::string schedule_timer(std::string_view arguments);
    [[nodiscard]] std::string update_timer(std::string_view arguments);
    [[nodiscard]] std::string cancel_timer(std::string_view arguments);
    [[nodiscard]] std::string list_timers(std::string_view arguments);
    [[nodiscard]] std::string process_list(std::string_view arguments);
    [[nodiscard]] std::string process_inspect(std::string_view arguments);
    [[nodiscard]] std::string process_tree(std::string_view arguments);
    [[nodiscard]] std::string tool_create(std::string_view arguments);
    [[nodiscard]] std::string tool_update(std::string_view arguments);
    [[nodiscard]] std::string tool_rollback(std::string_view arguments);
    [[nodiscard]] std::string tool_test(std::string_view arguments);
    [[nodiscard]] std::string tool_list(std::string_view arguments);
    [[nodiscard]] std::string tool_inspect(std::string_view arguments);
    [[nodiscard]] std::string session_search(std::string_view arguments);
    [[nodiscard]] std::string session_compare(std::string_view arguments);
    [[nodiscard]] std::string session_merge(std::string_view arguments);
    [[nodiscard]] std::string session_read(std::string_view arguments);
    [[nodiscard]] std::string artifact_read(std::string_view arguments);
    [[nodiscard]] std::string operation_search(std::string_view arguments);
    [[nodiscard]] std::string journal_query(std::string_view arguments);
    [[nodiscard]] std::string backup_status(std::string_view arguments);
    [[nodiscard]] std::string memory_status(std::string_view arguments);
    [[nodiscard]] std::string backup_search(std::string_view arguments);
    [[nodiscard]] std::string backup_inspect(std::string_view arguments);
    [[nodiscard]] std::string backup_compare(std::string_view arguments);
    [[nodiscard]] std::string recovery_preview(std::string_view arguments);
    [[nodiscard]] std::string recovery_apply(std::string_view arguments,
                                             std::string_view call_id);
    [[nodiscard]] std::string backup_run(std::string_view arguments,
                                         std::string_view call_id);
    [[nodiscard]] std::string backup_verify(std::string_view arguments,
                                            std::string_view call_id);
    [[nodiscard]] std::string backup_drill(std::string_view arguments,
                                           std::string_view call_id);
    [[nodiscard]] std::string memory_search(std::string_view arguments);
    [[nodiscard]] std::string operation_context(std::string_view arguments);
    [[nodiscard]] std::string job_poll(std::string_view arguments);
    [[nodiscard]] std::string job_cancel(std::string_view arguments);
    [[nodiscard]] std::string job_retry(std::string_view arguments);
    [[nodiscard]] std::string kimi_batch(std::string_view arguments);
    [[nodiscard]] std::string memory_note(std::string_view arguments);
    [[nodiscard]] std::string todo_write(std::string_view arguments);
    [[nodiscard]] std::string todo_read(std::string_view arguments);
    [[nodiscard]] std::string web_search(std::string_view arguments);
    [[nodiscard]] std::string web_fetch(std::string_view arguments);
    [[nodiscard]] std::string document_parse(std::string_view arguments);
    [[nodiscard]] std::string ask_user_question(
        std::string_view arguments);
    [[nodiscard]] std::string desktop_control_status(
        std::string_view arguments);
    [[nodiscard]] std::string desktop_hide_window(
        std::string_view arguments);
    [[nodiscard]] std::string desktop_restore_window(
        std::string_view arguments);
    [[nodiscard]] std::string desktop_windows(
        std::string_view arguments);
    [[nodiscard]] std::string desktop_observe(
        std::string_view arguments);
    [[nodiscard]] std::string desktop_input(
        std::string_view arguments);
    [[nodiscard]] std::string desktop_activate_window(
        std::string_view arguments);
    [[nodiscard]] bool compact_context(
        std::size_t budget, const std::string &model = {},
        bool minimal_keep = false, bool force = false);
    std::vector<std::string> take_queued_messages();
    bool append_pending_messages();
    void emit_turn_cancelled() const;
    void persist_timers_for(std::string_view session_id) const;
    [[nodiscard]] std::string effective_session_id() const;
    [[nodiscard]] std::string run_self_tool(const SelfTool &tool,
                                            std::string_view arguments);
    [[nodiscard]] std::string run_tool_script(
        const SelfTool &tool, const std::filesystem::path &script,
        std::string_view arguments);
    [[nodiscard]] std::shared_ptr<ShellJob>
    find_job(std::string_view id);
    [[nodiscard]] std::vector<std::string> running_job_ids();
    void stop_current_turn_shells();
    void mark_background_jobs();
    void cleanup_jobs();
    void reap_idle_jobs();
    void cleanup_files();
    void record_usage_attempt(const ModelTurnResult &res,
                              const std::string &model,
                              const std::string &kind);
    void flush_usage_ledger();
    void cleanup_tool_runs();
    void cleanup_watches();
    nlohmann::json builtin_dynamic_tools();
    bool is_builtin_tool_name(std::string_view name);
    nlohmann::json dynamic_tools();
    nlohmann::json context_history(bool &truncated, std::size_t budget,
                                   std::size_t *out_bytes = nullptr);
    void refresh_history_bytes();
    void append_history_message(nlohmann::json message);
    [[nodiscard]] std::size_t history_message_bytes(
        std::size_t index) const;
    [[nodiscard]] bool within_workspace(std::string_view path) const;
    [[nodiscard]] std::optional<std::string>
    workspace_anchor_root() const;

    AgentSettings settings_;
    ModelFn model_;
    ApprovalFn approval_;
    QuestionFn question_;
    EventFn event_;
    ShellRunner shell_;
    std::shared_ptr<FileProvider> file_provider_;
    mutable std::mutex event_mutex_;
    mutable std::mutex inbox_mutex_;
    std::shared_ptr<SessionInbox> owned_inbox_;
    std::shared_ptr<SessionInbox> shared_inbox_;
    [[nodiscard]] std::shared_ptr<SessionInbox> active_inbox() const;
    nlohmann::json history_ = nlohmann::json::array();
    // Immutable image artifacts resolved for request copies. History retains
    // artifact references only; raw/base64 bytes stay in this bounded cache.
    std::map<std::string, AgentMediaDescriptor> media_cache_;
    // 已生成的最终图片 part 缓存（key 含 detail/尺寸预算），保证跨请求字节完全一致。
    std::map<std::string, nlohmann::json> media_part_cache_;
    // 已按分阶量子水位 offload 的图片 artifact_id（单调不回退，保护前缀缓存）。
    std::set<std::string> offloaded_images_;
    // 原始图片字节大小缓存（用于内联总字节预算估算，避免每次重解码）。
    std::map<std::string, std::uint64_t> image_raw_sizes_;
    // 本次模型请求实际使用的 file_id 映射（content_key -> file_id）与对应 scope，供 stale 失效重试。
    std::vector<std::pair<std::string, std::string>> last_request_file_ids_;
    // document_parse 工具暂存的已解析文档 media，待当前工具结果全部配对后统一作为 user 附件消息入历史。
    std::vector<nlohmann::json> pending_document_media_;
    std::string last_file_upload_scope_;
    [[nodiscard]] bool
    should_use_native_images(const std::string &model) const;
    // Serialized byte estimate per history message (safe_dump size + 8),
    // kept in sync by append_history_message()/refresh_history_bytes():
    // walking the whole history and re-dumping every message on each step
    // was repeated multi-MB serialization.
    std::vector<std::size_t> history_bytes_;
    // Start index of the stable context prefix chosen by the previous
    // context_history() call: kept until the suffix exceeds the budget so
    // the request prefix does not slide one message per step.
    std::size_t context_prefix_start_ = 0;
    // Bytes per token, calibrated from usage responses (request bytes /
    // prompt_tokens); used to derive the history byte budget.
    double context_bytes_per_token_ = 3.0;
    std::size_t last_request_bytes_ = 0;
    std::uint64_t last_prompt_tokens_ = 0;
    [[nodiscard]] std::uint64_t effective_context_window() const;

    ModelRequestDiagnostics last_model_diagnostics_;
    std::vector<ModelRequestDiagnostics> turn_attempts_;
    std::size_t turn_failed_attempts_ = 0;
    std::atomic_bool cancelled_{false};
    mutable std::atomic_bool turn_loop_active_{false};
    mutable std::mutex approval_label_mutex_;
    std::string pending_tool_approval_label_;
    mutable std::mutex dynamic_tools_cache_mutex_;
    nlohmann::json cached_self_tools_segment_;
    std::uint64_t cached_self_tools_rev_ = 0;
    bool self_tools_segment_cached_ = false;
    std::atomic<ModelRunner *> active_runner_{nullptr};
    mutable std::mutex active_runner_mu_;
    std::atomic_bool abort_requested_{false};
    std::atomic<std::uint64_t> current_turn_{0};
    mutable std::mutex jobs_mutex_;
    std::map<std::string, std::shared_ptr<ShellJob>> jobs_;
    std::uint64_t next_job_id_ = 1;
    std::map<std::string, std::shared_ptr<WatchJob>> watches_;
    std::uint64_t next_watch_id_ = 1;
    mutable std::recursive_mutex history_mutex_;
    mutable std::mutex timers_mutex_;
    std::vector<Timer> timers_;
    std::set<std::string> loaded_timer_sessions_;
    std::uint64_t next_timer_id_ = 1;
    // 纯叶子锁：files_mutex_ 内只做 shared_ptr 查找/拷贝与 map 增删，绝不持锁做 IO 或调外部回调。
    mutable std::mutex ledger_mutex_;
    std::vector<UsageLedgerRecord> pending_ledger_;
    mutable std::mutex sum_usage_mutex_;
    std::uint64_t sum_prompt_inc_ = 0;
    std::uint64_t sum_completion_inc_ = 0;
    std::uint64_t sum_cached_inc_ = 0;
    mutable std::mutex files_mutex_;
    std::map<std::string, std::shared_ptr<FileHandle>> files_;
    std::map<std::string, std::string> file_handle_paths_;
    std::uint64_t next_file_id_ = 1;
    mutable std::mutex session_id_mutex_;
    std::string session_id_;
    // M1：回合入口固定的不可变归属 sid（run_turn_with_media 期间非空），
    // emit 与台账优先使用它，防止回合中途视图切换导致归属漂移。
    std::string active_turn_sid_;
    std::optional<ToolStore> tool_store_;
    std::string tool_store_error_;
    std::vector<std::filesystem::path> tool_run_files_;
    std::uint64_t next_tool_run_id_ = 1;
};

} // namespace jing
