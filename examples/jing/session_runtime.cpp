#include "session_runtime.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <utility>

namespace jing::app {

namespace {
std::int64_t steady_ms_now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
std::int64_t unix_ms_now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}
std::string env_str(const char *key, const char *fallback) {
    const char *v = std::getenv(key);
    return (v && *v) ? std::string(v) : std::string(fallback);
}
} // namespace

RuntimeManagerConfig RuntimeManagerConfig::from_env() {
    RuntimeManagerConfig cfg;
    try {
        const int mp = std::stoi(env_str("JING_MAX_PARALLEL_SESSIONS", "8"));
        cfg.max_parallel = std::clamp(mp, 1, 32);
        const long long ttl = std::stoll(env_str("JING_SESSION_IDLE_TTL_MS", "1800000"));
        if (ttl >= 100) cfg.idle_ttl_ms = ttl;
    } catch (...) {
        cfg.max_parallel = 8;
    }
    return cfg;
}

SessionRuntime::SessionRuntime(
    std::string session_id, std::shared_ptr<SessionInbox> inbox,
    AgentSettings settings, ShellRunner shell, RuntimeHooks hooks,
    SlotPermits permits, const nlohmann::json &initial_history)
    : session_id_(std::move(session_id)),
      inbox_(inbox ? std::move(inbox)
                   : std::make_shared<SessionInbox>(session_id, 32)),
      settings_(std::move(settings)),
      hooks_(std::move(hooks)),
      permits_(std::move(permits)),
      last_active_ms_(steady_ms_now()) {
    // 先构造宿主回调闭包（捕获 get_agent lambda 延迟取 agent_ 指针，无构造顺序问题）。
    auto get_agent = [this]() -> Agent * { return agent_.get(); };
    model_cb_ = hooks_.make_model ? hooks_.make_model(get_agent, session_id_, settings_)
                                  : jing::ModelFn{};
    approval_cb_ = hooks_.make_approval
                       ? hooks_.make_approval(session_id_, get_agent)
                       : jing::ApprovalFn{};
    host_event_cb_ = hooks_.make_event
                         ? hooks_.make_event(get_agent, session_id_)
                         : jing::EventFn{};
    question_cb_ = hooks_.make_question
                       ? hooks_.make_question(session_id_, get_agent)
                       : jing::QuestionFn{};

    // 事件包装入口：强制固定 sid、处理后台 job 完成摘要备好闭环，再转宿主回调。
    EventFn wrapped_event = [this](AgentEvent ev) {
        this->handle_agent_event(ev);
    };
    jing::ModelFn bound_model = [this](const nlohmann::json &req)
        -> std::expected<nlohmann::json, std::string> {
        if (model_cb_) return model_cb_(req);
        return std::unexpected(std::string("no model callback configured"));
    };
    agent_ = std::make_unique<Agent>(
        settings_, std::move(bound_model), std::move(approval_cb_),
        std::move(wrapped_event), std::move(shell), std::move(question_cb_));
    // 固定绑定不可变 sid 与本槽位共享 SessionInbox（steer 由 Agent 下一 step 从此 inbox 拉取）。
    agent_->set_session_id(session_id_);
    agent_->set_session_inbox(inbox_);
    if (initial_history.is_array()) {
        (void)agent_->set_history(initial_history);
    }
    agent_->reload_timers(session_id_);
    loop_thread_ = std::thread([this]() { loop_main(); });
}

SessionRuntime::~SessionRuntime() {
    stop_and_join();
}

std::string SessionRuntime::current_owner_client() const {
    std::lock_guard<std::mutex> lock(owner_mu_);
    return current_owner_client_;
}

std::string SessionRuntime::current_owner_key() const {
    std::lock_guard<std::mutex> lock(owner_mu_);
    return current_owner_key_;
}

void SessionRuntime::transfer_owner(const std::string &label, const std::string &key,
                                    std::uint64_t generation) {
    {
        std::lock_guard<std::mutex> lock(owner_mu_);
        current_owner_client_ = label;
        current_owner_key_ = key;
    }
    current_owner_gen_.store(generation, std::memory_order_release);
}

InboxPushReceipt SessionRuntime::submit(PromptEnvelope env,
                                        const nlohmann::json &first_resp) {
    env.session_id = session_id_;
    auto r = inbox_->try_push(std::move(env), first_resp);
    cv_.notify_all();
    return r;
}

std::vector<std::string> SessionRuntime::abort_turn() {
    if (agent_) {
        agent_->request_abort();
    }
    // 收集并移除本收件箱中尚未消费的 NextTurn 文本（保留运行中回合已持有的部分由 Agent 处理）。
    std::vector<std::pair<std::uint64_t, std::string>> removed;
    for (const auto &e : inbox_->snapshot()) {
        if (e.source == "compact.control") continue;
        removed.emplace_back(e.serial, e.text);
    }
    std::vector<std::string> out;
    for (const auto &kv : removed) {
        if (inbox_->erase_by_serial(kv.first)) {
            out.push_back(kv.second);
        }
    }
    cv_.notify_all();
    return out;
}

void SessionRuntime::request_compact(std::function<void(bool, std::string)> done_cb) {
    if (done_cb) {
        std::lock_guard<std::mutex> lock(compact_cb_mu_);
        compact_done_cb_ = std::move(done_cb);
    }
    compact_pending_.store(true, std::memory_order_release);
    PromptEnvelope env;
    env.session_id = session_id_;
    env.intent = PromptIntent::NextTurn;
    env.source = "compact.control";
    env.text = "";
    (void)inbox_->try_push(std::move(env));
    cv_.notify_all();
}

bool SessionRuntime::update_model_settings(const std::string &model,
                                           const std::string &effort,
                                           const std::string &provider) {
    if (is_running()) return false;
    std::lock_guard<std::mutex> lock(state_mu_);
    settings_.model = model;
    if (!effort.empty()) settings_.reasoning_effort = effort;
    if (!provider.empty()) settings_.provider = provider;
    if (agent_) {
        agent_->set_model(model);
        if (!effort.empty()) agent_->set_reasoning_effort(effort);
        if (!provider.empty()) agent_->set_provider(provider);
    }
    return true;
}

void apply_timeout_overrides_for_sid(
    AgentSettings &settings, const std::string &sid,
    const std::function<std::optional<std::string>(const std::string &key)> &lookup) {
    for (const char *key_c : kSessionTimeoutSettingKeys) {
        const std::string key(key_c);
        std::optional<std::string> raw;
        if (!sid.empty()) raw = lookup(key + ":" + sid);
        if (!raw || raw->empty()) raw = lookup(key);
        if (!raw || raw->empty()) continue;
        try {
            const long long v = std::stoll(*raw);
            if (key == "model_first_byte_timeout_ms" && v >= 1 && v <= 3600000) {
                settings.model_first_byte_timeout_ms = static_cast<std::uint32_t>(v);
            } else if (key == "model_stream_idle_timeout_ms" && v >= 1 && v <= 3600000) {
                settings.model_stream_idle_timeout_ms = static_cast<std::uint32_t>(v);
            } else if (key == "model_retry_backoff_ms" && v >= 0 && v <= 600000) {
                settings.model_retry_backoff_ms = static_cast<std::uint32_t>(v);
            } else if (key == "model_retry_max_backoff_ms" && v >= 1 && v <= 600000) {
                settings.model_retry_max_backoff_ms = static_cast<std::uint32_t>(v);
            }
        } catch (...) {
        }
    }
}

bool SessionRuntime::refresh_timeout_overrides_now() {
    if (!hooks_.refresh_timeouts) return false;
    {
        std::lock_guard<std::mutex> lock(state_mu_);
        hooks_.refresh_timeouts(session_id_, settings_);
        if (agent_) agent_->apply_timeout_overrides(settings_);
    }
    return true;
}

bool SessionRuntime::update_workspace_root(const std::string &workspace_root) {
    if (workspace_root.empty() || is_running()) return false;
    std::filesystem::path path(workspace_root);
    std::error_code ec;
    path = path.lexically_normal();
    std::filesystem::create_directories(path, ec);
    if (ec) return false;
    path = std::filesystem::absolute(path, ec).lexically_normal();
    if (ec) return false;
    std::lock_guard<std::mutex> lock(state_mu_);
    settings_.workspace_root = path;
    if (agent_) agent_->set_workspace_root(path);
    return true;
}

bool SessionRuntime::update_permission_mode(const std::string &permission_mode) {
    std::lock_guard<std::mutex> lock(state_mu_);
    if (auto pm = parse_permission_mode(permission_mode)) {
        settings_.permission_mode = *pm;
        if (agent_) agent_->set_permission_mode(*pm);
        return true;
    }
    return false;
}

bool SessionRuntime::has_pending_job_work() const {
    return agent_ ? agent_->running_shell_job_count() > 0 : false;
}

void SessionRuntime::handle_agent_event(const jing::AgentEvent &ev_in) {
    AgentEvent ev = ev_in;
    ev.session_id = session_id_;
    if (ev.kind == AgentEventKind::job_finished) {
        std::string summary = ev.text.size() > 3000 ? ev.text.substr(0, 3000) : ev.text;
        {
            std::lock_guard<std::mutex> lock(digest_mu_);
            if (pending_job_digests_.size() < 64) {
                pending_job_digests_.push_back(summary);
            }
        }
        if (hooks_.on_job_done) {
            hooks_.on_job_done(session_id_, summary);
        }
        // docs/JING.md 10.2:：默认不自动起模型（auto_resume_on_job_done 默认 false），只备好摘要。
        bool auto_resume = false;
        if (hooks_.read_bool_setting) {
            auto_resume = hooks_.read_bool_setting(session_id_, "auto_resume_on_job_done", false);
        }
        if (auto_resume) {
            PromptEnvelope env;
            env.session_id = session_id_;
            env.intent = PromptIntent::NextTurn;
            env.source = "job.auto_resume";
            env.owner_label = "job";
            env.text = "【后台任务完成自动唤醒】请基于刚备好的后台任务完成摘要继续处理。";
            (void)submit(std::move(env));
        }
    }
    if (host_event_cb_) {
        host_event_cb_(ev);
    }
}

void SessionRuntime::loop_main() {
    while (!stopping_.load(std::memory_order_acquire)) {
        auto next = inbox_->pop_next_turn();
        if (!next.has_value()) {
            std::unique_lock<std::mutex> lk(cv_mu_);
            cv_.wait_for(lk, std::chrono::milliseconds(100), [&] {
                return stopping_.load(std::memory_order_acquire) ||
                       inbox_->size() > 0;
            });
            continue;
        }

        // 立即标记槽位忙碌并挂 RAII 收尾：覆盖等待 permit 区间，杜绝「已取出未执行被回收器误收」窗口。
        running_.store(true, std::memory_order_release);
        last_active_ms_.store(steady_ms_now(), std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(owner_mu_);
            current_owner_client_ = next->owner_label;
            current_owner_key_ = next->reply_target;
        }
        current_owner_gen_.store(next->client_generation, std::memory_order_release);
        bool permit_acquired = false;
        struct TurnPermitGuard {
            std::function<void()> release_fn;
            std::function<void()> finish_fn;
            ~TurnPermitGuard() {
                if (finish_fn) finish_fn();
                if (release_fn) release_fn();
            }
        };
        TurnPermitGuard guard{
            [&]() {
                if (permit_acquired && permits_.release) permits_.release();
            },
            [this]() {
                current_owner_gen_.store(0, std::memory_order_release);
                {
                    std::lock_guard<std::mutex> lk(owner_mu_);
                    current_owner_client_.clear();
                    current_owner_key_.clear();
                }
                running_.store(false, std::memory_order_release);
                last_active_ms_.store(steady_ms_now(), std::memory_order_release);
                if (hooks_.on_running_changed) hooks_.on_running_changed(session_id_, false);
            }};

        // 获取并发槽位许可（严格保证同时运行回合数 <= max_parallel）。
        if (permits_.acquire) {
            permit_acquired = permits_.acquire();
            if (!permit_acquired) {
                continue; // stopping 被唤醒退出，guard 负责复位 running_=false
            }
        } else {
            permit_acquired = true;
        }
        if (hooks_.on_running_changed) hooks_.on_running_changed(session_id_, true);

        if (next->source == "compact.control") {
            compact_pending_.store(false, std::memory_order_release);
            bool ok = false;
            try {
                ok = agent_ ? agent_->compact_now() : false;
            } catch (...) {
                ok = false;
            }
            if (hooks_.save_history && agent_) {
                hooks_.save_history(session_id_, agent_->history());
            }
            std::function<void(bool, std::string)> cb;
            {
                std::lock_guard<std::mutex> lock(compact_cb_mu_);
                cb = std::move(compact_done_cb_);
                compact_done_cb_ = {};
            }
            if (cb) {
                cb(ok, ok ? std::string{} : std::string("没有可压缩的历史（需要至少两条消息且能缩小体积）"));
            }
            // 广播 turn_finished 让客户端知道压缩结束并刷新状态：
            AgentEvent fin;
            fin.kind = AgentEventKind::turn_finished;
            fin.title = "上下文";
            fin.text = ok ? "上下文压缩完成" : "没有可压缩的历史";
            fin.session_id = session_id_;
            if (host_event_cb_) host_event_cb_(fin);
            continue;
        }

        if (hooks_.on_turn_start) {
            hooks_.on_turn_start(*next, session_id_);
        }

        std::vector<AgentMediaDescriptor> media = next->media;
        if (!next->file_path.empty() && agent_) {
            try {
                auto doc = agent_->prepare_document_media(next->file_path, next->file_purpose);
                if (doc.has_value()) {
                    media.push_back(std::move(*doc));
                } else {
                    AgentEvent err;
                    err.kind = AgentEventKind::error;
                    err.title = "文档解析失败";
                    err.text = doc.error();
                    err.session_id = session_id_;
                    if (host_event_cb_) host_event_cb_(err);
                }
            } catch (...) {
            }
        }

        // 备好摘要注入：若此前有后台 job 完成备好摘要且本次不是 job 自动回合，附带给模型输入。
        std::string turn_text = next->text;
        {
            std::lock_guard<std::mutex> lock(digest_mu_);
            if (!pending_job_digests_.empty() && next->source != "job.auto_resume") {
                turn_text += "\n\n[系统附注：以下是你此前启动的后台 shell 任务完成结果摘要，供你参考]\n";
                for (const auto &d : pending_job_digests_) {
                    turn_text += "- " + d + "\n";
                }
                pending_job_digests_.clear();
            } else if (!pending_job_digests_.empty() && next->source == "job.auto_resume") {
                turn_text += "\n\n[后台任务完成摘要如下]\n";
                for (const auto &d : pending_job_digests_) {
                    turn_text += "- " + d + "\n";
                }
                pending_job_digests_.clear();
            }
        }

        try {
            if (agent_) {
                // 回合前唯一超时覆盖刷新点：同时更新 SessionRuntime::settings_（模型桥闭包引用）
                // 与 Agent::settings_（外层 ModelRunner 引用），不冻结或缩放真实时钟。
                (void)refresh_timeout_overrides_now();
                (void)agent_->run_turn_with_media(turn_text, std::move(media));
            }
        } catch (const std::exception &e) {
            AgentEvent err;
            err.kind = AgentEventKind::error;
            err.title = "景";
            err.text = std::string("回合异常: ") + e.what();
            err.session_id = session_id_;
            if (host_event_cb_) host_event_cb_(err);
            AgentEvent fin;
            fin.kind = AgentEventKind::turn_finished;
            fin.session_id = session_id_;
            if (host_event_cb_) host_event_cb_(fin);
        } catch (...) {
        }
    }

    // 循环退出前落盘最终 history 快照，确保释放槽位不丢历史。
    if (agent_ && hooks_.save_history) {
        try {
            hooks_.save_history(session_id_, agent_->history());
        } catch (...) {
        }
    }
    loop_exited_.store(true, std::memory_order_release);
}

void SessionRuntime::stop_and_join() {
    if (stopping_.exchange(true, std::memory_order_acq_rel)) {
        if (loop_thread_.joinable() && loop_thread_.get_id() != std::this_thread::get_id()) {
            loop_thread_.join();
        }
        return;
    }
    if (agent_) {
        try {
            agent_->cancel();
            agent_->request_abort();
            agent_->stop_all_shells();
        } catch (...) {
        }
    }
    inbox_->drain_all();
    cv_.notify_all();
    if (loop_thread_.joinable()) {
        loop_thread_.join();
    }
}

// ======================= SessionRuntimeManager =======================

SessionRuntimeManager::SessionRuntimeManager(
    RuntimeManagerConfig cfg, RuntimeHooks hooks,
    SettingsFactory settings_factory, ShellFactory shell_factory,
    HistoryLoader history_loader, KnownSessionsFn known_sessions,
    std::function<bool(const std::string &sid)> has_timers_setting)
    : permit_state_(std::make_shared<PermitState>()),
      cfg_(cfg),
      hooks_(std::move(hooks)),
      settings_factory_(std::move(settings_factory)),
      shell_factory_(std::move(shell_factory)),
      history_loader_(std::move(history_loader)),
      known_sessions_(std::move(known_sessions)),
      has_timers_setting_(std::move(has_timers_setting)) {
    permit_state_->max_parallel = std::clamp(cfg_.max_parallel, 1, 32);
    cfg_.max_parallel = permit_state_->max_parallel;
    maint_thread_ = std::thread([this]() {
        while (!maint_stopping_.load(std::memory_order_acquire)) {
            {
                std::unique_lock<std::mutex> lk(maint_cv_mu_);
                maint_cv_.wait_for(lk, std::chrono::milliseconds(200), [&] {
                    return maint_stopping_.load(std::memory_order_acquire);
                });
            }
            if (maint_stopping_.load(std::memory_order_acquire)) break;
            try {
                (void)fire_due_timers_now();
                (void)reap_idle_now(steady_ms_now());
            } catch (...) {
            }
        }
    });
}

SessionRuntimeManager::~SessionRuntimeManager() {
    maint_stopping_.store(true, std::memory_order_release);
    maint_cv_.notify_all();
    if (maint_thread_.joinable()) {
        maint_thread_.join();
    }
    {
        std::lock_guard<std::mutex> lock(permit_state_->mu);
        permit_state_->stopping = true;
    }
    permit_state_->cv.notify_all();

    std::vector<std::shared_ptr<SessionRuntime>> all;
    {
        std::lock_guard<std::mutex> lock(slots_mu_);
        for (auto &kv : slots_) all.push_back(std::move(kv.second));
        slots_.clear();
    }
    for (auto &rt : all) {
        if (rt) rt->stop_and_join();
    }
}

std::shared_ptr<SessionRuntime>
SessionRuntimeManager::ensure_slot(const std::string &session_id) {
    if (session_id.empty()) return nullptr;
    std::unique_lock<std::mutex> lock(slots_mu_);
    // 若同 sid 旧槽位正在被回收落盘，等待其完全 stop_and_join 并落盘完毕，杜绝旧快照覆盖新历史。
    slots_cv_.wait(lock, [&] {
        return std::find(reaping_sids_.begin(), reaping_sids_.end(), session_id) == reaping_sids_.end();
    });
    auto it = slots_.find(session_id);
    if (it != slots_.end()) return it->second;

    // 在 slots_mu_ 保护下惰性构建，消除重复创建竞态（不持此锁 join/停止任何槽位）。
    AgentSettings st = settings_factory_ ? settings_factory_(session_id) : AgentSettings{};
    ShellRunner sh = shell_factory_ ? shell_factory_(session_id) : ShellRunner{};
    nlohmann::json hist = history_loader_ ? history_loader_(session_id) : nlohmann::json::array();
    auto inbox = std::make_shared<SessionInbox>(session_id, cfg_.inbox_capacity);

    SlotPermits permits;
    auto ps = permit_state_;
    permits.acquire = [ps]() -> bool {
        std::unique_lock<std::mutex> lk(ps->mu);
        ps->cv.wait(lk, [&] { return ps->stopping || ps->active < ps->max_parallel; });
        if (ps->stopping) return false;
        ++ps->active;
        return true;
    };
    permits.release = [ps]() {
        {
            std::lock_guard<std::mutex> lk(ps->mu);
            if (ps->active > 0) --ps->active;
        }
        ps->cv.notify_all();
    };

    auto rt = std::make_shared<SessionRuntime>(
        session_id, inbox, std::move(st), std::move(sh), hooks_, std::move(permits), hist);
    slots_[session_id] = rt;
    return rt;
}

RuntimeSubmitResult SessionRuntimeManager::submit(PromptEnvelope env,
                                                  const nlohmann::json &first_resp) {
    RuntimeSubmitResult out;
    if (env.session_id.empty() || env.text.empty() && env.file_path.empty()) {
        out.reason = "empty session_id or prompt";
        return out;
    }
    auto rt = ensure_slot(env.session_id);
    if (!rt) {
        out.reason = "slot unavailable";
        return out;
    }
    const bool was_running = rt->is_running();
    const std::size_t prev_size = rt->inbox()->size();
    InboxPushReceipt pr = rt->submit(std::move(env), first_resp);
    out.session_id = rt->session_id();
    if (!pr.accepted) {
        out.reason = pr.reason;
        return out;
    }
    out.accepted = true;
    out.duplicate = pr.duplicate;
    out.first_response = pr.first_response;
    if (pr.duplicate) {
        out.queued = false;
        out.position = pr.position;
        return out;
    }
    out.position = pr.position;
    // 若槽位当前正在运行或前面已有排队项，则 queued=true 如实给位置；
    // 若全局并发许可已满（有其它会话占满），对新会话首条也提示 queued=true 与预估位置。
    out.queued = was_running || prev_size > 0 || pr.position > 1 ||
                 (active_turns() >= static_cast<std::size_t>(cfg_.max_parallel));
    return out;
}

std::vector<std::string> SessionRuntimeManager::abort_session(const std::string &session_id) {
    auto rt = find_slot(session_id);
    if (!rt) return {};
    return rt->abort_turn();
}

bool SessionRuntimeManager::is_running(const std::string &session_id) const {
    auto rt = find_slot(session_id);
    return rt && rt->is_running();
}

std::size_t SessionRuntimeManager::queued_count(const std::string &session_id) const {
    auto rt = find_slot(session_id);
    return rt ? rt->queued_count() : 0;
}

std::size_t SessionRuntimeManager::running_session_count() const {
    std::size_t n = 0;
    for (const auto &rt : all_slots_snapshot()) {
        if (rt && rt->is_running()) ++n;
    }
    return n;
}

std::size_t SessionRuntimeManager::active_turns() const {
    std::lock_guard<std::mutex> lk(permit_state_->mu);
    return static_cast<std::size_t>(permit_state_->active);
}

std::size_t SessionRuntimeManager::slot_count() const {
    std::lock_guard<std::mutex> lock(slots_mu_);
    return slots_.size();
}

std::vector<std::shared_ptr<SessionRuntime>> SessionRuntimeManager::all_slots_snapshot() const {
    std::vector<std::shared_ptr<SessionRuntime>> out;
    std::lock_guard<std::mutex> lock(slots_mu_);
    out.reserve(slots_.size());
    for (const auto &kv : slots_) out.push_back(kv.second);
    return out;
}

std::shared_ptr<SessionRuntime>
SessionRuntimeManager::find_slot(const std::string &session_id) const {
    std::lock_guard<std::mutex> lock(slots_mu_);
    auto it = slots_.find(session_id);
    return it != slots_.end() ? it->second : nullptr;
}

void SessionRuntimeManager::request_compact(
    const std::string &session_id,
    std::function<void(bool, std::string)> done_cb) {
    auto rt = ensure_slot(session_id);
    if (rt) rt->request_compact(std::move(done_cb));
}

std::size_t SessionRuntimeManager::fire_due_timers_now() {
    // Ensure sessions that have persisted timers loaded in an Agent so take_due_timer works.
    if (known_sessions_ && has_timers_setting_) {
        for (const auto &sid : known_sessions_()) {
            if (!find_slot(sid) && has_timers_setting_(sid)) {
                (void)ensure_slot(sid);
            }
        }
    }
    std::size_t fired = 0;
    const auto slots = all_slots_snapshot();
    for (const auto &rt : slots) {
        if (!rt || !rt->agent()) continue;
        bool allow_timer = true;
        if (hooks_.read_bool_setting) {
            allow_timer = hooks_.read_bool_setting(rt->session_id(), "timer_auto_run", true);
        }
        if (!allow_timer) continue;
        auto timer = rt->agent()->take_due_timer(unix_ms_now());
        if (!timer.has_value()) continue;
        PromptEnvelope env;
        env.session_id = rt->session_id();
        env.intent = PromptIntent::NextTurn;
        env.source = "timer";
        env.reply_target = "timer";
        env.owner_label = "timer";
        env.text = "【定时触发 " + timer->id + "】" + timer->prompt;
        const std::string wish_text = env.text;
        auto receipt = rt->submit(std::move(env));
        if (receipt.accepted || receipt.duplicate) {
            if (hooks_.on_timer_fired) hooks_.on_timer_fired(rt->session_id(), wish_text);
            ++fired;
        }
    }
    return fired;
}

std::size_t SessionRuntimeManager::reap_idle_now(std::int64_t now_ms) {
    std::vector<std::shared_ptr<SessionRuntime>> to_reap;
    {
        std::lock_guard<std::mutex> lock(slots_mu_);
        for (auto it = slots_.begin(); it != slots_.end();) {
            auto &rt = it->second;
            if (!rt || rt->is_running() || rt->compact_pending() ||
                rt->queued_count() > 0) {
                ++it;
                continue;
            }
            if (now_ms - rt->last_active_ms() < cfg_.idle_ttl_ms) {
                ++it;
                continue;
            }
            if (rt->has_pending_job_work()) {
                ++it;
                continue;
            }
            to_reap.push_back(rt);
            reaping_sids_.push_back(rt->session_id());
            it = slots_.erase(it);
        }
    }
    if (!to_reap.empty()) {
        for (auto &rt : to_reap) {
            rt->stop_and_join(); // 退出循环前自动 save_history 落盘快照（此时该 sid 无新槽位并发写）
        }
        {
            std::lock_guard<std::mutex> lock(slots_mu_);
            for (const auto &rt : to_reap) {
                reaping_sids_.erase(
                    std::remove(reaping_sids_.begin(), reaping_sids_.end(), rt->session_id()),
                    reaping_sids_.end());
            }
        }
        slots_cv_.notify_all();
    }
    return to_reap.size();
}

} // namespace jing::app
