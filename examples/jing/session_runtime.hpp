#pragma once
// M4 独立 TU：SessionRuntime 固定执行槽位与 SessionRuntimeManager。
// - 每个 SessionRuntime 固定不可变 session_id、独占 Agent、独占 SessionInbox 与专属工作循环线程；
// - 切 UI 视图绝不触碰它；不同 SessionRuntime 之间真并行执行模型回合；
// - 并发槽位由 SessionRuntimeManager 的 permit 信号量严格控制（active_turns <= max_parallel）；
// - 超上限回合在目标会话 SessionInbox 有界队列 FIFO 排队，回执如实给出排位；
// - 空闲超时（默认 30 分钟）无 pending 时落盘历史快照并释放 Agent 内存，下次消息透明恢复；
// - 后台 job 完成默认只备好摘要、不自动起模型（auto_resume_on_job_done 默认 false）。

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent.hpp"
#include "session_inbox.hpp"

namespace jing::app {

struct RuntimeHooks {
    std::function<jing::ModelFn(std::function<Agent *()>, const std::string &sid, AgentSettings &)> make_model;
    std::function<jing::ApprovalFn(const std::string &, std::function<Agent *()> )> make_approval;
    std::function<jing::EventFn(std::function<Agent *()>, const std::string &)> make_event;
    std::function<jing::QuestionFn(const std::string &, std::function<Agent *()> )> make_question;
    // 回合执行前（已获 permit）调用：宿主写用户消息事件并广播。
    std::function<void(const PromptEnvelope &, const std::string &sid)> on_turn_start;
    std::function<void(const std::string &sid, bool running)> on_running_changed;
    // 后台 job 完成摘要备好（宿主写 SQL 事件与触发 UI 完成提示；runtime 已默认缓存摘要供下次回合注入）。
    std::function<void(const std::string &sid, const std::string &summary)> on_job_done;
    std::function<void(const std::string &sid, const std::string &text)> on_timer_fired;
    // 槽位释放/停止前或手动 compact 后保存 history 快照（显式 sid）。
    std::function<void(const std::string &sid, const nlohmann::json &history)> save_history;
    std::function<bool(const std::string &sid, const std::string &key, bool fallback)> read_bool_setting;
    // 回合前刷新会话级超时覆盖（写 AgentSettings 的 4 个超时字段，真实墙钟毫秒参数）：
    std::function<void(const std::string &sid, AgentSettings &settings)> refresh_timeouts;
};

// 会话级可配置超时参数键（存 app_settings KV：<key>:<sid> 优先，其次全局 <key>；schema 保持 5）：
inline constexpr std::array<const char *, 4> kSessionTimeoutSettingKeys = {
    "model_first_byte_timeout_ms",
    "model_stream_idle_timeout_ms",
    "model_retry_backoff_ms",
    "model_retry_max_backoff_ms",
};

// 按 sid 应用超时 KV 覆盖（忽略非法/越界值，不改其它 settings 字段）：
void apply_timeout_overrides_for_sid(
    AgentSettings &settings, const std::string &sid,
    const std::function<std::optional<std::string>(const std::string &key)> &lookup);

struct SlotPermits {
    std::function<bool()> acquire;
    std::function<void()> release;
};

class SessionRuntime {
public:
    SessionRuntime(std::string session_id,
                   std::shared_ptr<SessionInbox> inbox,
                   AgentSettings settings,
                   ShellRunner shell,
                   RuntimeHooks hooks,
                   SlotPermits permits,
                   const nlohmann::json &initial_history);
    ~SessionRuntime();
    SessionRuntime(const SessionRuntime &) = delete;
    SessionRuntime &operator=(const SessionRuntime &) = delete;

    [[nodiscard]] const std::string &session_id() const { return session_id_; }
    [[nodiscard]] Agent *agent() const { return agent_.get(); }
    [[nodiscard]] std::shared_ptr<SessionInbox> inbox() const { return inbox_; }
    [[nodiscard]] bool is_running() const { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] bool compact_pending() const { return compact_pending_.load(std::memory_order_acquire); }
    [[nodiscard]] std::size_t queued_count() const { return inbox_ ? inbox_->size() : 0; }
    [[nodiscard]] std::int64_t last_active_ms() const { return last_active_ms_.load(std::memory_order_acquire); }
    [[nodiscard]] std::string current_owner_client() const;
    [[nodiscard]] std::string current_owner_key() const;
    void transfer_owner(const std::string &label, const std::string &key, std::uint64_t generation);
    [[nodiscard]] std::uint64_t current_owner_generation() const { return current_owner_gen_.load(std::memory_order_acquire); }

    InboxPushReceipt submit(PromptEnvelope env,
                            const nlohmann::json &first_resp = nlohmann::json::object());
    std::vector<std::string> abort_turn();
    void request_compact(std::function<void(bool, std::string)> done_cb = {});
    // 更新本槽位模型/权限设置（仅空闲时调用安全；加锁保护 settings_ 与 agent setter）。
    bool update_model_settings(const std::string &model, const std::string &effort,
                               const std::string &provider);
    bool update_permission_mode(const std::string &permission_mode);
    bool update_workspace_root(const std::string &workspace_root);
    bool refresh_timeout_overrides_now();

    void stop_and_join();
    [[nodiscard]] bool has_pending_job_work() const;

private:
    void loop_main();
    void handle_agent_event(const jing::AgentEvent &ev);

    const std::string session_id_;
    std::shared_ptr<SessionInbox> inbox_;
    mutable std::mutex state_mu_;
    AgentSettings settings_;
    std::unique_ptr<Agent> agent_;
    RuntimeHooks hooks_;
    SlotPermits permits_;
    jing::ModelFn model_cb_;
    jing::ApprovalFn approval_cb_;
    jing::EventFn host_event_cb_;
    jing::QuestionFn question_cb_;

    std::atomic<bool> running_{false};
    std::atomic<bool> compact_pending_{false};
    std::atomic<bool> stopping_{false};
    std::atomic<std::int64_t> last_active_ms_{0};
    std::atomic<bool> loop_exited_{false};
    std::thread loop_thread_;

    std::mutex cv_mu_;
    std::condition_variable cv_;
    mutable std::mutex owner_mu_;
    std::string current_owner_client_;
    std::string current_owner_key_;
    std::atomic<std::uint64_t> current_owner_gen_{0};

    mutable std::mutex digest_mu_;
    std::vector<std::string> pending_job_digests_;
    std::mutex compact_cb_mu_;
    std::function<void(bool, std::string)> compact_done_cb_;
};

struct RuntimeManagerConfig {
    int max_parallel = 8;               // JING_MAX_PARALLEL_SESSIONS（1~32）
    std::int64_t idle_ttl_ms = 1800000; // JING_SESSION_IDLE_TTL_MS（默认 30 分钟）
    std::size_t inbox_capacity = 32;    // 每会话收件箱有界容量
    static RuntimeManagerConfig from_env();
};

struct RuntimeSubmitResult {
    bool accepted = false;
    bool duplicate = false;
    bool queued = false;
    std::size_t position = 0;
    std::string session_id;
    std::string reason;
    nlohmann::json first_response = nlohmann::json::object();
};

class SessionRuntimeManager {
public:
    using SettingsFactory = std::function<AgentSettings(const std::string &sid)>;
    using ShellFactory = std::function<ShellRunner(const std::string &sid)>;
    using HistoryLoader = std::function<nlohmann::json(const std::string &sid)>;
    using KnownSessionsFn = std::function<std::vector<std::string>()>;

    SessionRuntimeManager(RuntimeManagerConfig cfg, RuntimeHooks hooks,
                          SettingsFactory settings_factory,
                          ShellFactory shell_factory,
                          HistoryLoader history_loader,
                          KnownSessionsFn known_sessions = {},
                          std::function<bool(const std::string &sid)> has_timers_setting = {});
    ~SessionRuntimeManager();
    SessionRuntimeManager(const SessionRuntimeManager &) = delete;
    SessionRuntimeManager &operator=(const SessionRuntimeManager &) = delete;

    std::shared_ptr<SessionRuntime> ensure_slot(const std::string &session_id);
    RuntimeSubmitResult submit(PromptEnvelope env,
                               const nlohmann::json &first_resp = nlohmann::json::object());
    std::vector<std::string> abort_session(const std::string &session_id);
    bool is_running(const std::string &session_id) const;
    std::size_t queued_count(const std::string &session_id) const;
    std::size_t running_session_count() const;
    std::size_t active_turns() const;
    std::size_t slot_count() const;
    void request_compact(const std::string &session_id,
                         std::function<void(bool, std::string)> done_cb = {});
    int max_parallel() const { return cfg_.max_parallel; }

    std::vector<std::shared_ptr<SessionRuntime>> all_slots_snapshot() const;
    std::shared_ptr<SessionRuntime> find_slot(const std::string &session_id) const;

    // 定时器到期投递归属槽位收件箱（默认起模型回合；会话级 timer_auto_run=false 可关闭）。
    std::size_t fire_due_timers_now();
    // 回收空闲超时槽位（落盘 history 后 stop_and_join 释放 Agent 内存）。
    std::size_t reap_idle_now(std::int64_t now_ms);
    std::int64_t idle_ttl_ms() const { return cfg_.idle_ttl_ms; }

private:
    struct PermitState {
        mutable std::mutex mu;
        std::condition_variable cv;
        int active = 0;
        int max_parallel = 8;
        bool stopping = false;
    };

    std::shared_ptr<PermitState> permit_state_;
    RuntimeManagerConfig cfg_;
    RuntimeHooks hooks_;
    SettingsFactory settings_factory_;
    ShellFactory shell_factory_;
    HistoryLoader history_loader_;
    KnownSessionsFn known_sessions_;
    std::function<bool(const std::string &sid)> has_timers_setting_;

    mutable std::mutex slots_mu_;
    std::condition_variable slots_cv_;
    std::map<std::string, std::shared_ptr<SessionRuntime>> slots_;
    std::vector<std::string> reaping_sids_;

    std::atomic<bool> maint_stopping_{false};
    std::thread maint_thread_;
    std::mutex maint_cv_mu_;
    std::condition_variable maint_cv_;
};

} // namespace jing::app
