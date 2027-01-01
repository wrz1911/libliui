#pragma once
// 编译期窄接口门面（M1，AI-FIRST-ALIGNMENT §4.5 拍板）：
// - SessionExecutionStore：供 RPC 执行、后台事件回调与 StorageActor 使用。
//   只提供「显式 session_id 必传」的写接口、事务合批与只读查询；
//   类型上不存在无 sid 的写重载、视图游标读取或会话切换接口，执行代码误用
//   隐式游标将在编译期直接报错。
// - SessionViewStore：供 UI 视图层使用，显式表达「读取/操作当前查看视图」语义。
// 底层两者共享同一个 SessionStore 实例与其内部递归锁（store_lock），不改表结构，
// 也不引入第二份存储状态。

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "session_store.hpp"

namespace jing {

class SessionExecutionStore {
public:
    explicit SessionExecutionStore(SessionStore &store) : store_(&store) {}
    SessionExecutionStore(const SessionExecutionStore &) = delete;
    SessionExecutionStore &operator=(const SessionExecutionStore &) = delete;

    bool append_to(std::string_view session_id, Entry::Channel channel,
                   Entry::Kind kind, std::string title, std::string text,
                   std::int64_t timestamp = 0) {
        return store_->append_to(session_id, channel, kind, std::move(title),
                                 std::move(text), timestamp);
    }

    std::uint64_t append_to_seq(std::string_view session_id, Entry::Channel channel,
                                Entry::Kind kind, std::string title,
                                std::string text,
                                std::int64_t timestamp = 0) {
        return store_->append_to_seq(session_id, channel, kind, std::move(title),
                                     std::move(text), timestamp);
    }

    bool begin_operation_for(std::string_view session_id,
                             std::string_view call_id, std::string_view tool,
                             std::string_view command, std::string_view args,
                             std::string_view workspace_root, std::string_view cwd,
                             std::uint64_t event_seq,
                             const ExecHostInfo &exec_host = ExecHostInfo{}) {
        return store_->begin_operation_for(session_id, call_id, tool, command,
                                           args, workspace_root, cwd, event_seq,
                                           exec_host);
    }

    bool finish_operation_for(std::string_view session_id,
                              std::string_view call_id, std::uint64_t result_seq,
                              std::int32_t pid = 0) {
        return store_->finish_operation_for(session_id, call_id, result_seq, pid);
    }

    bool save_user_checkpoint_for(std::string_view session_id,
                                  std::uint64_t entry_seq,
                                  const nlohmann::json &history) {
        return store_->save_user_checkpoint_for(session_id, entry_seq, history);
    }

    bool set_prompt_tokens_for(std::string_view session_id, std::uint64_t tokens) {
        return store_->set_prompt_tokens_for(session_id, tokens);
    }

    bool set_context_window_cursor_for(std::string_view session_id,
                                       std::uint64_t prefix_start,
                                       double bytes_per_token) {
        return store_->set_context_window_cursor_for(session_id, prefix_start,
                                                     bytes_per_token);
    }

    bool save_agent_history_for(std::string_view session_id,
                                const nlohmann::json &history) {
        return store_->save_agent_history_for(session_id, history);
    }

    bool save_agent_history_cas(std::string_view session_id,
                                const nlohmann::json &history,
                                std::int64_t expected_version,
                                std::int64_t *out_new_version = nullptr) {
        return store_->save_agent_history_cas(session_id, history,
                                              expected_version,
                                              out_new_version);
    }

    bool set_entry_artifact(std::string_view session_id, std::uint64_t seq,
                            std::string_view artifact_id) {
        return store_->set_entry_artifact(session_id, seq, artifact_id);
    }

    bool rename_session(std::string_view session_id, std::string_view title) {
        return store_->rename_session(session_id, title);
    }

    bool record_usage_ledger(const std::vector<UsageLedgerRecord> &records) {
        return store_->record_usage_ledger(records);
    }

    bool run_write_batch(const std::function<bool()> &fn) {
        return store_->run_write_batch(fn);
    }

    std::size_t archive_idle_sessions(std::time_t now = 0,
                                      bool capacity_pressure = false) {
        return store_->archive_idle_sessions(now, capacity_pressure);
    }

    [[nodiscard]] bool last_history_save_forked() const {
        return store_->last_history_save_forked();
    }

    [[nodiscard]] nlohmann::json stored_history_for(std::string_view session_id) const {
        return store_->stored_history_for(session_id);
    }

    [[nodiscard]] std::int64_t current_history_version(std::string_view session_id) const {
        return store_->current_history_version(session_id);
    }

    [[nodiscard]] std::vector<Entry> read_entries(std::string_view session_id,
                                                  std::uint64_t after_seq = 0,
                                                  std::size_t limit = 50) const {
        return store_->read_entries(session_id, after_seq, limit);
    }

    [[nodiscard]] std::vector<SessionSummary> sessions() const {
        return store_->sessions();
    }

    [[nodiscard]] std::optional<std::string>
    app_setting(std::string_view key) const {
        return store_->app_setting(key);
    }

    bool set_app_setting(std::string_view key, std::string_view value) {
        return store_->set_app_setting(key, value);
    }

private:
    SessionStore *store_;
};

class SessionViewStore {
public:
    explicit SessionViewStore(SessionStore &store) : store_(&store) {}
    SessionViewStore(const SessionViewStore &) = delete;
    SessionViewStore &operator=(const SessionViewStore &) = delete;

    [[nodiscard]] std::string current_id() const { return store_->current_id(); }
    [[nodiscard]] std::string current_title() const { return store_->current_title(); }
    [[nodiscard]] bool has_current() const { return store_->has_current(); }
    bool switch_to(std::string_view id) { return store_->switch_to(id); }
    std::uint64_t append(Entry::Channel channel, Entry::Kind kind,
                         std::string title, std::string text,
                         std::int64_t timestamp = 0) {
        return store_->append(channel, kind, std::move(title), std::move(text),
                              timestamp);
    }
    bool save_agent_history() { return store_->save_agent_history(); }
    bool set_agent_history(nlohmann::json history) {
        return store_->set_agent_history(std::move(history));
    }
    [[nodiscard]] std::vector<SessionSummary> sessions() const {
        return store_->sessions();
    }

private:
    SessionStore *store_;
};

} // namespace jing
