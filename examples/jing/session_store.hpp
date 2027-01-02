#pragma once

#include <cstdint>
#include <ctime>
#include <expected>
#include <filesystem>
#include <map>
#include <functional>
#include <vector>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "storage_capabilities.hpp"
#include "file_locks.hpp"

struct sqlite3;

namespace jing {

struct Entry {
    enum class Kind {
        user,
        assistant,
        process,
        tool,
        error,
        meta,
    };

    enum class Channel {
        conversation,
        system,
    };

    Kind kind = Kind::assistant;
    Channel channel = Channel::conversation;
    std::uint64_t id = 0;
    std::int64_t timestamp = 0;
    std::string title;
    std::string text;
    std::string artifact_id;
};

struct SessionSummary {
    std::string id;
    std::string title;
    std::string parent_id;
    bool archived = false;
    std::int64_t created_at = 0;
    std::int64_t updated_at = 0;
    std::size_t entry_count = 0;
};

struct SessionSearchHit {
    std::string session_id;
    std::uint64_t seq = 0;
    std::int64_t timestamp = 0;
    std::string channel;
    std::string kind;
    std::string title;
    std::string snippet;
    double score = 0.0;
};

// Long-term memory note shared across sessions (memory_note tool).
struct MemoryNote {
    std::uint64_t id = 0;
    std::string text;
    std::string session_id;
    std::int64_t created_at = 0;
    std::int64_t updated_at = 0;
};

// One item of a session's todo list (todo_write / todo_read).
struct SessionTodoItem {
    std::string content;
    std::string status = "pending";
};

struct StorageStats {
    std::uint64_t database_bytes = 0;
    std::uint64_t wal_bytes = 0;
    std::uint64_t shm_bytes = 0;
    std::uint64_t database_total_bytes = 0;
    std::uint64_t database_limit_bytes = 0;
    std::uint64_t sqlite_cache_bytes = 0;
    std::uint64_t sqlite_mmap_bytes = 0;
    std::uint64_t session_count = 0;
    std::uint64_t event_count = 0;
    std::uint64_t event_text_bytes = 0;
    std::uint64_t operation_count = 0;
    std::uint64_t operation_text_bytes = 0;
    std::uint64_t artifact_count = 0;
    std::uint64_t artifact_bytes = 0;
    std::uint64_t artifact_limit_bytes = 0;
    std::uint64_t archive_database_bytes = 0;
    std::uint64_t archive_blob_bytes = 0;
    std::uint64_t archived_sessions = 0;
    std::uint64_t archived_events = 0;
    std::uint64_t archived_operations = 0;
    std::uint64_t free_bytes = 0;
    bool database_over_limit = false;
    bool artifacts_over_limit = false;
};

struct Operation {
    std::uint64_t id = 0;
    std::string session_id;
    std::string call_id;
    std::string tool;
    std::string command;
    std::string args;
    std::string workspace_root;
    std::string cwd;
    std::int64_t started_at = 0;
    std::int64_t finished_at = 0;
    std::uint64_t event_seq = 0;
    std::uint64_t result_seq = 0;
    std::string boot_id;
    std::int32_t pid = 0;
    // Execution host attribution (who ran this operation): "local",
    // "remote" or "unknown" for rows written before attribution existed.
    // exec_host_id is that host's machine-id (hostname fallback) and
    // exec_boot_id its kernel boot id; boot_id above stays the historical
    // field and must not be used to query a journal across hosts.
    std::string exec_host_kind = "unknown";
    std::string exec_host_id;
    std::string exec_hostname;
    std::string exec_boot_id;
};

// Execution host passed to SessionStore::begin_operation. The default is
// this machine; main() fills a remote identity from unixd's hello when
// --unix-socket routes shell/fs to a daemon.
struct ExecHostInfo {
    std::string kind = "local";  // "local" | "remote" | "unknown"
    std::string id;
    std::string hostname;
    std::string boot_id;
};

// Normalized (dash-less lowercase) local machine-id / kernel boot id, and
// the local hostname (attribution hints only, not authentication).
[[nodiscard]] std::string local_machine_id();
[[nodiscard]] std::string local_boot_id();
[[nodiscard]] std::string local_hostname();

struct BackupInfo {
    std::uint64_t id = 0;
    std::string kind;
    std::string source;
    std::string target;
    std::string ref;
    std::string message;
    std::string session_id;
    std::int64_t created_at = 0;
    std::string origin = "manual";
    std::uint64_t turn_anchor_seq = 0;
    std::int64_t verified_at = 0;
    std::string verification;
    std::int64_t deleted_at = 0;
    std::string deletion_note;
};

struct BackupLink {
    std::uint64_t backup_id = 0;
    std::string role;
    std::int64_t created_at = 0;
};

struct JobInfo {
    std::string id;
    std::string kind;
    std::string status;
    std::string request;
    std::string result;
    std::string error;
    std::string session_id;
    std::string call_id;
    std::int64_t created_at = 0;
    std::int64_t started_at = 0;
    std::int64_t finished_at = 0;
    std::string progress;
    bool cancel_requested = false;
    std::int64_t lease_expires_at = 0;
};

struct ArtifactInfo {
    std::string id;
    std::uint64_t size = 0;
    std::string media_type;
    std::int64_t created_at = 0;
};

/*
 * Native SQLite event store.
 *
 * Events are append-only per session; full-text search uses FTS5 with the
 * trigram tokenizer (Chinese/English substring friendly). The active
 * session's entries stay in memory for the current UI/Agent path; switching
 * loads one session's rows instead of parsing a growing JSONL file.
 *
 * Legacy sessions/<id>.{meta.json,jsonl,agent.json} are imported once when
 * the database has no sessions.
 */
// R4 模型与摘要用量台账记录（每次实际模型/摘要尝试一行，回合末单事务批量落库）。
struct UsageLedgerRecord {
    std::string session_id;
    std::int64_t created_at_ms = 0;
    std::string kind;
    std::string provider;
    std::string model;
    std::uint64_t prompt_tokens = 0;
    std::uint64_t completion_tokens = 0;
    std::uint64_t cached_tokens = 0;
    std::uint64_t total_tokens = 0;
    std::int64_t elapsed_ms = 0;
    int http_status = 0;
    bool ok = false;
    std::string request_id;
    // R10 NT-05：CURLINFO 阶段计时（微秒）与新建物理连接数（0 表示复用池内连接）。
    std::int64_t dns_us = 0;
    std::int64_t tcp_us = 0;
    std::int64_t tls_us = 0;
    std::int64_t ttfb_us = 0;
    std::int64_t total_us = 0;
    std::int64_t new_connects = 0;
};


// R5（DB-03）：存储后台 IO 单写者执行器。
// 冷归档、FTS optimize/incremental_vacuum、WAL checkpoint、自动快照等重维护统一投递到
// 专用后台线程执行；同 dedupe_key 的未执行任务自动合并去重，支持 run_barrier 同步屏障。
// 生命周期铁律：必须先 stop()/析构本对象，再销毁其任务引用的 SessionStore。
class StorageActor {
public:
    StorageActor();
    ~StorageActor();
    StorageActor(const StorageActor &) = delete;
    StorageActor &operator=(const StorageActor &) = delete;

    void start();
    void stop();
    [[nodiscard]] bool running() const noexcept;
    // 投递异步任务；同 dedupe_key 已在队列未执行时合并返回 false。
    bool post(std::string dedupe_key, std::function<void()> fn);
    // 同步屏障：投递任务并阻塞等待其在后台线程执行完毕。
    void run_barrier(std::function<void()> fn);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class SessionStore {
public:
    static std::expected<SessionStore, std::string>
    open(std::string_view root);

    SessionStore(SessionStore &&other) noexcept;
    SessionStore &operator=(SessionStore &&other) noexcept;
    SessionStore(const SessionStore &) = delete;
    SessionStore &operator=(const SessionStore &) = delete;
    ~SessionStore();

    // Every accessor takes the store's internal recursive mutex, so worker
    // threads (agent callbacks, backup jobs) and the UI thread can share
    // one SessionStore safely. sessions()/entries() return locked copies;
    // hot paths should fetch them once per frame into a local.
    [[nodiscard]] std::vector<SessionSummary> sessions() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        refresh_summaries_if_external_changed();
        return summaries_;
    }
    [[nodiscard]] std::vector<Entry> entries() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return entries_;
    }
    // Immutable snapshots for hot readers. The snapshot is copied lazily
    // after a write invalidates it; callers can hold the shared_ptr for a
    // frame without holding the SessionStore lock or copying every frame.
    [[nodiscard]] std::shared_ptr<const std::vector<SessionSummary>>
    sessions_snapshot() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        refresh_summaries_if_external_changed();
        if (!summaries_snapshot_) {
            summaries_snapshot_ =
                std::make_shared<const std::vector<SessionSummary>>(
                    summaries_);
        }
        return summaries_snapshot_;
    }
    [[nodiscard]] std::shared_ptr<const std::vector<Entry>>
    entries_snapshot() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        if (!entries_snapshot_) {
            entries_snapshot_ =
                std::make_shared<const std::vector<Entry>>(entries_);
        }
        return entries_snapshot_;
    }
    [[nodiscard]] const std::filesystem::path &root() const noexcept {
        return root_;
    }
    [[nodiscard]] std::string current_id() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return current_id_;
    }
    [[nodiscard]] std::string current_title() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return current_title_;
    }
    [[nodiscard]] nlohmann::json agent_history() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return history_;
    }
    [[nodiscard]] std::int64_t created_at() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return created_at_;
    }
    [[nodiscard]] std::int64_t updated_at() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return updated_at_;
    }
    [[nodiscard]] bool has_current() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return !current_id_.empty();
    }
    [[nodiscard]] std::filesystem::path database_path() const {
        return root_ / "jing.sqlite3";
    }
    [[nodiscard]] std::uint64_t newest_entry_id() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return entries_.empty() ? 0 : entries_.back().id;
    }

    bool create_new();
    bool fork_current();
    bool fork_from_entry(std::uint64_t entry_seq, std::string &prefill);
    // 纯显式 sid 创建会话行（不修改 current_id_ / 视图内存缓存）。
    bool create_new_for(std::string &out_new_id, std::string_view title = "新对话");
    // 纯显式源 fork：switch_view=false 时不触碰 current_id_ 与当前视图内存。
    bool fork_session_at(std::string_view source_sid,
                         std::optional<std::uint64_t> entry_seq,
                         bool switch_view, std::string &out_new_id,
                         std::string &out_prefill);
    // Rename one session (updates the sessions row, in-memory summary and
    // current_title_ when it is the current session).
    bool rename_session(std::string_view id, std::string_view title);
    // In-place edit/resend: removes the given user entry and everything after
    // it from the current session, restores the Agent history checkpoint at
    // that entry, and returns the original message text in `prefill`.
    bool truncate_from_entry(std::uint64_t entry_seq, std::string &prefill);
    bool save_user_checkpoint(std::uint64_t entry_seq,
                              const nlohmann::json &history);
    [[nodiscard]] std::optional<nlohmann::json>
    user_checkpoint(std::uint64_t entry_seq) const;
    [[nodiscard]] std::optional<nlohmann::json>
    user_checkpoint_for(std::string_view session_id, std::uint64_t entry_seq) const;
    bool set_archived(std::string_view id, bool archived);
    // Creates (or refreshes the title/updated_at/archived of) a session row
    // with an explicit id. Used by the remote-session client to mirror the
    // session list of the server it is attached to.
    bool import_session(std::string_view id, std::string_view title,
                        std::string_view parent_id, bool archived,
                        std::int64_t created_at, std::int64_t updated_at);
    // Delete a session and all its descendant branches from the main
    // database (sessions, events + events_fts, session_state,
    // user_checkpoints, session_settings, operations) AND removes any
    // cold-archive rows (archive.archived_*) and archived_sessions mapping
    // plus all FTS entries. Backup records/targets, jobs and artifacts are
    // left untouched. Refuses when the tree contains the current session.
    // DB-08：在单个写事务内把源事件追加进目标 events 并同步合并上下文到目标模型
    // history_（session_state.history 与 history_version+1），记录幂等键防重试重复插入。
    // R5 写合批：在单个 BEGIN IMMEDIATE...COMMIT 中执行 fn 内的多次写（append/
    // set_app_setting/begin_operation/finish_operation 等）；任一步返回 false 或抛异常
    // 整体 ROLLBACK 并刷新内存缓存；返回是否提交成功。可嵌套（仅最外层开事务）。
    bool run_write_batch(const std::function<bool()> &fn);
    // 上一次 save_agent_history 是否产生落盘结果与本地不同的分叉/修复需回灌 Agent。
    [[nodiscard]] bool last_history_save_forked() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return last_history_save_forked_;
    }
    bool merge_events_atomic(std::string_view target_id,
                             const std::vector<Entry> &entries,
                             std::string_view source_id,
                             std::size_t *merged_out = nullptr);
    bool delete_session_tree(std::string_view id,
                             std::size_t *deleted_sessions = nullptr);
    // All session ids in the branch tree rooted at id (including id).
    [[nodiscard]] std::vector<std::string>
    session_tree_ids(std::string_view id) const;
    [[nodiscard]] std::optional<std::string>
    app_setting(std::string_view key) const;
    bool set_app_setting(std::string_view key, std::string_view value);
    // M1：台账强制显式非空 session_id；空 session_id 的记录拒绝写入并打 WARN（绝不回退 current_id_）。
    bool record_usage_ledger(const std::vector<UsageLedgerRecord> &records);
    // R12（R12-③）：usage_ledger 汇总查询与导出（导出内建 DB 总量对账 reconciled）。
    [[nodiscard]] nlohmann::json usage_ledger_summary(
        const nlohmann::json &filter = nlohmann::json::object()) const;
    [[nodiscard]] nlohmann::json usage_ledger_export(
        const std::string &path, const std::string &format,
        const nlohmann::json &filter = nlohmann::json::object()) const;
    // R12（DB-10 对账）：在线主库/归档库完整性、schema 版本、孤儿消息与引用 blob 对账。
    [[nodiscard]] nlohmann::json reconcile_storage_integrity() const;
    bool begin_operation_for(std::string_view session_id,
                             std::string_view call_id,
                             std::string_view tool,
                             std::string_view command,
                             std::string_view args,
                             std::string_view workspace_root,
                             std::string_view cwd,
                             std::uint64_t event_seq,
                             const ExecHostInfo &exec_host = ExecHostInfo{});
    bool finish_operation_for(std::string_view session_id,
                              std::string_view call_id,
                              std::uint64_t result_seq,
                              std::int32_t pid = 0);
    bool begin_operation(std::string_view call_id,
                         std::string_view tool,
                         std::string_view command,
                         std::string_view args,
                         std::string_view workspace_root,
                         std::string_view cwd,
                         std::uint64_t event_seq,
                         const ExecHostInfo &exec_host = ExecHostInfo{});
    bool finish_operation(std::string_view call_id,
                          std::uint64_t result_seq,
                          std::int32_t pid = 0);
    [[nodiscard]] std::optional<Operation>
    operation(std::string_view call_id) const;
    [[nodiscard]] std::optional<Operation>
    operation_by_id(std::uint64_t id) const;
    [[nodiscard]] std::optional<Operation>
    latest_operation(std::string_view session_id,
                     std::uint64_t max_event_seq = 0) const;
    [[nodiscard]] std::vector<Operation>
    operations_in_current_turn(std::string_view session_id,
                               std::uint64_t turn_anchor_seq,
                               std::uint64_t turn_start_seq = 0) const;
    [[nodiscard]] std::vector<Operation>
    search_operations(std::string_view query,
                      std::string_view workspace,
                      std::int64_t since_ms,
                      std::int64_t until_ms,
                      std::size_t limit = 20) const;
    bool add_backup(std::string_view kind,
                    std::string_view target,
                    std::string_view source,
                    std::string_view ref,
                    std::string_view message = {},
                    std::string_view session_id = {});
    [[nodiscard]] std::optional<std::uint64_t>
    add_backup_record(std::string_view kind,
                      std::string_view target,
                      std::string_view source,
                      std::string_view ref,
                      std::string_view message = {},
                      std::string_view session_id = {},
                      std::uint64_t turn_anchor_seq = 0,
                      std::string_view origin = "manual");
    bool link_backup(std::string_view session_id,
                     std::string_view call_id,
                     std::uint64_t backup_id,
                     std::string_view role);
    [[nodiscard]] std::vector<BackupLink>
    backup_links(std::string_view session_id,
                 std::string_view call_id) const;
    bool mark_backup_verified(std::uint64_t backup_id,
                              bool ok,
                              std::string_view detail);
    bool mark_backup_deleted(std::uint64_t backup_id,
                             std::string_view note);
    [[nodiscard]] std::string create_job(
        std::string_view kind, std::string_view request,
        std::string_view session_id, std::string_view call_id);
    bool start_job(std::string_view id);
    bool claim_job(std::string_view id, std::int64_t lease_ms = 60000);
    bool renew_job_lease(std::string_view id,
                         std::int64_t lease_ms = 60000);
    bool finish_job(std::string_view id, bool ok,
                    std::string_view result,
                    std::string_view error = {});
    [[nodiscard]] std::optional<JobInfo>
    job(std::string_view id) const;
    // Recent jobs for UI summaries; request/result/error/progress are
    // truncated so a large persisted result is never loaded on every frame.
    [[nodiscard]] std::vector<JobInfo>
    recent_jobs(std::size_t limit) const;
    [[nodiscard]] std::vector<JobInfo>
    queued_jobs(std::size_t limit = 32) const;
    void fail_interrupted_jobs();
    bool set_job_progress(std::string_view id,
                          std::string_view progress);
    bool request_job_cancel(std::string_view id);
    bool finish_job_cancelled(std::string_view id,
                              std::string_view error = {});
    bool prune_finished_jobs(std::size_t keep);
    [[nodiscard]] std::optional<BackupInfo>
    latest_backup(std::string_view kind) const;
    [[nodiscard]] std::optional<BackupInfo>
    latest_live_backup(std::string_view kind) const;
    [[nodiscard]] std::vector<BackupInfo>
    backups_for_target(std::string_view target,
                       std::string_view kind = {}) const;
    bool repoint_backups(std::string_view kind,
                         std::string_view old_target,
                         std::string_view new_target);
    [[nodiscard]] std::optional<BackupInfo>
    backup(std::uint64_t id) const;
    [[nodiscard]] std::vector<BackupInfo>
    recent_backups(std::size_t limit = 32) const;
    [[nodiscard]] std::vector<BackupInfo>
    // created_at (Unix ms) restricts to a time window; 0 = open end.
    search_backups(std::string_view query, std::string_view kind,
                   std::uint64_t before_id, std::size_t limit,
                   bool &has_more, std::int64_t since_ms = 0,
                   std::int64_t until_ms = 0) const;
    bool switch_to(std::string_view id, std::size_t entry_window = 1000);
    // Returns the new entry's session-local seq (0 on failure). Callers
    // that need the id must use this return value instead of append() +
    // newest_entry_id(), which could race with a concurrent append.
    std::uint64_t append(Entry::Channel channel, Entry::Kind kind,
                         std::string title, std::string text,
                         std::int64_t timestamp = 0);
    // Append an entry to a session that is not the current one (background
    // turns). Writes the events row + FTS + sessions counters for that
    // session and refreshes the sidebar summaries; the current session's
    // in-memory entries are untouched.
    bool append_to(std::string_view session_id, Entry::Channel channel,
                   Entry::Kind kind, std::string title, std::string text,
                   std::int64_t timestamp = 0);
    // 显式 sid 追加并返回新事件 entry_seq（失败/空 sid 返回 0）；供执行路径取 entry_seq。
    std::uint64_t append_to_seq(std::string_view session_id, Entry::Channel channel,
                                Entry::Kind kind, std::string title, std::string text,
                                std::int64_t timestamp = 0);
    bool save_user_checkpoint_for(std::string_view session_id,
                                  std::uint64_t entry_seq,
                                  const nlohmann::json &history);
    bool set_agent_history(nlohmann::json history);
    // 带版本核对的单时间线历史持久化（R1 起废除跨时间线指纹拼接）：
    // 在同一 BEGIN IMMEDIATE 事务内只读核对 session_state.history_version，
    // 版本一致直接写入并做配对修复；版本不一致时纯追加取更长者，真分叉保留 disk
    // 已提交时间线（绝不拼接两条时间线、不抵消 compact），当前会话内存 history_
    // 同步更新为最终落盘的有效结果（调用方应据此回灌 Agent 内存历史）。
    bool save_agent_history();
    std::size_t gc_unreferenced_artifacts(std::uint64_t grace_ms);
    // R5（DB-03）：在后台 worker 线程按显式 session_id 定向落盘给定历史快照
    // （不修改 store 当前会话的 current_id_ 与全局 history_ 内存，避免异步落盘串会话）。
    // R9 DB-10：同一 store_lock 内从同一连接导出 main/archive 并回调克隆 blobs（同一时刻一致快照）。
    bool export_consistent_databases(const std::filesystem::path &main_dst, const std::filesystem::path &archive_dst,
                                     std::string &error,
                                     const std::function<bool(std::string &)> &clone_blobs_in_lock = {});
    bool save_history_snapshot_for(std::string_view session_id,
                                   const nlohmann::json &snapshot_history,
                                   bool *out_needs_resync = nullptr);
    [[nodiscard]] nlohmann::json stored_history_for(std::string_view session_id) const;
    // Save Agent history for an arbitrary session (end of a background
    // turn); does not change the current session's history.
    bool save_agent_history_for(std::string_view session_id,
                                const nlohmann::json &history);
    // 严格版本 CAS：仅当持久化当前版本 == expected_version 才写入并版本 +1，
    // 版本不符立即拒绝并返回 false（绝不改写磁盘数据）。
    bool save_agent_history_cas(std::string_view session_id,
                                const nlohmann::json &history,
                                std::int64_t expected_version,
                                std::int64_t *out_new_version = nullptr);
    [[nodiscard]] std::int64_t current_history_version(
        std::string_view session_id = {}) const;
    bool checkpoint();
    [[nodiscard]] std::expected<void, std::string>
    snapshot(const std::filesystem::path &destination);
    [[nodiscard]] std::expected<std::optional<std::filesystem::path>,
                                std::string>
    automatic_snapshot(std::size_t keep = 7);

    // FTS/LIKE search over events; since_ms/until_ms (Unix epoch ms, 0 =
    // open end) restrict to a time window. With an empty query and a time
    // window it lists the events that happened in it, oldest first.
    [[nodiscard]] std::vector<SessionSearchHit>
    search(std::string_view query,
           std::optional<std::string_view> session_id = std::nullopt,
           std::size_t limit = 20, std::int64_t since_ms = 0,
           std::int64_t until_ms = 0,
           std::string_view channel = {},
           std::string_view kind = {}) const;
    [[nodiscard]] std::expected<std::string, std::string>
    export_jsonl(std::string_view session_id) const;
    // ST-01 open portable pack export (manifest.json + per-session history.jsonl/events.jsonl + artifacts/).
    // Export only: no importer/migration code exists by design.
    std::expected<std::string, std::string>
    export_open_pack(const std::filesystem::path &out_dir,
                     std::string_view session_id_filter = {}) const;
    [[nodiscard]] std::expected<std::string, std::string>
    export_html(std::string_view session_id) const;
    [[nodiscard]] std::vector<Entry>
    read_entries(std::string_view session_id, std::uint64_t after_seq = 0,
                 std::size_t limit = 50) const;
    [[nodiscard]] bool has_older_entries() const;
    std::size_t load_previous_entries(std::size_t limit = 500);
    [[nodiscard]] std::string model_setting() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return model_;
    }
    [[nodiscard]] std::string reasoning_effort_setting() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return reasoning_effort_;
    }
    [[nodiscard]] std::string permission_mode_setting() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return permission_mode_;
    }
    [[nodiscard]] std::uint64_t prompt_tokens_setting() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return prompt_tokens_;
    }
    bool set_model_settings(std::string model,
                            std::string reasoning_effort);
    bool set_permission_mode(std::string permission_mode);
    // One upsert for all three session settings (model + effort +
    // permission): no half-applied state if a caller changes them together.
    bool set_session_settings_for(std::string_view session_id, std::string model,
                                  std::string reasoning_effort, std::string permission_mode);
    bool read_session_settings_for(std::string_view session_id, std::string &model,
                                   std::string &reasoning_effort, std::string &permission_mode) const;
    bool set_session_settings(std::string model,
                              std::string reasoning_effort,
                              std::string permission_mode);
    bool set_prompt_tokens(std::uint64_t tokens);
    // 显式 sid 版本：仅当 sid 等于当前视图会话时才更新内存 prompt_tokens_/cursor_ 缓存。
    bool set_prompt_tokens_for(std::string_view session_id, std::uint64_t tokens);
    // 按会话持久化的裁剪窗口游标（context_prefix_start 为 history 下标，
    // context_bytes_per_token 为最近一次校准值，0 表示尚未校准）。
    bool set_context_window_cursor(std::uint64_t prefix_start,
                                   double bytes_per_token);
    bool set_context_window_cursor_for(std::string_view session_id,
                                       std::uint64_t prefix_start,
                                       double bytes_per_token);
    [[nodiscard]] std::uint64_t context_prefix_start_setting() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return context_prefix_start_;
    }
    [[nodiscard]] double context_bytes_per_token_setting() const {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        return context_bytes_per_token_;
    }
    [[nodiscard]] std::string goal_setting() const;
    bool set_goal(std::string_view goal);
    // Long-term notes (memory_note tool) and the per-session todo list
    // (todo_write / todo_read).
    [[nodiscard]] std::optional<std::uint64_t>
    add_memory_note(std::string_view text,
                    std::string_view session_id = {});
    [[nodiscard]] bool delete_memory_note(std::uint64_t id);
    [[nodiscard]] std::vector<MemoryNote>
    list_memory_notes(std::size_t limit = 100) const;
    [[nodiscard]] std::vector<MemoryNote>
    search_memory_notes(std::string_view query, std::size_t limit = 20,
                        std::int64_t since_ms = 0,
                        std::int64_t until_ms = 0) const;
    [[nodiscard]] std::vector<SessionTodoItem>
    session_todos(std::string_view session_id) const;
    [[nodiscard]] bool
    set_session_todos(std::string_view session_id,
                      const std::vector<SessionTodoItem> &todos);

    [[nodiscard]] std::expected<ArtifactInfo, std::string>
    put_artifact(std::string_view data,
                 std::string_view media_type = "text/plain");
    [[nodiscard]] StorageStats storage_stats() const;
    /*
     * Move old non-current sessions' events/operations to the cold archive
     * database (and their blobs to archive/blobs). The session rows remain
     * hot so the sidebar keeps them; switch_to() thaws an archived session
     * back into the hot database. With capacity_pressure=true the age
     * threshold is ignored and the oldest non-current sessions are archived
     * until the hot database drops below memory_db_limit_bytes.
     */
    std::size_t archive_idle_sessions(
        std::time_t now = 0, bool capacity_pressure = false);
    // Permanently remove archived sessions older than max_age_days from the
    // cold archive and hot session table. max_age_days <= 0 is a no-op.
    std::size_t prune_archived_sessions(std::int64_t max_age_days);
    [[nodiscard]] std::expected<std::string, std::string>
    read_artifact(std::string_view id, std::uint64_t offset = 0,
                  std::uint64_t max_bytes = 1048576) const;
    [[nodiscard]] std::optional<ArtifactInfo>
    artifact_info(std::string_view id) const;
    // Sets the artifact_id column (and in-memory entry) for one stored event;
    // used by the remote-session mirror to keep server artifact references.
    bool set_entry_artifact(std::string_view session_id,
                            std::uint64_t seq,
                            std::string_view artifact_id);
    // Caches an artifact blob fetched from a remote server into the local
    // store (blobs/<id> + artifacts row), so future reads work offline.
    bool cache_artifact(std::string_view id,
                        std::string_view media_type,
                        std::string_view data);
    bool delete_artifact(std::string_view id);
    std::size_t retain_artifacts(std::string_view media_type,
                                 std::size_t keep);
    std::size_t retain_artifacts(
        const std::vector<std::string_view> &media_types,
        std::size_t keep);

private:
    SessionStore() = default;

    bool ensure_schema();
    // FTS5 keeps one b-tree segment per flush; after thousands of appended
    // events the index is ~40% larger than needed. Merging (optimize) and
    // vacuuuming every fts_optimize_event_delta events keeps the database
    // file close to its real content size.
    bool maybe_optimize_search_index();
    // True when enough free pages exist for a VACUUM to be worth its full
    // file rewrite.
    [[nodiscard]] bool vacuum_would_reclaim() const;
    bool ensure_archive();
    bool archive_one_session(std::string_view session_id);
    bool thaw_archived_session(std::string_view session_id);
    [[nodiscard]] std::uint64_t database_usage_bytes() const;
    [[nodiscard]] std::uint64_t artifact_usage_bytes() const;
    [[nodiscard]] std::uint64_t limit_bytes(
        std::string_view key, std::uint64_t fallback) const;
    [[nodiscard]] bool artifact_storage_available(
        std::size_t incoming, std::string &reason) const;
    bool reload_sessions();
    std::int64_t read_data_version_unlocked() const;
    void refresh_summaries_if_external_changed() const;
    void update_current_summary();
    bool load_current(std::string_view id, std::size_t entry_window = 1000);
    std::expected<std::vector<Entry>, std::string>
    read_entries_with_artifacts(std::string_view session_id) const;

    std::filesystem::path root_;
    // Recursive: public methods hold it while calling other public helpers
    // (append -> put_artifact, switch_to -> thaw_archived_session, ...).
    std::shared_ptr<std::recursive_mutex> mutex_ =
        std::make_shared<std::recursive_mutex>();
    sqlite3 *db_ = nullptr;
    std::shared_ptr<void> stmt_cache_;
    mutable std::int64_t summaries_data_version_ = -1;
    std::vector<SessionSummary> summaries_;
    std::vector<Entry> entries_;
    mutable std::shared_ptr<const std::vector<SessionSummary>>
        summaries_snapshot_;
    mutable std::shared_ptr<const std::vector<Entry>>
        entries_snapshot_;
    nlohmann::json history_ = nlohmann::json::array();
    std::map<std::string, std::vector<std::uint64_t>> persisted_msg_hashes_;
    std::map<std::string, std::int64_t> persisted_hash_version_;
    // 各会话当前已加载/保存的持久化 history_version 基准（用于乐观锁 CAS）。
    std::map<std::string, std::int64_t> history_versions_;
    std::shared_ptr<void> writer_flock_; // 跨进程写者 flock 保活（须在 db_ 关闭后释放）
    int write_batch_depth_ = 0;
    bool write_batch_failed_ = false;
    bool last_history_save_forked_ = false;
    std::map<std::string, std::uint64_t> last_saved_hist_fp_;
    bool reconcile_archive_state();
    bool insert_event_in_tx(std::string_view session_id, Entry::Channel channel,
                            Entry::Kind kind, std::string title, std::string text,
                            std::int64_t timestamp, std::string *out_target_title,
                            std::uint64_t *out_seq = nullptr);
    bool append_or_barrier_tx(const std::string &session_id, const nlohmann::json &hist,
                              std::int64_t cur_version, std::int64_t &out_new_version,
                              bool &out_wrote, const char *explicit_barrier_kind = nullptr,
                              const std::vector<std::uint64_t> *precomputed_cur_hashes = nullptr,
                              bool force_version_bump = false);
    bool save_history_cas_merge(const std::string &session_id,
                                const nlohmann::json &incoming,
                                bool update_current_memory);
    std::string current_id_;
    std::string current_title_ = "新对话";
    std::string current_parent_id_;
    bool current_archived_ = false;
    std::int64_t created_at_ = 0;
    std::int64_t updated_at_ = 0;
    std::uint64_t next_entry_id_ = 1;
    std::size_t current_entry_count_ = 0;
    std::string model_;
    std::string reasoning_effort_;
    std::string permission_mode_;
    std::uint64_t prompt_tokens_ = 0;
    std::uint64_t context_prefix_start_ = 0;
    double context_bytes_per_token_ = 0.0;
    std::string goal_;
    std::shared_ptr<std::mutex> goal_mutex_ =
        std::make_shared<std::mutex>();
    bool archive_in_progress_ = false;
    // automatic_snapshot() runs after every turn; detect_storage_capabilities
    // spawns `btrfs subvolume show` and creates two probe files (~5 ms).
    // Whether the state directory is a snapshot-capable btrfs subvolume does
    // not change while the process runs, so the answer is cached.
    std::optional<bool> snapshot_supported_cache_;
};

} // namespace jing
