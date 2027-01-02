#include <sqlite3.h>
#include "core/log.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cctype>
#include <charconv>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <systemd/sd-bus.h>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/un.h>
#include <pwd.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#if defined(JING_HAVE_XXHASH)
#include <xxhash.h>
#endif
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <png.h>

#include "agent.hpp"
#include <libliui/core/base64.hpp>
#include "backup_agent.hpp"
#include "backup.hpp"
#include "deepseek_account.hpp"
#include "file_provider.hpp"
#include "git_history.hpp"
#include "goal.hpp"
#include "job_service.hpp"
#include "libliui/ui/markdown.hpp"
#include "libliui/ui/markdown_edit.hpp"
#include "memory_service.hpp"
#include "recovery.hpp"
#include "retention.hpp"
#include "session_recall.hpp"
#include "model_catalog.hpp"
#include "session_store.hpp"
#include "session_store_facades.hpp"
#include "rpc_modal_registry.hpp"
#include "session_inbox.hpp"
#include "session_runtime.hpp"
#include "session_workspace.hpp"
#include "rpc_messages.hpp"
#include "app_rpc_server.hpp"
#include "app_common.hpp"
#include "tool_checkpoint_merger.hpp"
#include "app_theme.hpp"
#include "app_ui_common.hpp"
#include "app_window.hpp"
#include "jing_app_state.hpp"
#include "app_model_bridge.hpp"
#include "app_remote_client.hpp"
#include "state_backup.hpp"
#include "storage_capabilities.hpp"
#include "libliui/agency/agency.h"
#include "libliui/agency_host/host.h"
#include "libliui/core/application.hpp"
#include "libliui/core/color.hpp"
#include "libliui/core/input.hpp"
#include "libliui/core/text_layout.hpp"
#include "libliui/core/window.hpp"
#include "libliui/desktop/desktop.h"
#include "libliui/tray/tray.h"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/checkbox.hpp"
#include "libliui/ui/document.hpp"
#include "libliui/ui/document_flow.hpp"
#include "libliui/ui/label.hpp"
#include "libliui/ui/scroll_area.hpp"
#include "libliui/ui/scrollbar.hpp"
#include "libliui/ui/text_edit.hpp"
#include "libliui/ui/text_field.hpp"
#include "libliui/ui/text_layout.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/unix/unix.hpp"

#include "../common/agency_frame_snapshot.hpp"

namespace rpcmsg = jing::rpcmsg;
namespace rpcsrv = jing::rpcserver;


using jing::app::env_or;
using jing::app::is_kimi_model;
using jing::app::json_string_field;
using jing::app::json_int_field;
using jing::app::json_bool_field;
using jing::app::RemoteSessionLink;
using jing::app::base64_encode_main;
using jing::app::base64_decode_main;
using jing::app::session_root;
using jing::app::InstanceLock;
using jing::app::RemoteHostConfig;
using jing::app::parse_remote_hosts;
using jing::app::remote_hosts_to_json;
using jing::app::resolve_ssh_target;
using jing::app::RemoteHostProbeOutcome;
using jing::app::SshTunnel;
using jing::app::make_remote_shell_runner;
using jing::app::resolve_exec_host;
using jing::app::configure_landlock_sandbox;
using jing::app::configure_native_image_adapter;
using jing::app::image_dimensions_from_bytes;
using jing::app::prompt_image_attachment;

using namespace jing::app;
using jing::app::App;

namespace {

// （布局几何、文本处理与共享辅助层已移至 app_ui_common.hpp/.cpp）



// class App 已移至 app_window.hpp，成员函数按职责拆入独立 .cpp TU 编译。


std::string rpc_event_name(jing::AgentEventKind kind) {
    switch (kind) {
        case jing::AgentEventKind::assistant_message:
            return "assistant_message";
        case jing::AgentEventKind::assistant_delta:
            return "assistant_delta";
        case jing::AgentEventKind::reasoning_delta:
            return "reasoning_delta";
        case jing::AgentEventKind::tool_call_delta:
            return "tool_call_delta";
        case jing::AgentEventKind::usage:
            return "usage";
        case jing::AgentEventKind::compaction:
            return "compaction";
        case jing::AgentEventKind::model_started:
            return "model_started";
        case jing::AgentEventKind::model_retry:
            return "model_retry";
        case jing::AgentEventKind::tool_call:
            return "tool_call";
        case jing::AgentEventKind::tool_output:
            return "tool_output";
        case jing::AgentEventKind::tool_result:
            return "tool_result";
        case jing::AgentEventKind::queued_message:
            return "queued_message";
        case jing::AgentEventKind::turn_cancelled:
            return "turn_cancelled";
        case jing::AgentEventKind::job_finished:
            return "job_finished";
        case jing::AgentEventKind::error:
            return "error";
        case jing::AgentEventKind::turn_finished:
            return "turn_finished";
        case jing::AgentEventKind::server_tool:
            return "server_tool";
    }
    return "unknown";
}

// Spawns `ssh -N -L <socket>:<remote_socket> <target>` for a host entry
// that carries an ssh target, waits until the forwarded socket accepts
// connections, and kills the ssh child on destruction.
// Remote ShellRunner: runs shell/shell_tty on a libliui-unixd behind
// --unix-socket using the daemon's persistent session protocol
// (shell.start/poll/input/signal/stop). Shared by the window app and
// --mode rpc so both route the same tools to the same host.
// Persistent control link for shell.input/shell.signal: the session's main
// connection is busy inside the poll loop, so control calls use their own
// connection, reused across calls and dropped on transport errors (the next
// call reconnects lazily). Previously every input/signal opened and closed a
// fresh connection.
// Identity of the host executing shell/fs: this machine by default, or the
// unixd behind --unix-socket (its hello carries host_id/hostname/boot_id).
// 远程会话 server 的第二个（及以后）客户端：server 进程已存在（rpc-server
// 实例锁被占用），这条 ssh 通道启动的进程连到它的 Unix socket，把自己变成
// stdin/stdout 中继，从而共享同一个 server 并作为新的客户端接入。
int run_rpc_server_relay(const std::string &socket_path) {
    int fd = -1;
    for (int attempt = 0; attempt < 300 && fd < 0; ++attempt) {
        const int candidate =
            ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (candidate < 0) {
            return 3;
        }
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (socket_path.size() + 1 > sizeof(address.sun_path)) {
            ::close(candidate);
            return 3;
        }
        std::memcpy(address.sun_path, socket_path.c_str(),
                    socket_path.size() + 1);
        if (::connect(candidate,
                      reinterpret_cast<const sockaddr *>(&address),
                      sizeof(address)) == 0) {
            fd = candidate;
            break;
        }
        ::close(candidate);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (fd < 0) {
        std::fprintf(stderr,
                     "rpc relay connect %s failed (server not reachable)\n",
                     socket_path.c_str());
        return 3;
    }
    const auto write_all = [](int target, const char *data,
                              std::size_t size) {
        std::size_t offset = 0;
        while (offset < size) {
            const ssize_t n =
                ::write(target, data + offset, size - offset);
            if (n > 0) {
                offset += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return false;
        }
        return true;
    };
    bool stdin_open = true;
    bool socket_open = true;
    std::vector<char> buffer(65536);
    while (stdin_open || socket_open) {
        pollfd fds[2] = {{STDIN_FILENO, POLLIN, 0}, {fd, POLLIN, 0}};
        if (!stdin_open) {
            fds[0].fd = -1;
        }
        if (!socket_open) {
            fds[1].fd = -1;
        }
        const int ready = ::poll(fds, 2, -1);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (stdin_open &&
            (fds[0].revents & (POLLIN | POLLHUP | POLLERR))) {
            const ssize_t n =
                ::read(STDIN_FILENO, buffer.data(), buffer.size());
            if (n > 0) {
                if (!write_all(fd, buffer.data(),
                               static_cast<std::size_t>(n))) {
                    break;
                }
            } else if (n == 0 || errno != EINTR) {
                stdin_open = false;
                ::shutdown(fd, SHUT_WR);
            }
        }
        if (socket_open &&
            (fds[1].revents & (POLLIN | POLLHUP | POLLERR))) {
            const ssize_t n = ::read(fd, buffer.data(), buffer.size());
            if (n > 0) {
                if (!write_all(STDOUT_FILENO, buffer.data(),
                               static_cast<std::size_t>(n))) {
                    break;
                }
            } else if (n == 0 || errno != EINTR) {
                socket_open = false;
                break;
            }
        }
    }
    ::close(fd);
    return 0;
}

// R1：保存模型历史后在所有路径收敛内存——若 CAS 冲突保留了 disk 或保存入口做了配对修复
// 导致落盘结果与传入不同，立即把有效结果回灌 Agent，避免下轮用旧内存再次覆盖。
void persist_rpc_agent_history(jing::SessionExecutionStore &store,
                               jing::Agent *agent,
                               const std::string &sid) {
    if (agent == nullptr) {
        return;
    }
    if (sid.empty()) {
        libliui::log::warn_mod(
            "jing.rpc",
            "persist_rpc_agent_history skipped: empty session_id (no view fallback)");
        return;
    }
    if (store.save_agent_history_for(sid, agent->history()) &&
        store.last_history_save_forked()) {
        agent->set_history(store.stored_history_for(sid));
    }
}

// R9 ⑥ 只读读取 app_setting：不经过 SessionStore::open（不拿写者 flock、不写 PRAGMA、不建表、不删库），
// 供抢锁前探测 remote_hosts / default 配置，确保非 owner 绝不直写主库。
std::optional<std::string> read_setting_readonly(const std::string &key) {
    const std::string db_path = session_root() + "/jing.sqlite3";
    if (!std::filesystem::exists(db_path)) return std::nullopt;
    sqlite3 *db = nullptr;
    if (sqlite3_open_v2(db_path.c_str(), &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return std::nullopt;
    }
    (void)sqlite3_exec(db, "PRAGMA query_only=ON;", nullptr, nullptr, nullptr);
    sqlite3_stmt *st = nullptr;
    std::optional<std::string> out;
    if (sqlite3_prepare_v2(db, "SELECT value FROM app_settings WHERE key = ?", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, key.c_str(), static_cast<int>(key.size()), SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW) {
            const unsigned char *txt = sqlite3_column_text(st, 0);
            if (txt != nullptr) out = std::string(reinterpret_cast<const char *>(txt));
        }
    }
    if (st) sqlite3_finalize(st);
    sqlite3_close(db);
    return out;
}

int run_rpc_mode(jing::AgentSettings settings,
                 jing::ShellRunner shell_runner,
                 std::string active_host, bool serve, bool headless) {
    // 服务端模式优雅处理 SIGTERM/SIGINT（systemctl stop / Ctrl+C）：必须在
    // 创建任何线程（accept/reader/writer/worker）之前就在主线程屏蔽这两个
    // 信号，子线程才会继承屏蔽字；由后面的 sigwait 线程接收，主循环走统一
    // 清理（停回合、关 listener、删 rpc-server.sock）。
    sigset_t rpc_signal_set;
    sigemptyset(&rpc_signal_set);
    sigaddset(&rpc_signal_set, SIGTERM);
    sigaddset(&rpc_signal_set, SIGINT);
    if (serve) {
        (void)::pthread_sigmask(SIG_BLOCK, &rpc_signal_set, nullptr);
    }
    auto opened = jing::SessionStore::open(session_root());
    if (!opened) {
        const std::string open_err = opened.error();
        // R9 ⑥ 非写者自动接入 owner：另一进程已持有主库写者 flock 且提供 rpc-server.sock 时，
        // 本进程绝不直写 SQLite，自动作为本地 RPC 客户端中继到 owner。
        const std::string rpc_sock = session_root() + "/rpc-server.sock";
        if (open_err.find("single writer lock held") != std::string::npos &&
            std::filesystem::exists(rpc_sock)) {
            std::fprintf(stderr, "auto-attaching to existing state owner via %s (no direct SQLite write)\n",
                         rpc_sock.c_str());
            return run_rpc_server_relay(rpc_sock);
        }
        std::fprintf(stderr, "session store failed: %s\n", open_err.c_str());
        return 1;
    }
    jing::SessionStore store = std::move(*opened);
    jing::StorageActor rpc_storage_actor;
    rpc_storage_actor.start();
    if (const auto key = store.app_setting("kimi_api_key")) {
        settings.kimi_api_key = *key;
    }
    settings.anonymous_user_id = ensure_anonymous_user_id(&store);
    settings.web_chat_mode =
        env_or("JING_WEB_CHAT_MODE") == "1" ||
        store.app_setting("web_chat_mode").value_or("off") == "on";
    if (store.sessions().empty()) {
        (void)store.create_new();
    } else {
        (void)store.switch_to(store.sessions().front().id);
    }
    {
        std::string workspace_error;
        if (!apply_workspace_root(settings, store, &workspace_error)) {
            std::fprintf(stderr, "workspace failed: %s\n",
                         workspace_error.c_str());
            return 1;
        }
        append_workspace_guidance(settings, store);
    }
    // DB-03：启动冷归档、备份清理与 git 历史扫描全部放到 StorageActor 后台线程，不阻塞 RPC 主线程
    {
        const std::filesystem::path ws_root = settings.workspace_root;
        rpc_storage_actor.post("rpc_startup_maintenance",
            [&store, ws_root]() {
                (void)store.archive_idle_sessions();
                (void)store.archive_idle_sessions(0, true);
                (void)jing::prune_state_backups_json(store);
                (void)jing::retain_git_history_json(
                    store, make_backup_agent_config(store, ws_root));
            });
    }
    auto account = jing::DeepSeekAccount::open(session_root());
    {
        jing::ModelCatalog::Options cat_opts;
        cat_opts.models_endpoint_override = env_or("JING_MODELS_ENDPOINT");
        cat_opts.cache_file_path =
            (std::filesystem::path(session_root()) /
             "model_catalog_cache.json").string();
        auto catalog =
            std::make_shared<jing::ModelCatalog>(std::move(cat_opts));
        catalog->load_from_disk();
        settings.context_window_provider =
            [catalog, api_key = settings.api_key, account](
                std::string_view model) -> std::uint64_t {
            const std::string token =
                account ? account->token() : std::string{};
            const std::string ck =
                jing::credential_cache_key(api_key, token);
            return catalog->resolve_profile(model, ck).context_window;
        };
        settings.image_capability_lookup =
            [catalog, api_key = settings.api_key, account](
                std::string_view model) -> bool {
            const std::string token =
                account ? account->token() : std::string{};
            const std::string ck =
                jing::credential_cache_key(api_key, token);
            const auto prof = catalog->resolve_profile(model, ck);
            if (prof.provider != "deepseek") {
                return false;
            }
            return prof.supports_image;
        };
        settings.model_catalog_keepalive = catalog;
        settings.file_store = std::make_shared<jing::DeepSeekFileStore>(
            (std::filesystem::path(session_root()) /
             "deepseek_files_index.json").string());
        settings.file_upload_context =
            [endpoint = settings.endpoint, api_key = settings.api_key,
             account, &store]() -> jing::FileUploadConnection {
            jing::FileUploadConnection fc;
            fc.files_base_url = jing::files_base_url_from_chat(
                endpoint, env_or("JING_FILES_ENDPOINT"));
            fc.api_key = api_key;
            fc.account_token = account ? account->token() : std::string{};
            const std::string mode =
                store.app_setting("deepseek_auth_mode").value_or("auto");
            if (mode == "api_key") {
                fc.account_token.clear();
            } else if (mode == "account") {
                fc.api_key.clear();
            }
            if (!fc.account_token.empty() &&
                !jing::endpoint_allows_account_token(endpoint)) {
                fc.account_token.clear();
            }
            return fc;
        };
        {
            const std::string fm = env_or("JING_IMAGE_FILE_MODE");
            if (fm == "inline") settings.image_file_mode = "inline";
        }
        const std::string cred_key = jing::credential_cache_key(
            settings.api_key, account ? account->token() : "");
        if (catalog->needs_refresh(cred_key)) {
            auto refresher = std::make_shared<CatalogRefreshWorker>();
            settings.catalog_refresh_keepalive = refresher;
            const std::string chat_ep = settings.endpoint;
            const std::string key_copy = settings.api_key;
            const std::string token_copy =
                account ? account->token() : "";
            refresher->start(
                [catalog, cred_key, chat_ep, key_copy, token_copy](
                    std::function<bool()> cancelled) {
                    (void)catalog->refresh(cred_key, chat_ep, key_copy,
                                           token_copy, "0.3.0-rc.2",
                                           std::move(cancelled));
                });
        }
    }
    const std::string base_model = settings.model;
    const std::string base_effort = settings.reasoning_effort;
    const jing::PermissionMode base_permission =
        settings.permission_mode;
    // 远程会话 server 可以同时被多个客户端连接：启动它的 ssh 通道是客户端
    // "A"（stdin/stdout），后续 `--serve` 进程经 rpc-server.sock 中继进来成为
    // "B"、"C"…。事件广播给所有客户端，响应只发给发起请求的客户端。
    //
    // 每个客户端各有自己的有界写队列和一个 writer 线程：生产者（主循环、
    // 回合 worker）只入队、绝不直接写 socket，所以一个不再读取的客户端
    // （僵死的 ssh 连接等）只会堵住它自己的 writer，写端 30 秒无进展即
    // 判死清理，server 与其它客户端不受影响。
    using RpcClientConn = rpcsrv::RpcClientConn;
    using RpcClientEvent = rpcsrv::RpcClientEvent;
    constexpr std::size_t kMaxQueuedPrompts = 32;
    constexpr std::size_t kMaxQueuedPromptsPerClient = 8;
    constexpr std::size_t kMaxPromptBytes = 1024u * 1024u;
    auto jrpc_hub = std::make_shared<rpcsrv::JingRpcHub>();
    auto hub = jrpc_hub->state();
    // --headless：不把 stdin/stdout 当作客户端 A，只从 rpc-server.sock 接
    // 入客户端（给无界面守护进程用：systemd 里没有可用的 stdio 对端，
    // 而且没有客户端时 server 要继续等待，不能因为 stdin EOF 就退出）。
    std::shared_ptr<RpcClientConn> primary_client;
    std::shared_ptr<RpcClientConn> current_client;
    if (!headless) {
        primary_client = jrpc_hub->create_primary_client();
        current_client = primary_client;
    }
    auto emit_to = [&](const std::shared_ptr<RpcClientConn> &client,
                       const nlohmann::json &value) {
        jrpc_hub->emit_to(client, value);
    };
    auto emit = [&](const nlohmann::json &value) {
        jrpc_hub->broadcast(value);
    };
    auto respond_to = [&](const std::shared_ptr<RpcClientConn> &client,
                          const nlohmann::json &id, bool ok,
                          nlohmann::json data = nlohmann::json::object(),
                          std::string error = {}) {
        nlohmann::json value =
            rpcmsg::encode_response(id, ok, std::move(data), std::move(error));
        if (client) {
            emit_to(client, value);
        } else {
            emit(value);
        }
    };
    auto response = [&](const nlohmann::json &id, bool ok,
                        nlohmann::json data = nlohmann::json::object(),
                        std::string error = {}) {
        respond_to(current_client, id, ok, std::move(data),
                   std::move(error));
    };
    auto backup_jobs = std::make_unique<jing::AsyncBackupJobs>(
        store, [&settings, &store]() -> jing::BackupAgentConfig {
            return make_backup_agent_config(
                store, settings.workspace_root);
        });
    // The SessionStore carries its own recursive mutex for every method, so
    // worker threads (turn worker, backup jobs) and the main loop can share
    // `store` without an external lock.
    settings.goal_tool =
        [&store](std::string_view name,
                               std::string_view arguments)
            -> std::string {
        return jing::goal_tool_call(store, name, arguments);
    };
    settings.memory_note_tool =
        [&store](std::string_view name,
                               std::string_view arguments)
            -> std::string {
        if (name == "memory_note") {
            return jing::memory_note_json(store, arguments);
        }
        return R"({"ok":false,"error":"未知工具"})";
    };
    settings.todo_tool =
        [&store](std::string_view name,
                               std::string_view arguments)
            -> std::string {
        return jing::todo_tool_call(store, name, arguments);
    };
    settings.search_sessions =
        [&](std::string_view query, std::string_view session_id,
            std::size_t limit, std::int64_t since_ms,
            std::int64_t until_ms, std::string_view channel,
            std::string_view kind) -> std::string {
        std::optional<std::string_view> scope;
        if (!session_id.empty()) {
            scope = session_id;
        }
        return jing::session_search_json(store, query, scope, limit,
                                         since_ms, until_ms,
                                         channel, kind);
    };
    settings.compare_sessions =
        [&](std::string_view session_a, std::string_view session_b,
            std::size_t limit) -> std::string {
        return jing::session_compare_json(store, session_a, session_b,
                                          limit);
    };
    settings.merge_sessions =
        [&](std::string_view source_id, std::string_view target_id,
            std::optional<std::int64_t> from_seq,
            std::optional<std::int64_t> to_seq,
            std::size_t limit) -> std::string {
        return jing::session_merge_json(store, source_id, target_id,
                                        from_seq, to_seq, limit);
    };
    settings.read_session =
        [&](std::string_view session_id, std::uint64_t after_seq,
            std::size_t limit) -> std::string {
        return jing::session_read_json(store, session_id, after_seq,
                                      limit);
    };
    settings.read_artifact =
        [&](std::string_view artifact_id, std::uint64_t offset,
            std::uint64_t max_bytes) -> std::string {
        return jing::artifact_read_json(store, artifact_id, offset,
                                        max_bytes);
    };
    settings.search_operations =
        [&](std::string_view query, std::string_view workspace,
            std::int64_t since_ms, std::int64_t until_ms,
            std::size_t limit) -> std::string {
        return jing::operation_search_json(
            store, query, workspace, since_ms, until_ms, limit);
    };
    settings.backup_status =
        [&](std::size_t limit) -> std::string {
        return jing::backup_status_json(
            store,
            make_backup_agent_config(store,
                                     settings.workspace_root),
            limit);
    };
    settings.memory_status = [&store]() -> std::string {
        return jing::memory_status_json(store);
    };
    settings.backup_search =
        [&](std::string_view query, std::string_view kind,
            std::uint64_t before_id,
            std::size_t limit) -> std::string {
        return jing::backup_search_json(
            store, query, kind, before_id, limit);
    };
    settings.backup_inspect =
        [&](std::uint64_t backup_id, std::string_view path,
            std::size_t max_bytes) -> std::string {
        return jing::backup_inspect_json(
            store,
            make_backup_agent_config(store,
                                     settings.workspace_root),
            backup_id, path, max_bytes);
    };
    settings.backup_compare =
        [&](std::uint64_t backup_id_a, std::uint64_t backup_id_b,
            std::size_t limit) -> std::string {
        return jing::backup_compare_json(
            store,
            make_backup_agent_config(store,
                                     settings.workspace_root),
            backup_id_a, backup_id_b, limit);
    };
    settings.recovery_preview =
        [&](std::uint64_t backup_id,
            std::size_t limit) -> std::string {
        return jing::recovery_preview_json(
            store,
            make_backup_agent_config(store,
                                     settings.workspace_root),
            backup_id, limit);
    };
    settings.recovery_apply =
        [&](std::uint64_t backup_id,
            const std::vector<std::string> &paths,
            bool all, std::string_view call_id) -> std::string {
        return backup_jobs->submit_recovery(
            backup_id, paths, all, call_id);
    };
    settings.backup_run =
        [&](std::string_view kind,
            std::string_view call_id) -> std::string {
        return backup_jobs->submit_backup(kind, call_id);
    };
    settings.backup_verify =
        [&](std::uint64_t backup_id,
            std::string_view call_id) -> std::string {
        return backup_jobs->submit_verify(backup_id, call_id);
    };
    settings.backup_drill =
        [&](std::uint64_t backup_id,
            std::string_view call_id) -> std::string {
        return backup_jobs->submit_drill(backup_id, call_id);
    };
    settings.job_poll =
        [&](std::string_view job_id) -> std::string {
        return backup_jobs->poll(job_id);
    };
    settings.job_cancel =
        [&](std::string_view job_id) -> std::string {
        return backup_jobs->cancel(job_id);
    };
    settings.job_retry =
        [&](std::string_view job_id) -> std::string {
        return backup_jobs->retry(job_id);
    };
    // Same context rules as the window: desktop tools need a desktop
    // session (RPC mode has none), and large tool results fold into a
    // head+tail preview + artifact id. The store's own lock protects it.
    settings.tool_filter = [](std::string_view name) {
        return !name.starts_with("desktop_");
    };
    settings.tool_result_preview =
        [&store](std::string_view name,
                 std::string_view result) -> std::string {
        return jing::tool_result_preview(store, name, result).json;
    };
    settings.store_artifact =
        [&store](std::string_view text,
                 std::string_view media_type) -> std::string {
        const auto stored = store.put_artifact(text, media_type);
        return stored ? stored->id : std::string{};
    };
    settings.job_store_create =
        [&store](const std::string &req_json, const std::string &sid,
                 const std::string &call_id) -> std::string {
            const std::string id = store.create_job("shell", req_json, sid, call_id);
            if (!id.empty()) (void)store.start_job(id);
            return id;
        };
    settings.job_store_finish =
        [&store](const std::string &db_id, bool ok,
                 const std::string &res_json, const std::string &err) {
            (void)store.finish_job(db_id, ok, res_json, err);
        };
    settings.job_store_recent =
        [&store](const std::string &sid, std::size_t limit) -> nlohmann::json {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto &j : store.recent_jobs(200)) {
                if (j.kind != "shell") continue;
                if (!sid.empty() && j.session_id != sid) continue;
                arr.push_back(nlohmann::json{
                    {"job_id", j.call_id}, {"store_id", j.id},
                    {"status", j.status}, {"ok", j.status == "succeeded"},
                    {"result", j.result.substr(0, 4000)},
                    {"error", j.error}, {"created_at", j.created_at},
                    {"finished_at", j.finished_at}});
                if (arr.size() >= limit) break;
            }
            return arr;
        };
    auto tool_cp_merger = std::make_shared<jing::ToolCheckpointMerger>(
        store, settings.workspace_root.string());
    settings.before_tool =
        [tool_cp_merger](std::string_view tool, std::string_view arguments,
                         std::string_view call_id) {
        // DB-10：回合 worker 仅异步投递并合并连续工具备份，后台单 worker 合并 commit，不卡回合。
        tool_cp_merger->submit(tool, arguments, call_id);
    };
    settings.check_shell_command =
        [&](std::string_view command) -> std::string {
        return jing::backup_guard_shell_command(
            make_backup_agent_config(store,
                                     settings.workspace_root),
            command);
    };
    settings.check_write_path =
        [&](std::string_view path) -> std::string {
        return jing::backup_guard_write_path(
            make_backup_agent_config(store,
                                     settings.workspace_root),
            path);
    };
    settings.memory_search =
        [&](std::string_view query, std::size_t limit,
            std::int64_t since_ms, std::int64_t until_ms) -> std::string {
        return jing::memory_search_json(store, query, limit, since_ms,
                                        until_ms);
    };
    settings.operation_context =
        [&](std::uint64_t operation_id,
            std::size_t journal_limit) -> std::string {
        return jing::operation_context_with_provider_json(
            store, operation_id, journal_limit,
            settings.file_provider != nullptr
                ? settings.file_provider.get()
                : nullptr);
    };

    std::atomic<bool> running{false};
    std::atomic<bool> compact_running{false};
    std::atomic<bool> shutting_down{false};
    // 会话锁：正在运行回合的客户端。身份用不可复用的 generation（客户端
    // 断线后 id/label 会被回收复用，不能拿来判断“是不是同一个客户端”），
    // label 只用于显示。空闲时 generation 为 0。
    // 回合 worker 线程（审批请求路由）和主循环（锁检查/转交）都会碰它，
    // 用 mutex 保护；owner_mutex 只包着这一小段状态读写。
    std::mutex owner_mutex;
    std::string turn_owner_label;
    std::uint64_t turn_owner_generation = 0;
    jing::app::SessionRuntimeManager *owner_rt_mgr = nullptr;
    jing::SessionStore *owner_store = &store;
    auto owner_snapshot = [&]() -> std::string {
        if (owner_rt_mgr) {
            if (auto rt = owner_rt_mgr->find_slot(owner_store->current_id())) {
                const std::string lbl = rt->current_owner_client();
                if (!lbl.empty()) return lbl;
            }
        }
        return std::string{};
    };
    auto owner_generation_snapshot = [&]() -> std::uint64_t {
        if (owner_rt_mgr) {
            if (auto rt = owner_rt_mgr->find_slot(owner_store->current_id())) {
                return rt->current_owner_generation();
            }
        }
        return 0;
    };
    auto set_owner = [&](std::uint64_t generation, std::string label) {
        std::lock_guard lock(owner_mutex);
        turn_owner_generation = generation;
        turn_owner_label = std::move(label);
    };
    SshTunnel host_tunnel;
    std::thread worker;
    // M2：审批/提问统一按 request_id 分槽的注册表（替代进程单槽），共享给执行回调与主循环。
    jing::app::RpcModalRegistry modal_registry;
    jing::SessionExecutionStore exec_store(store);
    const int modal_ttl_ms = []() -> int {
        const char *v = std::getenv("JING_MODAL_TTL_MS");
        if (v == nullptr || *v == '\0') return 120000;
        const long n = std::strtol(v, nullptr, 10);
        return n >= 50 ? static_cast<int>(n) : 50;
    }();
    auto client_key_of = [](const std::shared_ptr<RpcClientConn> &c) -> std::string {
        if (!c) return "client-stdio";
        return "client-" + std::to_string(c->id) + "-g" +
               std::to_string(c->generation);
    };
    auto find_owner_client = [&]() -> std::pair<std::shared_ptr<RpcClientConn>, std::string> {
        const std::uint64_t og = owner_generation_snapshot();
        std::lock_guard lock(hub->mutex);
        for (const auto &client : hub->clients) {
            if (client && og != 0 && client->generation == og) {
                return {client, client_key_of(client)};
            }
        }
        return {nullptr, std::string{}};
    };
    auto emit_active_modals_to = [&](const std::shared_ptr<RpcClientConn> &target) {
        for (const auto &m : modal_registry.active_items()) {
            if (m.kind == "approval") {
                emit_to(target, rpcmsg::encode_approval_request(
                    m.payload.is_string() ? m.payload.get<std::string>() : std::string{},
                    m.request_id, m.session_id));
            } else {
                emit_to(target, rpcmsg::encode_question_request(
                    m.payload, m.request_id, m.session_id));
            }
        }
    };
    jing::app::SessionRuntimeManager *rt_mgr_ptr = nullptr;
    std::function<void()> rt_state_broadcast;
    std::function<void(const nlohmann::json &)> rt_emit_broadcast =
        [emit](const nlohmann::json &v) { emit(v); };
    jing::app::RuntimeHooks rt_hooks;

    rt_hooks.make_model = [&store, account, rt_emit_broadcast](
                              std::function<jing::Agent *()> get_agent,
                              const std::string &sid, jing::AgentSettings &rt_settings) -> jing::ModelFn {
        return [get_agent, sid, &rt_settings, &store, account, rt_emit_broadcast](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            jing::app::ModelBridgeOptions bridge_opts;
            bridge_opts.agent_getter = [get_agent]() -> jing::Agent * { return get_agent(); };
            bridge_opts.auth_mode_getter = [&store]() {
                return store.app_setting("deepseek_auth_mode").value_or("auto");
            };
            auto delta_cb = [sid, rt_emit_broadcast](jing::ModelDeltaKind kind, std::string_view text) {
                const char *event_name = "assistant_delta";
                if (kind == jing::ModelDeltaKind::reasoning) event_name = "reasoning_delta";
                else if (kind == jing::ModelDeltaKind::tool_call) event_name = "tool_call_delta";
                else if (kind == jing::ModelDeltaKind::server_tool) event_name = "server_tool";
                rt_emit_broadcast(nlohmann::json{{"type", rpcmsg::kTypeEvent},
                                                 {"event", event_name},
                                                 {"title", "景"},
                                                 {"text", std::string(text)},
                                                 {"session_id", sid}});
            };
            return jing::app::run_bridge_model(rt_settings, request, account.get(),
                                               bridge_opts, delta_cb);
        };
    };

    rt_hooks.make_approval = [modal_registry_ptr = &modal_registry, modal_ttl_ms, client_key_of, rt_emit_broadcast, &rt_mgr_ptr, &shutting_down, exec_store_ptr = &exec_store](
                                 const std::string &sid, std::function<jing::Agent *()> get_agent) -> jing::ApprovalFn {
        return [sid, modal_ttl_ms, rt_emit_broadcast, rt_mgr_ptr, &shutting_down, modal_registry_ptr, exec_store_ptr, get_agent](std::string_view command_text) -> bool {
            if (shutting_down.load() || (get_agent() && get_agent()->stop_requested())) return false;
            auto &mr = *modal_registry_ptr;
            auto &es = *exec_store_ptr;
            std::string owner_key = rt_mgr_ptr && rt_mgr_ptr->find_slot(sid)
                                        ? rt_mgr_ptr->find_slot(sid)->current_owner_key() : std::string{};
            if (!owner_key.empty() && owner_key.rfind("rpc_client:", 0) != 0) {
                owner_key = "rpc_client:" + owner_key;
            }
            auto slot = mr.create("approval", sid, "rt", std::string(command_text), owner_key);
            const std::string rid = slot->data.request_id;
            rt_emit_broadcast(rpcmsg::encode_approval_request(std::string(command_text), rid, sid));
            auto cancelled = [&]() { return shutting_down.load() || (get_agent() && get_agent()->stop_requested()); };
            auto result = mr.wait_for(slot, std::chrono::milliseconds(modal_ttl_ms), cancelled);
            if (!result.has_value()) return false;
            if (result->timed_out) {
                const std::string msg = "审批超时自动拒绝（TTL " + std::to_string(modal_ttl_ms) + "ms），request_id=" + rid + "，命令：" + std::string(command_text);
                (void)es.append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::process, "审批 · 超时（approval_timeout）", msg);
                rt_emit_broadcast(nlohmann::json{{"type", rpcmsg::kTypeEvent}, {"event", "approval_timeout"},
                                                 {"kind", "approval"}, {"request_id", rid}, {"session_id", sid},
                                                 {"title", "审批超时"}, {"text", msg}, {"allowed", false},
                                                 {"answered_by", "system:timeout"}});
                return false;
            }
            return result->allow && !cancelled();
        };
    };

    rt_hooks.make_question = [modal_registry_ptr = &modal_registry, modal_ttl_ms, rt_emit_broadcast, &rt_mgr_ptr, &shutting_down, exec_store_ptr = &exec_store](
                                 const std::string &sid, std::function<jing::Agent *()> get_agent) -> jing::QuestionFn {
        return [sid, modal_ttl_ms, rt_emit_broadcast, rt_mgr_ptr, &shutting_down, modal_registry_ptr, exec_store_ptr, get_agent](const jing::UserQuestion &value) -> std::optional<jing::UserQuestionAnswer> {
            if (shutting_down.load() || (get_agent() && get_agent()->stop_requested())) return std::nullopt;
            nlohmann::json options = nlohmann::json::array();
            for (const auto &o : value.options) options.push_back(nlohmann::json{{"label", o.label}, {"description", o.description}});
            const nlohmann::json qp = {{"header", value.header}, {"question", value.question},
                                       {"options", options}, {"allow_free_text", value.allow_free_text}};
            auto &mr = *modal_registry_ptr;
            auto &es = *exec_store_ptr;
            std::string owner_key = rt_mgr_ptr && rt_mgr_ptr->find_slot(sid)
                                        ? rt_mgr_ptr->find_slot(sid)->current_owner_key() : std::string{};
            if (!owner_key.empty() && owner_key.rfind("rpc_client:", 0) != 0) {
                owner_key = "rpc_client:" + owner_key;
            }
            auto slot = mr.create("question", sid, "rt", qp, owner_key);
            const std::string rid = slot->data.request_id;
            rt_emit_broadcast(rpcmsg::encode_question_request(qp, rid, sid));
            auto cancelled = [&]() { return shutting_down.load() || (get_agent() && get_agent()->stop_requested()); };
            auto result = mr.wait_for(slot, std::chrono::milliseconds(modal_ttl_ms), cancelled);
            if (!result.has_value()) return std::nullopt;
            if (result->timed_out) {
                const std::string msg = "提问超时按跳过处理（TTL " + std::to_string(modal_ttl_ms) + "ms），request_id=" + rid;
                (void)es.append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::process, "提问 · 超时（approval_timeout）", msg);
                rt_emit_broadcast(nlohmann::json{{"type", rpcmsg::kTypeEvent}, {"event", "approval_timeout"},
                                                 {"kind", "question"}, {"request_id", rid}, {"session_id", sid},
                                                 {"title", "提问超时"}, {"text", msg}, {"allowed", false},
                                                 {"answered_by", "system:timeout"}});
                return std::nullopt;
            }
            if (result->skipped || cancelled()) return std::nullopt;
            jing::UserQuestionAnswer ans;
            ans.skipped = false;
            ans.selected = result->selected;
            ans.text = result->text;
            return ans;
        };
    };

    rt_hooks.make_event = [&store, exec_store_ptr = &exec_store, &settings, rt_emit_broadcast](
                              std::function<jing::Agent *()> get_agent,
                              const std::string &fixed_sid) -> jing::EventFn {
        return [exec_store_ptr, &settings, rt_emit_broadcast, get_agent, fixed_sid](const jing::AgentEvent &value) {
            auto &exec_store = *exec_store_ptr;
            const std::string sid = fixed_sid.empty() ? value.session_id : fixed_sid;
            auto *ag = get_agent();
            if (!sid.empty()) {
                switch (value.kind) {
                    case jing::AgentEventKind::assistant_message:
                        (void)exec_store.append_to(sid, jing::Entry::Channel::conversation, jing::Entry::Kind::assistant, "景", value.text);
                        break;
                    case jing::AgentEventKind::tool_call: {
                        (void)exec_store.run_write_batch([&]() -> bool {
                            const std::uint64_t es = exec_store.append_to_seq(sid, jing::Entry::Channel::system, jing::Entry::Kind::tool, value.title, value.text);
                            if (es == 0) return false;
                            if (!value.call_id.empty()) {
                                std::error_code ce;
                                const auto cwd = std::filesystem::current_path(ce);
                                (void)exec_store.begin_operation_for(sid, value.call_id, value.title,
                                    operation_command_from_arguments(value.text), value.text,
                                    settings.workspace_root.string(), ce ? std::string{} : cwd.string(), es, settings.exec_host);
                            }
                            return true;
                        });
                        break;
                    }
                    case jing::AgentEventKind::tool_result: {
                        (void)exec_store.run_write_batch([&]() -> bool {
                            const std::uint64_t es = exec_store.append_to_seq(sid, jing::Entry::Channel::system, jing::Entry::Kind::tool, value.title + " · 结果", value.text);
                            if (es == 0) return false;
                            if (!value.call_id.empty()) (void)exec_store.finish_operation_for(sid, value.call_id, es, operation_pid_from_text(value.text));
                            return true;
                        });
                        break;
                    }
                    case jing::AgentEventKind::tool_output:
                        (void)exec_store.append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::tool,
                            value.title == "stderr" ? "shell · stderr" : "shell · stdout", value.text);
                        break;
                    case jing::AgentEventKind::queued_message: {
                        const std::uint64_t es = exec_store.append_to_seq(sid, jing::Entry::Channel::conversation, jing::Entry::Kind::user, "你", value.text);
                        if (value.history.is_array() && es != 0) (void)exec_store.save_user_checkpoint_for(sid, es, value.history);
                        break;
                    }
                    case jing::AgentEventKind::turn_cancelled:
                        (void)exec_store.append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::process, "控制 · 停止", value.text);
                        if (ag) persist_rpc_agent_history(exec_store, ag, sid);
                        break;
                    case jing::AgentEventKind::server_tool:
                        (void)exec_store.append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::process, "联网检索", value.text);
                        break;
                    case jing::AgentEventKind::job_finished:
                        (void)exec_store.append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::tool, "shell · 后台完成", value.text);
                        break;
                    case jing::AgentEventKind::error:
                        (void)exec_store.append_to(sid, jing::Entry::Channel::conversation, jing::Entry::Kind::error, jing::app::error_event_title(value.title, value.text), value.text);
                        break;
                    case jing::AgentEventKind::compaction:
                        (void)exec_store.append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::process, "上下文 · 压缩", value.text);
                        (void)exec_store.run_write_batch([&]() -> bool {
                            (void)exec_store.set_prompt_tokens_for(sid, 0);
                            (void)exec_store.set_context_window_cursor_for(sid, 0, ag ? ag->context_bytes_per_token() : 0.0);
                            return true;
                        });
                        break;
                    case jing::AgentEventKind::usage: {
                        try {
                            const auto u = nlohmann::json::parse(value.text);
                            if (u.is_object() && u.contains("prompt_tokens") && u["prompt_tokens"].is_number_integer()) {
                                const auto pt = u["prompt_tokens"].get<std::int64_t>();
                                if (pt >= 0) {
                                    (void)exec_store.run_write_batch([&]() -> bool {
                                        (void)exec_store.set_prompt_tokens_for(sid, static_cast<std::uint64_t>(pt));
                                        if (ag) (void)exec_store.set_context_window_cursor_for(sid, ag->context_prefix_start(), ag->context_bytes_per_token());
                                        return true;
                                    });
                                }
                            }
                        } catch (...) {}
                        break;
                    }
                    case jing::AgentEventKind::model_retry:
                        (void)exec_store.append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::process, "模型 · 重试", value.text);
                        break;
                    case jing::AgentEventKind::turn_finished:
                        if (ag) persist_rpc_agent_history(exec_store, ag, sid);
                        break;
                    default:
                        break;
                }
            }
            nlohmann::json ep = {{"type", rpcmsg::kTypeEvent}, {"event", rpc_event_name(value.kind)},
                                 {"title", value.title}, {"text", value.text}, {"session_id", sid}};
            if (!value.call_id.empty()) ep["call_id"] = value.call_id;
            rt_emit_broadcast(ep);
        };
    };

    {
        std::string model_name = store.model_setting();
        if (model_name.empty()) {
            model_name = base_model;
        }
        std::string effort = store.reasoning_effort_setting();
        if (effort.empty()) {
            effort = base_effort;
        }
        const auto permission = jing::parse_permission_mode(
            store.permission_mode_setting());
        settings.model = model_name;
        settings.reasoning_effort = effort;
        settings.permission_mode =
            permission.value_or(base_permission);
    }
    jing::ShellRunner current_shell = std::move(shell_runner);
    settings.timer_tool = true;
    settings.timer_load = [&store](const std::string &sid) -> std::string {
        return store.app_setting("session_timers:" + sid)
            .value_or("");
    };
    settings.timer_save =
        [&store](const std::string &sid, std::string_view value) -> bool {
        return store.set_app_setting("session_timers:" + sid, value);
    };
    settings.record_usage =
        [&store](const std::vector<jing::UsageLedgerRecord> &recs) -> bool {
        return store.record_usage_ledger(recs);
    };
    struct TitleTargetSession {
        std::mutex mutex;
        std::string session_id;
    };
    auto title_target = std::make_shared<TitleTargetSession>();
    title_target->session_id = store.current_id();
    settings.native_title = [&store, title_target](std::string_view title) {
        // 写标题必须写本轮归属的固定会话 ID，绝不在异步回调时动态读 store.current_id()
        //（回合期间若发生会话切换，动态游标会把标题写到切换后的别的会话头上）。
        std::string sid;
        {
            std::lock_guard<std::mutex> lock(title_target->mutex);
            sid = title_target->session_id;
        }
        if (!sid.empty()) {
            (void)store.rename_session(sid, title);
        }
    };
    auto rt_cfg = jing::app::RuntimeManagerConfig::from_env();
    rt_hooks.on_turn_start = [exec_store_ptr = &exec_store, rt_emit_broadcast, &rt_state_broadcast, &rt_mgr_ptr](const jing::PromptEnvelope &env, const std::string &sid) {
        auto &es = *exec_store_ptr;
        std::uint64_t entry_id = 0;
        if (!env.already_logged) {
            if (env.source == "timer") {
                entry_id = es.append_to_seq(sid, jing::Entry::Channel::system, jing::Entry::Kind::process, "定时 · 触发", env.text);
            } else {
                entry_id = es.append_to_seq(sid, jing::Entry::Channel::conversation, jing::Entry::Kind::user, "你", env.text);
            }
        }
        if (entry_id != 0) {
            if (!env.media.empty()) {
                (void)es.set_entry_artifact(sid, entry_id, env.media.front().artifact_id);
            }
            if (env.source != "timer" && rt_mgr_ptr) {
                if (auto rt_cur = rt_mgr_ptr->find_slot(sid)) {
                    if (rt_cur->agent()) {
                        (void)es.save_user_checkpoint_for(sid, entry_id, rt_cur->agent()->history());
                    }
                }
            }
        }
        nlohmann::json announced = {{"type", rpcmsg::kTypeEvent}, {"event", rpcmsg::kEventQueuedMessage},
                                    {"title", "景"}, {"text", env.text}, {"session_id", sid}};
        if (!env.client_msg_id.empty()) announced["client_msg_id"] = env.client_msg_id;
        if (!env.media.empty()) announced["artifact_id"] = env.media.front().artifact_id;
        rt_emit_broadcast(announced);
        if (rt_state_broadcast) rt_state_broadcast();
    };
    rt_hooks.on_timer_fired = [rt_emit_broadcast, &rt_state_broadcast](const std::string &sid, const std::string &text) {
        rt_emit_broadcast(nlohmann::json{{"type", rpcmsg::kTypeEvent},
                                         {"event", rpcmsg::kEventTimerFired},
                                         {"title", "定时"}, {"text", text},
                                         {"session_id", sid}});
        if (rt_state_broadcast) rt_state_broadcast();
    };
    rt_hooks.on_running_changed = [&rt_state_broadcast](const std::string &, bool) {
        if (rt_state_broadcast) rt_state_broadcast();
    };
    rt_hooks.on_job_done = [exec_store_ptr = &exec_store, rt_emit_broadcast](const std::string &sid, const std::string &summary) {
        (void)exec_store_ptr->append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::tool, "后台任务 · 完成摘要（已备好）", summary);
        rt_emit_broadcast(nlohmann::json{{"type", rpcmsg::kTypeEvent}, {"event", "job_digest_ready"},
                                         {"title", "后台任务已完成"}, {"text", summary}, {"session_id", sid}});
    };
    rt_hooks.save_history = [exec_store_ptr = &exec_store](const std::string &sid, const nlohmann::json &hist) {
        if (!sid.empty() && hist.is_array()) (void)exec_store_ptr->save_agent_history_for(sid, hist);
    };
    rt_hooks.read_bool_setting = [&store](const std::string &sid, const std::string &key, bool fallback) {
        auto v = store.app_setting(key + ":" + sid);
        if (!v.has_value()) return fallback;
        return *v == "1" || *v == "true";
    };
    rt_hooks.refresh_timeouts = [&store](const std::string &sid, jing::AgentSettings &s) {
        jing::app::apply_timeout_overrides_for_sid(
            s, sid, [&store](const std::string &key) -> std::optional<std::string> {
                return store.app_setting(key);
            });
    };
    jing::AgentSettings base_settings_copy = settings;
    auto settings_factory = [base_settings_copy, &store](const std::string &sid) -> jing::AgentSettings {
        jing::AgentSettings s = base_settings_copy;
        const std::string db_path = session_root() + "/jing.sqlite3";
        sqlite3 *rdb = nullptr;
        if (sqlite3_open_v2(db_path.c_str(), &rdb, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) == SQLITE_OK && rdb) {
            (void)sqlite3_exec(rdb, "PRAGMA query_only=ON;", nullptr, nullptr, nullptr);
            sqlite3_stmt *st = nullptr;
            if (sqlite3_prepare_v2(rdb, "SELECT model, reasoning_effort, permission_mode FROM session_settings WHERE session_id = ? LIMIT 1", -1, &st, nullptr) == SQLITE_OK) {
                sqlite3_bind_text(st, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
                if (sqlite3_step(st) == SQLITE_ROW) {
                    const unsigned char *m = sqlite3_column_text(st, 0);
                    const unsigned char *e = sqlite3_column_text(st, 1);
                    const unsigned char *p = sqlite3_column_text(st, 2);
                    if (m && *m) s.model = reinterpret_cast<const char *>(m);
                    if (e && *e) s.reasoning_effort = reinterpret_cast<const char *>(e);
                    if (p && *p) {
                        if (auto pm = jing::parse_permission_mode(reinterpret_cast<const char *>(p))) {
                            s.permission_mode = *pm;
                        }
                    }
                }
            }
            if (st) sqlite3_finalize(st);
            // 会话级工作目录覆盖（存 app_settings KV，避免抢 SessionStore 写锁在 slots_mu_ 下调用）：
            sqlite3_stmt *wst = nullptr;
            if (sqlite3_prepare_v2(rdb, "SELECT value FROM app_settings WHERE key = ? LIMIT 1", -1, &wst, nullptr) == SQLITE_OK && wst) {
                const std::string key = "workspace_root:" + sid;
                sqlite3_bind_text(wst, 1, key.c_str(), -1, SQLITE_TRANSIENT);
                if (sqlite3_step(wst) == SQLITE_ROW) {
                    const unsigned char *v = sqlite3_column_text(wst, 0);
                    if (v && *v) {
                        (void)jing::app::apply_workspace_root_for_sid(
                            s, reinterpret_cast<const char *>(v));
                    }
                }
            }
            if (wst) sqlite3_finalize(wst);
            sqlite3_close(rdb);
        }
        s.native_title = [&store, sid](std::string_view title) {
            (void)store.rename_session(sid, title);
        };
        return s;
    };
    auto shell_factory = [&current_shell](const std::string &) -> jing::ShellRunner {
        return current_shell;
    };
    auto history_loader = [exec_store_ptr = &exec_store](const std::string &sid) -> nlohmann::json {
        const auto h = exec_store_ptr->stored_history_for(sid);
        return h.is_array() ? h : nlohmann::json::array();
    };
    auto known_sessions = [&store]() -> std::vector<std::string> {
        std::vector<std::string> ids;
        for (const auto &sm : store.sessions()) ids.push_back(sm.id);
        return ids;
    };
    auto has_timers = [&store](const std::string &sid) -> bool {
        auto v = store.app_setting("session_timers:" + sid);
        return v.has_value() && !v->empty() && *v != "[]";
    };
    auto rt_manager = std::make_unique<jing::app::SessionRuntimeManager>(
        rt_cfg, rt_hooks, settings_factory, shell_factory, history_loader,
        known_sessions, has_timers);
    rt_mgr_ptr = rt_manager.get();
    owner_rt_mgr = rt_manager.get();

    auto apply_session_settings = [&]() {
        std::string model_name = store.model_setting();
        if (model_name.empty()) model_name = base_model;
        std::string effort = store.reasoning_effort_setting();
        if (effort.empty()) effort = base_effort;
        const auto permission = jing::parse_permission_mode(store.permission_mode_setting());
        settings.model = model_name;
        settings.reasoning_effort = effort;
        settings.provider = is_kimi_model(model_name) ? "kimi" : "deepseek";
        settings.permission_mode = permission.value_or(base_permission);
        std::lock_guard<std::mutex> lock(title_target->mutex);
        title_target->session_id = store.current_id();
    };
    apply_session_settings();

    auto write_export = [&](std::string_view content,
                            const std::filesystem::path &path) {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream) {
            return false;
        }
        stream.write(content.data(),
                     static_cast<std::streamsize>(content.size()));
        return stream.good();
    };
    auto stop_worker = [&]() {
        modal_registry.cancel_all("system:stop");
        if (rt_manager) {
            for (const auto &rt : rt_manager->all_slots_snapshot()) {
                if (rt && rt->is_running()) rt->abort_turn();
            }
        }
    };
    auto reap_if_turn_loop_finished = [&]() {};

    auto view_sid_of = [&store](const std::shared_ptr<RpcClientConn> &c) -> std::string {
        if (c && !c->viewing_sid.empty()) return c->viewing_sid;
        return store.current_id();
    };
    auto session_snapshot_json = [&]() -> nlohmann::json {
        nlohmann::json sessions = nlohmann::json::array();
        for (const auto &summary : store.sessions()) {
            sessions.push_back({
                {"id", summary.id},
                {"title", summary.title},
                {"parent_id", summary.parent_id},
                {"archived", summary.archived},
                {"entry_count", summary.entry_count},
                {"updated_at", summary.updated_at},
            });
        }
        return {{"sessions", sessions},
                {"current", store.current_id()},
                {"title", store.current_title()}};
    };
    auto broadcast_sessions = [&]() {
        nlohmann::json payload = session_snapshot_json();
        payload["type"] = "session";
        emit(payload);
    };
    auto broadcast_state = [&]() {
        const bool is_running = rt_manager && rt_manager->is_running(store.current_id());
        nlohmann::json payload;
        {
            payload = {
                {"type", rpcmsg::kTypeState},
                {"busy", is_running},
                {"lock_owner", is_running ? owner_snapshot()
                                          : std::string()},
                {"queued", (rt_manager ? rt_manager->queued_count(store.current_id()) : std::size_t{0})},
                {"session_id", store.current_id()},
                {"title", store.current_title()},
                {"host", active_host},
                // 会话设置属于服务端 Agent：GUI 客户端据此显示/同步，
                // 不再只改本地 mirror 而让服务端继续按旧权限审批。
                {"model", settings.model},
                {"reasoning_effort", settings.reasoning_effort},
                {"permission_mode",
                 std::string(jing::permission_mode_key(
                     settings.permission_mode))},
            };
        }
        const std::uint64_t owner_generation =
            is_running ? owner_generation_snapshot() : 0;
        std::vector<std::shared_ptr<RpcClientConn>> snapshot;
        {
            std::lock_guard lock(hub->mutex);
            snapshot = hub->clients;
        }
        for (const auto &client : snapshot) {
            if (!client) {
                continue;
            }
            nlohmann::json per = payload;
            per["you"] = client->label;
            // Per-client: am I the lock holder (generation match, so a
            // recycled "A" label never inherits a stale lock).
            per["mine"] = is_running && owner_generation != 0 &&
                          client->generation == owner_generation;
            per["dropped"] = client->dropped.load();
            emit_to(client, per);
        }
    };
    rt_state_broadcast = [&]() { broadcast_state(); };

    int listen_fd = -1;
    std::string listen_path;
    if (serve) {
        listen_path = session_root() + "/rpc-server.sock";
        ::unlink(listen_path.c_str());
        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (fd >= 0 &&
            listen_path.size() + 1 <= sizeof(address.sun_path)) {
            std::memcpy(address.sun_path, listen_path.c_str(),
                        listen_path.size() + 1);
            if (::bind(fd, reinterpret_cast<const sockaddr *>(&address),
                       sizeof(address)) == 0 &&
                ::listen(fd, 16) == 0) {
                (void)::chmod(listen_path.c_str(), 0600);
                listen_fd = fd;
            }
        }
        if (listen_fd < 0) {
            if (fd >= 0) {
                ::close(fd);
            }
            std::fprintf(stderr, "rpc server socket %s failed: %s\n",
                         listen_path.c_str(), std::strerror(errno));
            listen_path.clear();
        }
    }
    if (listen_fd >= 0) {
        jrpc_hub->start_accept(listen_fd);
    }
    if (primary_client) {
        jrpc_hub->start_client_threads(primary_client);
    }
    {
        std::lock_guard lock(hub->mutex);
        RpcClientEvent wake;
        wake.wake = true;
        hub->events.push_back(std::move(wake));
    }
    hub->cv.notify_all();

    // sigwait 线程接收已屏蔽的 SIGTERM/SIGINT，把唤醒事件投进 hub
    // 事件队列；主循环看到 terminate_requested 后 break 去走统一清理。
    std::atomic<bool> terminate_requested{false};
    std::thread signal_thread;
    if (serve) {
        signal_thread = std::thread([&]() {
            int signal_number = 0;
            if (::sigwait(&rpc_signal_set, &signal_number) == 0) {
                terminate_requested.store(true);
                {
                    std::lock_guard lock(hub->mutex);
                    hub->events.push_back(RpcClientEvent{});
                }
                hub->cv.notify_all();
            }
        });
    }


    auto post_to_main_loop = [&](std::function<void()> task) {
        {
            std::lock_guard lock(hub->mutex);
            RpcClientEvent item;
            item.task = std::move(task);
            hub->events.push_back(std::move(item));
        }
        hub->cv.notify_all();
    };
    bool host_select_in_progress = false;


    auto any_client_left = [&]() {
        std::lock_guard lock(hub->mutex);
        return !hub->clients.empty();
    };
    auto client_generation_alive = [&](std::uint64_t gen) -> bool {
        if (gen == 0) return true;
        std::lock_guard lock(hub->mutex);
        for (const auto &c : hub->clients) {
            if (c && c->generation == gen && c->alive.load()) return true;
        }
        return false;
    };
    auto drop_queue_for_dead_clients = [&]() {
        if (!rt_manager) return;
        for (const auto &rt : rt_manager->all_slots_snapshot()) {
            if (!rt) continue;
            rt->inbox()->remove_where([&](const jing::PromptEnvelope &e) {
                return e.client_generation != 0 &&
                       !client_generation_alive(e.client_generation);
            });
        }
    };
    // 终结一个客户端：移出列表、回收编号、叫醒并 join 它的 reader/writer
    // 线程、关闭 fd（primary 的 stdin/stdout 不关）。drain_writes=true 时
    // 先让 writer 把队列里已有的内容（如 shutdown 的响应）写完。
    auto retire_client = [&](const std::shared_ptr<RpcClientConn> &conn,
                             bool drain_writes) {
        jrpc_hub->retire_client(conn, drain_writes);
    };
    // 持锁客户端断开/退出后把会话锁转交给下一个活跃客户端（先到先得），
    // 并把挂着的审批请求重发给它；否则回合可能卡在没人能停的状态。
    auto hand_off_lock = [&](const std::string &left_label) {
        std::shared_ptr<RpcClientConn> successor;
        {
            std::lock_guard lock(hub->mutex);
            for (const auto &client : hub->clients) {
                if (client && client->alive.load()) {
                    successor = client;
                    break;
                }
            }
        }
        if (!successor) {
            return;
        }
        set_owner(successor->generation, successor->label);
        if (rt_manager) {
            if (auto rt_cur = rt_manager->find_slot(store.current_id())) {
                rt_cur->transfer_owner(successor->label,
                                       ("rpc_client:" + client_key_of(successor)),
                                       successor->generation);
            }
        }
        emit_to(successor,
                {{"type", rpcmsg::kTypeEvent},
                 {"event", rpcmsg::kEventError},
                 {"title", "景"},
                 {"text", "客户端 " + left_label +
                              " 已断开，会话锁已转交给你"
                              "（可发 abort 停止当前回合）"}});
        emit_active_modals_to(successor);
    };

    // 后台线程（host.select 的 ssh 隧道/环境探测、session.export 的导出
    // 写盘）不阻塞主循环；完成后把收尾工作 post 回主循环线程执行。
    struct BackgroundPoolState {
        std::mutex mutex;
        std::condition_variable cv;
        std::deque<std::function<void()>> tasks;
        bool stopping = false;
    };
    auto bg_pool = std::make_shared<BackgroundPoolState>();
    std::vector<std::thread> bg_pool_threads;
    constexpr std::size_t kBgPoolThreads = 4;
    constexpr std::size_t kBgPoolMaxQueue = 64;
    for (std::size_t pi = 0; pi < kBgPoolThreads; ++pi) {
        bg_pool_threads.emplace_back([bg_pool]() {
            for (;;) {
                std::function<void()> task;
                {
                    std::unique_lock<std::mutex> lock(bg_pool->mutex);
                    bg_pool->cv.wait(lock, [&] {
                        return bg_pool->stopping || !bg_pool->tasks.empty();
                    });
                    if (bg_pool->stopping && bg_pool->tasks.empty()) {
                        return;
                    }
                    task = std::move(bg_pool->tasks.front());
                    bg_pool->tasks.pop_front();
                }
                try {
                    task();
                } catch (...) {
                }
            }
        });
    }
    auto spawn_background = [bg_pool](std::function<void()> work) -> bool {
        {
            std::lock_guard<std::mutex> lock(bg_pool->mutex);
            if (bg_pool->stopping || bg_pool->tasks.size() >= kBgPoolMaxQueue) {
                return false;
            }
            bg_pool->tasks.push_back(std::move(work));
        }
        bg_pool->cv.notify_one();
        return true;
    };
    auto maybe_fire_timer = [&]() -> bool {
        return rt_manager ? rt_manager->fire_due_timers_now() > 0 : false;
    };

    for (;;) {
        RpcClientEvent item;
        bool has_item = false;
        {
            std::unique_lock lock(hub->mutex);
            hub->cv.wait_for(lock, std::chrono::milliseconds(200), [&] {
                return !hub->events.empty();
            });
            if (!hub->events.empty()) {
                item = std::move(hub->events.front());
                hub->events.pop_front();
                has_item = true;
            }
        }
        if (terminate_requested.load()) {
            break;
        }
        if (!has_item) {
            (void)maybe_fire_timer();
            continue;
        }
        if (item.task) {
            item.task();
            continue;
        }
        if (item.connected && item.client &&
            item.client->alive.load()) {
            emit_active_modals_to(item.client);
            continue;
        }
        if (item.wake) {
            broadcast_state();
            broadcast_sessions();
            continue;
        }
        if (item.closed) {
            const std::string left_label =
                item.client ? item.client->label : std::string();
            const bool was_owner =
                item.client &&
                item.client->generation == owner_generation_snapshot();
            retire_client(item.client, /*drain_writes=*/false);
            drop_queue_for_dead_clients();
            if (!any_client_left()) {
                if (!headless) {
                    break;
                }
                // headless 守护进程：客户端都走了也继续当服务器。没人能
                // 审批/停止的回合先停掉，清空会话锁，等新客户端接入。
                // M4：headless 守护进程在客户端全部离开后保持后台槽位回合继续运行。
                set_owner(0, std::string());
                broadcast_state();
                continue;
            }
            if (was_owner && rt_manager->is_running(store.current_id())) {
                hand_off_lock(left_label);
            }
            broadcast_state();
            continue;
        }
        current_client = item.client;
        if (!current_client || !current_client->alive.load()) {
            continue;
        }
        const std::string &line = item.line;
        if (line.empty()) {
            continue;
        }
        nlohmann::json command;
        try {
            command = nlohmann::json::parse(line);
        } catch (const std::exception &error) {
            response(nullptr, false, nlohmann::json::object(),
                     std::string("无效 JSON: ") + error.what());
            continue;
        }
        if (!command.is_object()) {
            response(nullptr, false, nlohmann::json::object(),
                     "命令必须是 JSON object");
            continue;
        }
        const nlohmann::json id =
            command.contains("id") ? command["id"] : nlohmann::json(nullptr);
        const std::string type = command.value("type", "");
        {
            std::string proto_error;
            if (!rpcmsg::validate_command_protocol(command, proto_error)) {
                emit_to(current_client,
                        nlohmann::json{{"type", rpcmsg::kTypeResponse},
                                       {"id", id},
                                       {"ok", false},
                                       {"code", "protocol_mismatch"},
                                       {"error", proto_error},
                                       {"expected_protocol", rpcmsg::kRpcProtocol}});
                continue;
            }
        }
        if (type == rpcmsg::kCmdHello) {
            if (current_client && current_client->viewing_sid.empty()) {
                current_client->viewing_sid = store.current_id();
            }
            response(id, true,
                     nlohmann::json{{"protocol", rpcmsg::kRpcProtocol},
                                    {"session_id", view_sid_of(current_client)},
                                    {"name", "景"}});
            continue;
        }
        const std::string requester_label =
            current_client ? current_client->label : std::string();
        const std::uint64_t requester_generation =
            current_client ? current_client->generation : 0;
        const std::string owner_now = owner_snapshot();
        const std::uint64_t owner_generation_now =
            owner_generation_snapshot();
        // M2：收紧 answers_pending 盲目豁免——非 owner 应答必须携带真实存在、
        // 类型匹配的 request_id 才允许绕过会话锁门禁；owner 自身应答可豁免门禁，
        // 但仍会在下面分支里按精确规则校验。
        const std::string gate_req_rid = rpcmsg::read_string(command, "request_id");
        const std::string gate_kind = type == rpcmsg::kCmdQuestion ? "question" : "approval";
        const bool is_modal_cmd =
            type == rpcmsg::kCmdApproval || type == rpcmsg::kCmdQuestion;
        const bool is_owner_requester =
            (owner_generation_now == 0 && requester_generation == 0) ||
            (owner_generation_now != 0 && requester_generation == owner_generation_now);
        const bool answers_pending =
            is_modal_cmd &&
            (is_owner_requester ||
             (modal_registry.active_count(gate_kind) > 0 &&
              modal_registry.has_active(gate_req_rid, gate_kind)));
        if (rt_manager->is_running(store.current_id()) && owner_generation_now != 0 &&
            requester_generation != owner_generation_now &&
            !answers_pending &&
            type != "prompt" &&
            type != "shutdown" && type != "get_state" &&
            type != "session.list" && type != "session.entries" &&
            type != "session.workspace" &&
            type != "session.open" && type != "session.fork" &&
            type != "session.fork_from" &&
            type != "artifact.read" && type != "host.list" &&
            type != "usage.summary" && type != "usage.export" && type != "storage.reconcile") {
            // 会话被客户端 A 锁定：其它客户端的写操作一律拒绝
            const std::string message =
                "客户端 " + owner_now + " 正在工作中（会话已锁定）";
            response(id, false, nlohmann::json::object(), message);
            emit_to(current_client,
                    {{"type", rpcmsg::kTypeEvent}, {"event", rpcmsg::kEventError},
                     {"title", "景"}, {"text", message}});
            continue;
        }
        if (type == rpcmsg::kCmdPrompt) {
            std::string text;
            std::string client_msg_id;
            if (!rpcmsg::decode_prompt(command, text, client_msg_id)) {
                response(id, false, nlohmann::json::object(),
                         "prompt 需要字符串 text");
                continue;
            }
            auto attached = prompt_image_attachment(command, store);
            if (!attached) {
                response(id, false, nlohmann::json::object(), attached.error());
                continue;
            }
            std::vector<jing::AgentMediaDescriptor> media =
                std::move(*attached);
            std::string file_path;
            std::string file_purpose = "auto";
            if (command.contains("file_path") && command["file_path"].is_string()) {
                file_path = command["file_path"].get<std::string>();
            }
            if (command.contains("file_purpose") && command["file_purpose"].is_string()) {
                file_purpose = command["file_purpose"].get<std::string>();
            }
            if (!file_path.empty()) {
                std::string eff_p;
                std::uint64_t fsz = 0;
                std::string ferr;
                if (!jing::validate_document_file_input(
                        file_path, file_purpose, eff_p, fsz, ferr)) {
                    response(id, false, nlohmann::json::object(), ferr);
                    continue;
                }
            }
            const std::string req_session_id = rpcmsg::read_string(command, "session_id");
            const bool explicit_session_id = !req_session_id.empty();
            const std::string target_session_id =
                explicit_session_id ? req_session_id : view_sid_of(current_client);
            if (explicit_session_id) {
                bool target_exists = false;
                for (const auto &s : store.sessions()) {
                    if (s.id == target_session_id) {
                        target_exists = true;
                        break;
                    }
                }
                if (!target_exists) {
                    response(id, false,
                             nlohmann::json{{"session_id", target_session_id}},
                             "目标会话不存在: " + target_session_id);
                    continue;
                }
            }
            if (!has_non_space(text)) {
                response(id, false, nlohmann::json::object(),
                         "prompt 不能为空");
                continue;
            }
            if (text.size() > kMaxPromptBytes) {
                response(id, false, nlohmann::json::object(),
                         "prompt 文本过长（最多 1 MiB）");
                continue;
            }
            // M4：按 session_id 真并行路由到 SessionRuntimeManager（各会话固定槽位、独立 Agent、独立 SessionInbox）。
            const bool cross_session_target =
                target_session_id != view_sid_of(current_client);
            const std::string intent_param = rpcmsg::read_string(command, "intent");
            jing::PromptIntent intent;
            if (!intent_param.empty()) {
                intent = jing::parse_prompt_intent(intent_param, jing::PromptIntent::NextTurn);
            } else {
                const bool target_busy = rt_manager->is_running(target_session_id);
                const bool owner_insert = target_busy && !cross_session_target &&
                    owner_generation_now != 0 && requester_generation == owner_generation_now;
                intent = owner_insert ? jing::PromptIntent::SteerNextStep
                                      : jing::PromptIntent::NextTurn;
            }
            const bool target_busy_now = rt_manager->is_running(target_session_id);
            if (intent == jing::PromptIntent::SteerNextStep && target_busy_now && !media.empty()) {
                response(id, false, nlohmann::json::object(),
                         "当前回合运行中，带图片消息请用 intent=next_turn 排队");
                continue;
            }
            jing::PromptEnvelope env;
            env.session_id = target_session_id;
            env.text = text;
            env.media = media;
            env.intent = intent;
            env.source = "rpc.prompt";
            env.client_msg_id = client_msg_id;
            env.file_path = file_path;
            env.file_purpose = file_purpose;
            env.client_generation = requester_generation;
            env.owner_label = requester_label;
            env.reply_target = client_key_of(current_client);
            if (intent == jing::PromptIntent::NextTurn) {
                if (auto rt_existing = rt_manager->find_slot(target_session_id)) {
                    if (requester_generation != 0 &&
                        rt_existing->inbox()->count_for_client(requester_generation) >= kMaxQueuedPromptsPerClient) {
                        response(id, false, nlohmann::json::object(),
                                 "该客户端排队已满（最多 " +
                                     std::to_string(kMaxQueuedPromptsPerClient) + " 条）");
                        continue;
                    }
                    if (rt_existing->queued_count() >= kMaxQueuedPrompts) {
                        response(id, false, nlohmann::json::object(),
                                 "排队已满（最多 " + std::to_string(kMaxQueuedPrompts) + " 条）");
                        continue;
                    }
                }
            }
            nlohmann::json first_resp = {{"accepted", true}, {"session_id", target_session_id},
                                         {"intent", jing::prompt_intent_name(intent)}};
            auto sr = rt_manager->submit(std::move(env), first_resp);
            if (sr.duplicate) {
                nlohmann::json d = sr.first_response.is_object() ? sr.first_response : nlohmann::json{{"accepted", true}};
                d["deduplicated"] = true;
                response(id, true, std::move(d));
                continue;
            }
            if (!sr.accepted) {
                response(id, false, nlohmann::json{{"reason", sr.reason}},
                         "排队已满，请稍后重试（" + sr.reason + "）");
                continue;
            }
            if (!cross_session_target && target_busy_now &&
                intent != jing::PromptIntent::SteerNextStep &&
                owner_generation_now != 0 && requester_generation != owner_generation_now) {
                const std::string owner = owner_now.empty() ? std::string("其他客户端") : "客户端 " + owner_now;
                const std::string message = owner + " 正在工作中（会话已锁定），已排队（第 " +
                    std::to_string(sr.position) + " 位）";
                response(id, false, nlohmann::json::object(), message);
                emit_to(current_client,
                        {{"type", rpcmsg::kTypeEvent}, {"event", rpcmsg::kEventError},
                         {"title", "景"}, {"text", message},
                         {"session_id", target_session_id}});
                broadcast_state();
                continue;
            }
            if (intent == jing::PromptIntent::SteerNextStep) {
                response(id, true, {{"accepted", true}, {"queued", true},
                                    {"session_id", target_session_id}, {"intent", "steer"}});
            } else {
                nlohmann::json ok_data = {{"accepted", true}, {"session_id", target_session_id}};
                if (sr.queued) {
                    ok_data["queued"] = true;
                    ok_data["position"] = sr.position;
                }
                response(id, true, std::move(ok_data));
            }
            broadcast_state();
            continue;
        }
        if (type == rpcmsg::kCmdAbort) {
            const std::string ab_sid_param = rpcmsg::read_string(command, "session_id");
            const std::string ab_sid = !ab_sid_param.empty() ? ab_sid_param : view_sid_of(current_client);
            if (!rt_manager->is_running(ab_sid) && rt_manager->queued_count(ab_sid) == 0) {
                response(id, false, nlohmann::json::object(),
                         "当前没有运行中的回合");
                continue;
            }
            (void)modal_registry.cancel_matching(
                [&](const jing::app::PendingModal &m) { return m.session_id == ab_sid; },
                "client:abort");
            const auto unsent = rt_manager->abort_session(ab_sid);
            nlohmann::json queued = nlohmann::json::array();
            for (const auto &msg : unsent) queued.push_back(msg);
            response(id, true, {{"aborting", true}, {"queued", queued},
                                {"session_id", ab_sid}});
            broadcast_state();
            continue;
        }
        if (type == rpcmsg::kCmdApproval) {
            const std::string req_rid = rpcmsg::read_string(command, "request_id");
            const bool allow = rpcmsg::decode_approval_allow(command);
            const std::string actor = "rpc_client:" + client_key_of(current_client);
            jing::app::RpcModalRegistry::ResolveResult rr;
            if (!req_rid.empty()) {
                rr = modal_registry.resolve(req_rid, allow, false, "", "",
                                            actor, "approval");
            } else {
                rr = modal_registry.resolve_unique_for_owner(
                    actor, "approval", allow, false, "", "", actor);
            }
            if (!rr.ok) {
                response(id, false, nlohmann::json{{"request_id", req_rid}},
                         rr.error);
                continue;
            }
            const bool delegated =
                !rr.item.owner_client_id.empty() &&
                rr.item.owner_client_id != actor;
            const std::string trace_text =
                "request_id=" + rr.item.request_id +
                " allowed=" + (allow ? "true" : "false") +
                " answered_by=" + actor +
                (delegated ? "（协作代答）" : "（归属客户端应答）");
            (void)exec_store.append_to(
                rr.item.session_id, jing::Entry::Channel::system,
                jing::Entry::Kind::process, "审批 · 结果留痕", trace_text);
            emit({{"type", rpcmsg::kTypeEvent},
                  {"event", "approval_resolved"},
                  {"kind", "approval"},
                  {"request_id", rr.item.request_id},
                  {"session_id", rr.item.session_id},
                  {"allowed", allow},
                  {"answered_by", actor},
                  {"delegated", delegated},
                  {"title", "审批结果"},
                  {"text", trace_text}});
            response(id, true, {{"resolved", true},
                                {"allowed", allow},
                                {"request_id", rr.item.request_id},
                                {"answered_by", actor}});
            continue;
        }
        if (type == rpcmsg::kCmdQuestion) {
            bool skipped = false;
            std::string selected;
            std::string text_ans;
            rpcmsg::decode_question(command, skipped, selected, text_ans);
            const std::string req_rid = rpcmsg::read_string(command, "request_id");
            const std::string actor = "rpc_client:" + client_key_of(current_client);
            jing::app::RpcModalRegistry::ResolveResult rr;
            if (!req_rid.empty()) {
                rr = modal_registry.resolve(req_rid, false, skipped, selected,
                                            text_ans, actor, "question");
            } else {
                rr = modal_registry.resolve_unique_for_owner(
                    actor, "question", false, skipped, selected, text_ans, actor);
            }
            if (!rr.ok) {
                response(id, false, nlohmann::json{{"request_id", req_rid}},
                         rr.error);
                continue;
            }
            const std::string trace_text =
                "request_id=" + rr.item.request_id +
                " skipped=" + (rr.item.skipped ? "true" : "false") +
                " selected=" + rr.item.selected + " answered_by=" + actor;
            (void)exec_store.append_to(
                rr.item.session_id, jing::Entry::Channel::system,
                jing::Entry::Kind::process, "提问 · 结果留痕", trace_text);
            emit({{"type", rpcmsg::kTypeEvent},
                  {"event", "approval_resolved"},
                  {"kind", "question"},
                  {"request_id", rr.item.request_id},
                  {"session_id", rr.item.session_id},
                  {"skipped", rr.item.skipped},
                  {"answered_by", actor},
                  {"title", "提问结果"},
                  {"text", trace_text}});
            response(id, true,
                     {{"resolved", true},
                      {"skipped", rr.item.skipped},
                      {"selected", rr.item.selected},
                      {"text", rr.item.text},
                      {"request_id", rr.item.request_id},
                      {"answered_by", actor}});
            continue;
        }
        if (type == rpcmsg::kCmdCompact) {
            const std::string compact_param = rpcmsg::read_string(command, "session_id");
            const std::string compact_sid = compact_param.empty() ? view_sid_of(current_client) : compact_param;
            if (rt_manager->is_running(compact_sid) || rt_manager->queued_count(compact_sid) > 0) {
                response(id, false, nlohmann::json::object(),
                         "当前任务运行中，完成后再压缩上下文");
                continue;
            }
            auto compact_client = current_client;
            const nlohmann::json compact_reply_id = id;
            rt_manager->request_compact(compact_sid,
                [post_to_main_loop, compact_client, compact_reply_id, respond_to, &shutting_down, &broadcast_state](bool compacted, std::string err_text) mutable {
                    post_to_main_loop([compact_client, compact_reply_id, compacted, err_text, respond_to, &shutting_down, &broadcast_state]() mutable {
                        if (shutting_down.load()) return;
                        if (compacted) {
                            respond_to(compact_client, compact_reply_id, true,
                                       nlohmann::json{{"compacted", true}}, "");
                        } else {
                            respond_to(compact_client, compact_reply_id, false,
                                       nlohmann::json::object(), err_text);
                        }
                        broadcast_state();
                    });
                });
            continue;
        }
        if (type == "usage.summary") {
            const auto filter = command.value("filter", nlohmann::json::object());
            response(id, true, store.usage_ledger_summary(filter));
            continue;
        }
        if (type == "usage.export") {
            const std::string path = command.value("path", std::string{});
            const std::string format = command.value("format", std::string{"jsonl"});
            const auto filter = command.value("filter", nlohmann::json::object());
            const auto out = store.usage_ledger_export(path, format, filter);
            response(id, out.value("ok", false), out,
                     out.value("ok", false) ? std::string{} : out.value("error", std::string("usage export failed")));
            continue;
        }
        if (type == "storage.reconcile") {
            const std::string bpath = command.value("backup_path", std::string{});
            if (!bpath.empty()) {
                response(id, true, jing::reconcile_state_backup(bpath));
            } else {
                response(id, true, store.reconcile_storage_integrity());
            }
            continue;
        }
        if (type == rpcmsg::kCmdGetState) {
            const std::string q_param = rpcmsg::read_string(command, "session_id");
            const std::string q_sid = q_param.empty() ? view_sid_of(current_client) : q_param;
            const auto active_modals = modal_registry.active_items();
            std::string state_approval_command;
            bool state_approval_pending = false;
            bool state_question_pending = false;
            nlohmann::json pending_modals_json = nlohmann::json::array();
            for (const auto &m : active_modals) {
                if (m.session_id != q_sid && !m.session_id.empty()) continue;
                if (m.kind == "approval" && !state_approval_pending) {
                    state_approval_pending = true;
                    state_approval_command = m.payload.is_string() ? m.payload.get<std::string>() : std::string{};
                }
                if (m.kind == "question") state_question_pending = true;
                pending_modals_json.push_back({
                    {"request_id", m.request_id}, {"kind", m.kind}, {"session_id", m.session_id},
                    {"command", m.kind == "approval" && m.payload.is_string() ? m.payload.get<std::string>() : std::string{}},
                    {"payload", m.payload}, {"owner_client_id", m.owner_client_id}});
            }
            auto rt = rt_manager->find_slot(q_sid);
            const bool is_busy = rt && rt->is_running();
            std::string q_title = store.current_title();
            std::string q_model = settings.model;
            std::string q_effort = settings.reasoning_effort;
            std::string q_perm = std::string(jing::permission_mode_key(settings.permission_mode));
            if (q_sid != store.current_id()) {
                for (const auto &s : store.sessions()) {
                    if (s.id == q_sid) { q_title = s.title; break; }
                }
                std::string m0, e0, p0;
                if (store.read_session_settings_for(q_sid, m0, e0, p0)) {
                    if (!m0.empty()) q_model = m0;
                    if (!e0.empty()) q_effort = e0;
                    if (!p0.empty()) q_perm = p0;
                }
            }
            response(id, true,
                     {{"session_id", q_sid},
                      {"title", q_title},
                      {"busy", is_busy},
                      {"client", requester_label},
                      {"lock_owner", is_busy ? owner_snapshot() : std::string()},
                      {"mine", is_busy && owner_generation_now != 0 && requester_generation == owner_generation_now},
                      {"queued", rt ? rt->queued_count() : 0},
                      {"model", q_model},
                      {"reasoning_effort", q_effort},
                      {"permission_mode", q_perm},
                      {"approval_pending", state_approval_pending},
                      {"approval_command", state_approval_command},
                      {"question_pending", state_question_pending},
                      {"pending_modals", pending_modals_json},
                      {"host", active_host},
                      {"exec_host_kind", settings.exec_host.kind}});
            continue;
        }
        if (type == rpcmsg::kCmdSettingsSet) {
            const std::string set_param = rpcmsg::read_string(command, "session_id");
            const std::string set_sid = set_param.empty() ? view_sid_of(current_client) : set_param;
            bool set_sid_exists = false;
            for (const auto &s : store.sessions()) {
                if (s.id == set_sid) { set_sid_exists = true; break; }
            }
            if (!set_sid_exists) {
                response(id, false, nlohmann::json{{"session_id", set_sid}}, "目标会话不存在: " + set_sid);
                continue;
            }
            if (rt_manager->is_running(set_sid)) {
                response(id, false, nlohmann::json::object(),
                         "当前任务运行中，完成后再修改设置");
                continue;
            }
            std::string cur_model, cur_effort, cur_perm_key;
            (void)store.read_session_settings_for(set_sid, cur_model, cur_effort, cur_perm_key);
            if (cur_model.empty()) cur_model = settings.model;
            if (cur_effort.empty()) cur_effort = settings.reasoning_effort;
            if (cur_perm_key.empty()) cur_perm_key = std::string(jing::permission_mode_key(settings.permission_mode));
            const std::string before_perm_key_ss = cur_perm_key;
            const std::string before_model_ss = cur_model;
            const std::string before_effort_ss = cur_effort;
            const std::string before_ws_root = store.app_setting("workspace_root:" + set_sid).value_or("");
            std::string next_model = cur_model;
            std::string next_effort = cur_effort;
            std::string next_perm_key = cur_perm_key;
            bool changed = false;
            if (command.contains("model")) {
                if (!command["model"].is_string() ||
                    !jing::is_valid_model_id(command["model"].get<std::string>())) {
                    response(id, false, nlohmann::json::object(),
                             "model 必须是合法模型 id（非空、最多 128 字节，仅含字母数字及 _ - . / :）");
                    continue;
                }
                next_model = command["model"].get<std::string>();
                changed = true;
            }
            if (command.contains("reasoning_effort")) {
                if (!command["reasoning_effort"].is_string() ||
                    command["reasoning_effort"].get<std::string>().empty() ||
                    command["reasoning_effort"].get<std::string>().size() > 64) {
                    response(id, false, nlohmann::json::object(),
                             "reasoning_effort 必须是非空字符串（最多 64 字节）");
                    continue;
                }
                next_effort = command["reasoning_effort"].get<std::string>();
                changed = true;
            }
            bool next_web_chat = settings.web_chat_mode;
            bool web_chat_changed = false;
            if (command.contains("web_chat_mode")) {
                if (command["web_chat_mode"].is_boolean()) {
                    next_web_chat = command["web_chat_mode"].get<bool>();
                } else if (command["web_chat_mode"].is_string()) {
                    const std::string s = command["web_chat_mode"].get<std::string>();
                    next_web_chat = (s == "on" || s == "true" || s == "1");
                } else {
                    response(id, false, nlohmann::json::object(), "web_chat_mode 必须是布尔值或 on/off");
                    continue;
                }
                web_chat_changed = true;
                changed = true;
            }
            if (command.contains("permission_mode")) {
                if (!command["permission_mode"].is_string()) {
                    response(id, false, nlohmann::json::object(), "permission_mode 必须是字符串");
                    continue;
                }
                const auto parsed = jing::parse_permission_mode(command["permission_mode"].get<std::string>());
                if (!parsed) {
                    response(id, false, nlohmann::json::object(),
                             "未知权限模式（read_only/workspace_write/full_access）");
                    continue;
                }
                next_perm_key = std::string(jing::permission_mode_key(*parsed));
                changed = true;
            }
            std::string next_ws_root = before_ws_root;
            bool ws_root_changed = false;
            if (command.contains("workspace_root")) {
                if (!command["workspace_root"].is_string() ||
                    command["workspace_root"].get<std::string>().empty() ||
                    command["workspace_root"].get<std::string>().size() > 4096) {
                    response(id, false, nlohmann::json::object(),
                             "workspace_root 必须是非空路径字符串（最多 4096 字节）");
                    continue;
                }
                std::error_code ws_ec;
                auto ws_path = std::filesystem::absolute(
                    std::filesystem::path(command["workspace_root"].get<std::string>())).lexically_normal();
                next_ws_root = ws_path.string();
                ws_root_changed = (next_ws_root != before_ws_root);
                changed = true;
            }
            std::vector<std::pair<std::string, std::uint32_t>> timeout_kv_updates;
            bool bad_timeout_arg = false;
            for (const char *tkey_c : jing::app::kSessionTimeoutSettingKeys) {
                const std::string tkey(tkey_c);
                if (!command.contains(tkey)) continue;
                const auto &jv = command[tkey];
                if (!jv.is_number_integer()) { bad_timeout_arg = true; break; }
                const long long v = jv.get<long long>();
                const bool ok_range =
                    (tkey == "model_retry_backoff_ms" && v >= 0 && v <= 600000) ||
                    (tkey == "model_retry_max_backoff_ms" && v >= 1 && v <= 600000) ||
                    ((tkey == "model_first_byte_timeout_ms" || tkey == "model_stream_idle_timeout_ms") && v >= 1 && v <= 3600000);
                if (!ok_range) { bad_timeout_arg = true; break; }
                timeout_kv_updates.emplace_back(tkey, static_cast<std::uint32_t>(v));
            }
            if (bad_timeout_arg) {
                response(id, false, nlohmann::json::object(),
                         "超时参数必须是整数毫秒且在合法范围内（首字节/流空闲 1..3600000，重试退避 0..600000）");
                continue;
            }
            if (!timeout_kv_updates.empty()) changed = true;
            if (!changed) {
                response(id, false, nlohmann::json::object(),
                         "settings.set 需要 permission_mode、model、reasoning_effort、web_chat_mode、workspace_root 或超时毫秒参数");
                continue;
            }
            const bool is_host_view = (set_sid == store.current_id());
            if (!store.set_session_settings_for(set_sid, next_model, next_effort, next_perm_key)) {
                response(id, false, nlohmann::json::object(), "无法保存设置");
                continue;
            }
            if (web_chat_changed) {
                (void)store.set_app_setting("web_chat_mode", next_web_chat ? "on" : "off");
            }
            if (ws_root_changed) {
                if (!store.set_app_setting("workspace_root:" + set_sid, next_ws_root)) {
                    response(id, false, nlohmann::json::object(), "无法保存会话 workspace_root");
                    continue;
                }
            }
            std::string timeout_audit;
            bool timeout_save_failed = false;
            for (const auto &[tk, tv] : timeout_kv_updates) {
                if (!store.set_app_setting(tk + ":" + set_sid, std::to_string(tv))) {
                    response(id, false, nlohmann::json::object(), "无法保存会话超时设置: " + tk);
                    timeout_save_failed = true;
                    break;
                }
                timeout_audit += " " + tk + "=" + std::to_string(tv);
            }
            if (timeout_save_failed) continue;
            if (is_host_view) {
                apply_session_settings();
                settings.web_chat_mode = next_web_chat;
            }
            if (auto rt = rt_manager->find_slot(set_sid)) {
                (void)rt->update_model_settings(next_model, next_effort,
                    is_kimi_model(next_model) ? "kimi" : "deepseek");
                (void)rt->update_permission_mode(next_perm_key);
                if (!next_ws_root.empty()) {
                    (void)rt->update_workspace_root(next_ws_root);
                }
                if (!timeout_kv_updates.empty()) {
                    (void)rt->refresh_timeout_overrides_now();
                }
            }
            const std::string rpc_actor = "rpc_client:" + client_key_of(current_client);
            std::string audit_text =
                "session_id=" + set_sid + " permission_mode: " + before_perm_key_ss + " -> " + next_perm_key +
                ", model: " + before_model_ss + " -> " + next_model +
                ", reasoning_effort: " + before_effort_ss + " -> " + next_effort;
            if (ws_root_changed) {
                audit_text += ", workspace_root: " + (before_ws_root.empty() ? std::string("(default)") : before_ws_root) + " -> " + next_ws_root;
            }
            (void)exec_store.append_to(
                set_sid, jing::Entry::Channel::system, jing::Entry::Kind::process,
                "设置 · 变更留痕", audit_text + " | actor=" + rpc_actor);
            if (is_host_view) {
                broadcast_state();
            }
            jing::AgentSettings eff_timeout_s = settings;
            jing::app::apply_timeout_overrides_for_sid(
                eff_timeout_s, set_sid, [&store](const std::string &key) -> std::optional<std::string> {
                    return store.app_setting(key);
                });
            response(id, true,
                     {{"session_id", set_sid},
                      {"model", next_model},
                      {"reasoning_effort", next_effort},
                      {"web_chat_mode", web_chat_changed ? next_web_chat : settings.web_chat_mode},
                      {"permission_mode", next_perm_key},
                      {"workspace_root", next_ws_root},
                      {"model_first_byte_timeout_ms", eff_timeout_s.model_first_byte_timeout_ms},
                      {"model_stream_idle_timeout_ms", eff_timeout_s.model_stream_idle_timeout_ms},
                      {"model_retry_backoff_ms", eff_timeout_s.model_retry_backoff_ms},
                      {"model_retry_max_backoff_ms", eff_timeout_s.model_retry_max_backoff_ms},
                      {"actor", rpc_actor}});
            continue;
        }
        if (type == rpcmsg::kCmdSessionList) {
            response(id, true, session_snapshot_json());
            continue;
        }
        if (type == rpcmsg::kCmdSessionEntries) {
            // 读会话条目 + 解析 JSON 可能很大（最多 10000 条）：放后台
            // 线程，主循环继续服务其它客户端；完成后 post 回主循环回复。
            const auto entries_query =
                rpcmsg::decode_session_entries(command);
            const std::string wanted = entries_query.session_id;
            const std::uint64_t after_seq = entries_query.after_seq;
            const std::size_t limit = entries_query.limit;
            const std::string target_sid =
                wanted.empty() ? view_sid_of(current_client) : wanted;
            const auto entries_client = current_client;
            const nlohmann::json entries_reply_id = id;
            if (!spawn_background([&, target_sid, entries_client, entries_reply_id,
                              after_seq, limit]() {
                std::string error;
                nlohmann::json data;
                {
                    try {
                        data = nlohmann::json::parse(
                            jing::session_read_json(
                                store, target_sid, after_seq, limit));
                    } catch (...) {
                        error = "读取会话条目失败";
                    }
                    if (error.empty() && data.is_object() &&
                        data.contains("error")) {
                        error = data.value("error",
                                           std::string("读取失败"));
                    }
                }
                post_to_main_loop(
                    [&, entries_client, entries_reply_id,
                     error = std::move(error),
                     data = std::move(data)]() {
                        if (!error.empty()) {
                            respond_to(entries_client, entries_reply_id,
                                       false,
                                       nlohmann::json::object(), error);
                        } else {
                            respond_to(entries_client, entries_reply_id,
                                       true, std::move(data));
                        }
                    });
            })) {
                response(id, false, nlohmann::json::object(),
                         "后台读取任务繁忙，请稍后重试");
            }
            continue;
        }
        if (type == rpcmsg::kCmdArtifactRead) {
            const auto artifact_query =
                rpcmsg::decode_artifact_read(command);
            const std::string artifact_id = artifact_query.artifact_id;
            const std::uint64_t offset = artifact_query.offset;
            const std::uint64_t max_bytes = artifact_query.max_bytes;
            if (artifact_id.empty()) {
                response(id, false, nlohmann::json::object(),
                         "artifact.read 需要 artifact_id");
                continue;
            }
            const auto art_client = current_client;
            const nlohmann::json art_reply_id = id;
            if (!spawn_background([&, art_client, art_reply_id, artifact_id, offset, max_bytes]() {
                const auto info = store.artifact_info(artifact_id);
                const auto bytes = store.read_artifact(artifact_id, offset, max_bytes);
                if (!bytes) {
                    const std::string err = bytes.error();
                    post_to_main_loop([&, art_client, art_reply_id, err]() {
                        respond_to(art_client, art_reply_id, false,
                                   nlohmann::json::object(), err);
                    });
                    return;
                }
                nlohmann::json data = {
                    {"artifact_id", artifact_id},
                    {"offset", offset},
                    {"bytes", bytes->size()},
                    {"total_bytes", info ? info->size : bytes->size()},
                    {"media_type", info ? info->media_type
                                          : std::string("application/octet-stream")},
                    {"encoding", "base64"},
                    {"data_base64", base64_encode_main(*bytes)}};
                post_to_main_loop([&, art_client, art_reply_id, data = std::move(data)]() mutable {
                    respond_to(art_client, art_reply_id, true, std::move(data));
                });
            })) {
                response(id, false, nlohmann::json::object(),
                         "后台读取队列繁忙，请稍后重试");
            }
            continue;
        }
        if (type == rpcmsg::kCmdHostList) {
            const auto hosts = parse_remote_hosts(
                store.app_setting("remote_hosts").value_or(""));
            nlohmann::json items = nlohmann::json::array();
            for (const RemoteHostConfig &host : hosts) {
                items.push_back({{"name", host.name},
                                 {"socket", host.socket},
                                 {"ssh", host.ssh},
                                 {"remote_socket", host.remote_socket}});
            }
            response(id, true,
                     {{"hosts", items},
                      {"current", active_host},
                      {"default", store.app_setting("remote_host_default")
                                      .value_or("")},
                      {"remote_connections_enabled",
                       store.app_setting("remote_connections_enabled")
                               .value_or("") == "1"},
                      {"exec_host_kind", settings.exec_host.kind},
                      {"exec_hostname", settings.exec_host.hostname}});
            continue;
        }
        if (type == rpcmsg::kCmdHostAdd) {
            const std::string name =
                command.value("name", std::string());
            const std::string socket =
                command.value("socket", std::string());
            const std::string ssh =
                command.value("ssh", std::string());
            const std::string remote_socket =
                command.value("remote_socket", std::string());
            if (name.empty() || socket.empty() ||
                name == "local" || name == "ad-hoc") {
                response(id, false, nlohmann::json::object(),
                         "host.add 需要非空 name（不能是 local/ad-hoc）与 socket");
                continue;
            }
            auto hosts = parse_remote_hosts(
                store.app_setting("remote_hosts").value_or(""));
            bool replaced = false;
            for (RemoteHostConfig &host : hosts) {
                if (host.name == name) {
                    host.socket = socket;
                    host.ssh = ssh;
                    host.remote_socket = remote_socket;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                hosts.push_back(RemoteHostConfig{name, socket, ssh,
                                                 remote_socket});
            }
            (void)store.set_app_setting("remote_hosts",
                                        remote_hosts_to_json(hosts));
            response(id, true, {{"name", name}, {"replaced", replaced}});
            continue;
        }
        if (type == rpcmsg::kCmdHostRemove) {
            const std::string name =
                command.value("name", std::string());
            auto hosts = parse_remote_hosts(
                store.app_setting("remote_hosts").value_or(""));
            const std::size_t before = hosts.size();
            hosts.erase(
                std::remove_if(hosts.begin(), hosts.end(),
                               [&](const RemoteHostConfig &host) {
                                   return host.name == name;
                               }),
                hosts.end());
            if (hosts.size() == before) {
                response(id, false, nlohmann::json::object(),
                         "未知 host: " + name);
                continue;
            }
            (void)store.set_app_setting("remote_hosts",
                                        remote_hosts_to_json(hosts));
            if (store.app_setting("remote_host_default").value_or("") ==
                name) {
                (void)store.set_app_setting("remote_host_default", "");
            }
            response(id, true, {{"removed", name}});
            continue;
        }
        if (type == rpcmsg::kCmdHostDefault) {
            std::string name = command.value("name", std::string());
            if (name == "local") {
                name.clear();
            }
            if (!name.empty()) {
                const auto hosts = parse_remote_hosts(
                    store.app_setting("remote_hosts").value_or(""));
                if (std::none_of(hosts.begin(), hosts.end(),
                                 [&](const RemoteHostConfig &host) {
                                     return host.name == name;
                                 })) {
                    response(id, false, nlohmann::json::object(),
                             "未知 host: " + name);
                    continue;
                }
            }
            (void)store.set_app_setting("remote_host_default", name);
            response(id, true, {{"default", name}});
            continue;
        }
        if (type == rpcmsg::kCmdHostSelect) {
            if (rt_manager->running_session_count() > 0) {
                response(id, false, nlohmann::json::object(),
                         "当前回合仍在运行，不能切换主机");
                continue;
            }
            if (host_select_in_progress) {
                response(id, false, nlohmann::json::object(),
                         "主机切换正在进行中");
                continue;
            }
            std::string wanted = command.value("name", std::string());
            if (wanted == "local") {
                wanted.clear();
            }
            // ssh 隧道 + environment/hello 探测可能耗时数秒：放到后台线程，
            // 主循环在此期间照常处理其它客户端的命令；完成后 post 回来
            // 重建 Agent 并回复。
            host_select_in_progress = true;
            const auto host_client = current_client;
            const nlohmann::json host_reply_id = id;
            if (!spawn_background([&, host_client, host_reply_id, wanted]() {
                auto fail_reply = [&](std::string message) {
                    post_to_main_loop([&, host_client, host_reply_id,
                                       message = std::move(message)]() {
                        host_select_in_progress = false;
                        respond_to(host_client, host_reply_id, false,
                                   nlohmann::json::object(), message);
                    });
                };
                RemoteHostConfig target;
                if (!wanted.empty()) {
                    bool remote_enabled = false;
                    std::vector<RemoteHostConfig> hosts;
                    {
                        remote_enabled =
                            store.app_setting("remote_connections_enabled")
                                .value_or("") == "1";
                        hosts = parse_remote_hosts(
                            store.app_setting("remote_hosts")
                                .value_or(""));
                    }
                    if (!remote_enabled) {
                        fail_reply(
                            "允许远程连接已关闭（设置 → 主机 → 允许远程连接）");
                        return;
                    }
                    const auto found = std::find_if(
                        hosts.begin(), hosts.end(),
                        [&](const RemoteHostConfig &host) {
                            return host.name == wanted;
                        });
                    if (found == hosts.end()) {
                        fail_reply("未知 host: " + wanted);
                        return;
                    }
                    target = *found;
                    const std::string tunnel_error =
                        host_tunnel.ensure(target);
                    if (!tunnel_error.empty()) {
                        fail_reply(tunnel_error);
                        return;
                    }
                }
                jing::ExecHostInfo host_info;
                std::string host_environment;
                if (!wanted.empty()) {
                    auto connected =
                        libliui::native::ServiceClient::connect(
                            target.socket);
                    if (!connected) {
                        fail_reply(
                            "连接 " + target.name + " 失败：" +
                            std::string(connected.error().message));
                        return;
                    }
                    (void)connected->set_timeout_ms(15000);
                    auto remote_environment = connected->environment();
                    if (!remote_environment) {
                        fail_reply(
                            "host environment 失败：" +
                            std::string(remote_environment.error()
                                            .message));
                        return;
                    }
                    host_environment = std::move(*remote_environment);
                    nlohmann::json hello{{"op", "host.info"}};
                    auto hello_reply =
                        connected->request_json(hello.dump());
                    host_info.kind = "remote";
                    if (hello_reply) {
                        try {
                            const nlohmann::json parsed =
                                nlohmann::json::parse(*hello_reply);
                            host_info.id =
                                parsed.value("host_id", std::string());
                            host_info.hostname =
                                parsed.value("hostname", std::string());
                            host_info.boot_id =
                                parsed.value("boot_id", std::string());
                        } catch (...) {
                        }
                    }
                } else {
                    host_environment = environment_text();
                    host_info.kind = "local";
                    host_info.id = jing::local_machine_id();
                    host_info.hostname = jing::local_hostname();
                    host_info.boot_id = jing::local_boot_id();
                }
                post_to_main_loop([&, host_client, host_reply_id, wanted,
                                   target, host_info,
                                   host_environment = std::move(
                                       host_environment)]() {
                    host_select_in_progress = false;
                    settings.exec_host = host_info;
                    settings.system_prompt =
                        build_system_prompt(host_environment);
                    if (!wanted.empty()) {
                        settings.file_workspace_root =
                            std::filesystem::path(
                                environment_cwd(host_environment));
                        settings.file_provider =
                            std::make_shared<jing::RemoteFileProvider>(
                                target.socket);
                        current_shell =
                            make_remote_shell_runner(target.socket);
                    } else {
                        settings.file_workspace_root.reset();
                        settings.file_provider = nullptr;
                        current_shell = jing::ShellRunner{};
                    }
                    append_workspace_guidance(settings, store);
                    // Rebuild the Agent so the new provider/runner/prompt
                    // apply; the conversation history and model settings
                    // carry over.
                    // M4：不重建/改绑共享 Agent；新配置对后续新建槽位生效。

                    active_host = wanted;
                    respond_to(host_client, host_reply_id, true,
                               {{"current", active_host},
                                {"exec_host_kind", host_info.kind},
                                {"exec_hostname", host_info.hostname}});
                    broadcast_state();
                });
            })) {
                host_select_in_progress = false;
                response(id, false, nlohmann::json::object(),
                         "后台主机探测队列繁忙，请稍后重试");
            }
            continue;
        }
        if (type == rpcmsg::kCmdSessionNew || type == rpcmsg::kCmdSessionOpen ||
            type == rpcmsg::kCmdSessionFork ||
            type == rpcmsg::kCmdSessionForkFrom) {
            std::string target_mode = rpcmsg::read_string(command, "target", "self");
            if (target_mode.empty()) target_mode = "self";
            if (target_mode != "self" && target_mode != "host_ui") {
                response(id, false, nlohmann::json::object(),
                         "target 必须是 self（仅本客户端视图，默认）或 host_ui（宿主 GUI 共享视图）");
                continue;
            }
            if (type == rpcmsg::kCmdSessionOpen) {
                std::string open_session = rpcmsg::read_string(command, "session_id");
                if (open_session.empty()) open_session = rpcmsg::read_string(command, "id");
                if (open_session.empty()) {
                    response(id, false, nlohmann::json::object(), "session.open 需要字符串 session_id");
                    continue;
                }
                std::string open_title;
                bool exists = false;
                for (const auto &s : store.sessions()) {
                    if (s.id == open_session) { exists = true; open_title = s.title; break; }
                }
                if (!exists) {
                    response(id, false, nlohmann::json::object(), "目标会话不存在: " + open_session);
                    continue;
                }
                if (target_mode == "host_ui") {
                    if (!store.switch_to(open_session)) {
                        response(id, false, nlohmann::json::object(), "会话打开失败");
                        continue;
                    }
                    apply_session_settings();
                    (void)store.set_app_setting("last_active_session", open_session);
                }
                current_client->viewing_sid = open_session;
                (void)rt_manager->ensure_slot(open_session);
                nlohmann::json data = {{"id", open_session}, {"title", open_title},
                                       {"session_id", open_session},
                                       {"viewing_sid", view_sid_of(current_client)},
                                       {"target", target_mode}};
                response(id, true, std::move(data));
                if (target_mode == "host_ui") {
                    broadcast_sessions();
                    broadcast_state();
                }
                continue;
            }
            if (type == rpcmsg::kCmdSessionNew) {
                std::string new_sid;
                if (target_mode == "host_ui") {
                    if (!store.create_new()) {
                        response(id, false, nlohmann::json::object(), "会话创建失败");
                        continue;
                    }
                    new_sid = store.current_id();
                    apply_session_settings();
                } else {
                    if (!store.create_new_for(new_sid)) {
                        response(id, false, nlohmann::json::object(), "会话创建失败");
                        continue;
                    }
                }
                current_client->viewing_sid = new_sid;
                (void)rt_manager->ensure_slot(new_sid);
                nlohmann::json data = {{"id", new_sid}, {"title", std::string("新对话")},
                                       {"session_id", new_sid},
                                       {"viewing_sid", view_sid_of(current_client)},
                                       {"target", target_mode}};
                const std::string new_mode_req = rpcmsg::read_string(command, "workspace_mode");
                if (!new_mode_req.empty() && new_mode_req != "shared") {
                    if (new_mode_req != "worktree") {
                        response(id, false, nlohmann::json{{"id", new_sid}}, "workspace_mode 必须是 shared 或 worktree");
                        continue;
                    }
                    std::vector<std::string> env_links;
                    if (command.contains("env_links") && command["env_links"].is_array()) {
                        for (const auto &el : command["env_links"]) {
                            if (el.is_string()) env_links.push_back(el.get<std::string>());
                        }
                    }
                    auto ws_op = jing::app::session_workspace_enable_worktree(
                        store, new_sid,
                        command.contains("source_repo") && command["source_repo"].is_string()
                            ? std::optional<std::string>(command["source_repo"].get<std::string>()) : std::nullopt,
                        command.contains("base_ref") && command["base_ref"].is_string()
                            ? std::optional<std::string>(command["base_ref"].get<std::string>()) : std::nullopt,
                        rpcmsg::read_bool(command, "include_uncommitted", false), env_links);
                    if (!ws_op.ok) {
                        data["workspace_error"] = ws_op.error;
                        response(id, false, std::move(data), "会话已创建但 worktree 开启失败: " + ws_op.error);
                        continue;
                    }
                    const std::string new_ws_root = ws_op.data.value("workspace_root", std::string{});
                    if (!new_ws_root.empty()) {
                        if (auto rt = rt_manager->find_slot(new_sid)) {
                            (void)rt->update_workspace_root(new_ws_root);
                        }
                    }
                    data["workspace"] = ws_op.data;
                    data["workspace_mode"] = "worktree";
                } else {
                    data["workspace_mode"] = "shared";
                }
                response(id, true, std::move(data));
                if (target_mode == "host_ui") {
                    broadcast_sessions();
                    broadcast_state();
                }
                continue;
            }
            // session.fork / session.fork_from：源会话显式指定（source_session_id 或 session_id），
            // 缺省取本连接 viewing_sid；默认 open=false 只返回新会话 id，绝不劫持宿主或其它客户端视图。
            std::string source_sid = rpcmsg::read_string(command, "source_session_id");
            if (source_sid.empty()) source_sid = rpcmsg::read_string(command, "session_id");
            if (source_sid.empty()) source_sid = view_sid_of(current_client);
            bool source_exists = false;
            for (const auto &s : store.sessions()) {
                if (s.id == source_sid) { source_exists = true; break; }
            }
            if (!source_exists) {
                response(id, false, nlohmann::json{{"source_session_id", source_sid}},
                         "源会话不存在: " + source_sid);
                continue;
            }
            const bool open_new = rpcmsg::read_bool(command, "open", false);
            std::optional<std::uint64_t> entry_seq_opt;
            if (type == rpcmsg::kCmdSessionForkFrom) {
                if (!command.contains("entry_seq") ||
                    !command["entry_seq"].is_number_integer() ||
                    command["entry_seq"].get<std::int64_t>() <= 0) {
                    response(id, false, nlohmann::json::object(),
                             "session.fork_from 需要正整数 entry_seq");
                    continue;
                }
                entry_seq_opt = static_cast<std::uint64_t>(
                    command["entry_seq"].get<std::int64_t>());
            }
            std::string new_id, prefill;
            if (!store.fork_session_at(source_sid, entry_seq_opt, false, new_id, prefill)) {
                response(id, false, nlohmann::json{{"source_session_id", source_sid}},
                         type == rpcmsg::kCmdSessionForkFrom
                             ? "这条消息没有可用的分支快照或创建分支失败"
                             : "会话分叉失败");
                continue;
            }
            std::string new_title = "分支";
            for (const auto &s : store.sessions()) {
                if (s.id == new_id) { new_title = s.title; break; }
            }
            if (open_new) {
                current_client->viewing_sid = new_id;
                if (target_mode == "host_ui") {
                    if (store.switch_to(new_id)) {
                        apply_session_settings();
                    }
                }
                (void)rt_manager->ensure_slot(new_id);
            }
            nlohmann::json data = {{"id", new_id}, {"title", new_title},
                                   {"source_session_id", source_sid},
                                   {"parent_id", source_sid},
                                   {"session_id", view_sid_of(current_client)},
                                   {"viewing_sid", view_sid_of(current_client)},
                                   {"opened", open_new}};
            if (type == rpcmsg::kCmdSessionForkFrom) data["prefill"] = prefill;
            response(id, true, std::move(data));
            if (open_new && target_mode == "host_ui") {
                broadcast_sessions();
                broadcast_state();
            }
            continue;
        }
        if (type == rpcmsg::kCmdSessionWorkspace) {
            std::string ws_sid = rpcmsg::read_string(command, "session_id");
            if (ws_sid.empty()) ws_sid = view_sid_of(current_client);
            bool ws_exists = false;
            for (const auto &s : store.sessions()) {
                if (s.id == ws_sid) { ws_exists = true; break; }
            }
            if (!ws_exists) {
                response(id, false, nlohmann::json{{"session_id", ws_sid}}, "目标会话不存在: " + ws_sid);
                continue;
            }
            const bool cleanup_req = rpcmsg::read_bool(command, "cleanup", false);
            const bool force_req = rpcmsg::read_bool(command, "force", false);
            const std::string mode_req = rpcmsg::read_string(command, "workspace_mode");
            const bool is_mutation = cleanup_req || !mode_req.empty();
            if (is_mutation && rt_manager->is_running(ws_sid)) {
                response(id, false, nlohmann::json{{"session_id", ws_sid}},
                         "当前会话任务运行中，完成后再变更工作区模式或清理 worktree");
                continue;
            }
            jing::app::WorkspaceOpResult op;
            if (cleanup_req) {
                op = jing::app::session_workspace_cleanup(store, ws_sid, force_req);
            } else if (!mode_req.empty()) {
                if (mode_req == "worktree") {
                    std::vector<std::string> env_links;
                    if (command.contains("env_links")) {
                        if (!command["env_links"].is_array()) {
                            response(id, false, nlohmann::json::object(), "env_links 必须是字符串数组");
                            continue;
                        }
                        for (const auto &el : command["env_links"]) {
                            if (!el.is_string()) {
                                response(id, false, nlohmann::json::object(), "env_links 必须是字符串数组");
                                continue;
                            }
                            env_links.push_back(el.get<std::string>());
                        }
                    }
                    op = jing::app::session_workspace_enable_worktree(
                        store, ws_sid,
                        command.contains("source_repo") && command["source_repo"].is_string()
                            ? std::optional<std::string>(command["source_repo"].get<std::string>()) : std::nullopt,
                        command.contains("base_ref") && command["base_ref"].is_string()
                            ? std::optional<std::string>(command["base_ref"].get<std::string>()) : std::nullopt,
                        rpcmsg::read_bool(command, "include_uncommitted", false), env_links);
                } else if (mode_req == "shared") {
                    op = jing::app::session_workspace_set_shared(
                        store, ws_sid,
                        command.contains("workspace_root") && command["workspace_root"].is_string()
                            ? std::optional<std::string>(command["workspace_root"].get<std::string>()) : std::nullopt);
                } else {
                    response(id, false, nlohmann::json::object(),
                             "workspace_mode 必须是 shared 或 worktree");
                    continue;
                }
            } else {
                op = jing::app::session_workspace_info(store, ws_sid,
                                                       rpcmsg::read_bool(command, "export_patch", false));
            }
            const std::string rpc_actor = "rpc_client:" + client_key_of(current_client);
            op.data["actor"] = rpc_actor;
            if (cleanup_req && op.data.value("refused", false)) {
                op.data["message"] = op.data.value("message", std::string{});
            }
            if (is_mutation) {
                const std::string latest_ws_root = store.app_setting("workspace_root:" + ws_sid).value_or("");
                if (!latest_ws_root.empty()) {
                    if (auto rt = rt_manager->find_slot(ws_sid)) {
                        (void)rt->update_workspace_root(latest_ws_root);
                    } else if (op.ok) {
                        (void)rt_manager->ensure_slot(ws_sid);
                    }
                }
                std::string trace_summary;
                if (cleanup_req) {
                    trace_summary = "cleanup force=" + std::string(force_req ? "true" : "false") +
                                    " cleaned=" + (op.data.value("cleaned", false) ? "true" : "false") +
                                    " path=" + op.data.value("worktree_path", std::string{});
                } else {
                    trace_summary = "set workspace_mode=" + mode_req +
                                    " new_root=" + latest_ws_root +
                                    " branch=" + op.data.value("branch", std::string{});
                }
                (void)exec_store.append_to(
                    ws_sid, jing::Entry::Channel::system, jing::Entry::Kind::process,
                    op.ok ? "工作区 · 隔离模式变更" : "工作区 · 隔离模式变更未执行",
                    trace_summary + " | actor=" + rpc_actor);
            }
            response(id, op.ok, op.data, op.error);
            continue;
        }
        if (type == rpcmsg::kCmdSessionExport) {
            // 会话导出 + 写盘放到后台线程：大会话导出时其它客户端
            // 的命令照常响应。
            const std::string export_req_sid = rpcmsg::read_string(command, "session_id");
            const std::string export_target_sid =
                export_req_sid.empty() ? view_sid_of(current_client) : export_req_sid;
            const auto export_client = current_client;
            const nlohmann::json export_reply_id = id;
            if (!spawn_background([&, export_target_sid, export_client, export_reply_id]() {
                auto finish = [&](bool ok, nlohmann::json data,
                                  std::string error) {
                    post_to_main_loop([&, export_client, export_reply_id, ok,
                                       data = std::move(data),
                                       error = std::move(error)]() {
                        respond_to(export_client, export_reply_id, ok,
                                   std::move(data), std::move(error));
                    });
                };
                std::string jsonl_text;
                std::string html_text;
                std::string current;
                {
                    current = export_target_sid;
                    const auto jsonl = store.export_jsonl(current);
                    const auto html = store.export_html(current);
                    if (!jsonl || !html) {
                        finish(false, nlohmann::json::object(),
                               jsonl ? html.error() : jsonl.error());
                        return;
                    }
                    jsonl_text = *jsonl;
                    html_text = *html;
                }
                const std::filesystem::path directory =
                    store.root() / "exports";
                std::error_code error;
                std::filesystem::create_directories(directory, error);
                const std::filesystem::path jsonl_path =
                    directory / (current + ".jsonl");
                const std::filesystem::path html_path =
                    directory / (current + ".html");
                if (error || !write_export(jsonl_text, jsonl_path) ||
                    !write_export(html_text, html_path)) {
                    finish(false, nlohmann::json::object(),
                           "写入导出文件失败");
                    return;
                }
                finish(true, {{"jsonl", jsonl_path.string()},
                              {"html", html_path.string()}},
                       {});
            })) {
                response(id, false, nlohmann::json::object(),
                         "后台导出任务繁忙，请稍后重试");
            }
            continue;
        }
        if (type == rpcmsg::kCmdShutdown) {
            response(id, true, {{"shutting_down", true}});
            // 一个客户端说再见：让它自己的响应写完后只断开它自己；
            // 其他客户端都走了才停 server。
            const std::shared_ptr<RpcClientConn> leaving = current_client;
            const std::string left_label =
                leaving ? leaving->label : std::string();
            const bool was_owner =
                leaving && leaving->generation == owner_generation_snapshot();
            current_client = primary_client;
            retire_client(leaving, /*drain_writes=*/true);
            drop_queue_for_dead_clients();
            if (any_client_left()) {
                if (was_owner && rt_manager->is_running(store.current_id())) {
                    hand_off_lock(left_label);
                }
                broadcast_state();
                continue;
            }
            if (headless) {
                // 守护进程不因为最后一个客户端说再见而退出。
                // M4：守护进程保持后台会话回合继续运行。
                set_owner(0, std::string());
                broadcast_state();
                continue;
            }
            shutting_down.store(true);
            (void)modal_registry.cancel_all("system:shutdown");
            stop_worker();
            break;
        }
        response(id, false, nlohmann::json::object(),
                 "未知 RPC 命令: " + type);
    }
    shutting_down.store(true);
    {
        {
            std::lock_guard<std::mutex> lock(bg_pool->mutex);
            bg_pool->stopping = true;
            bg_pool->tasks.clear();
        }
        bg_pool->cv.notify_all();
        for (auto &thread : bg_pool_threads) {
            if (thread.joinable()) {
                thread.join();
            }
        }
    }
    {
        std::vector<std::shared_ptr<RpcClientConn>> leftovers;
        {
            std::lock_guard lock(hub->mutex);
            leftovers = hub->clients;
        }
        for (const auto &client : leftovers) {
            retire_client(client, /*drain_writes=*/false);
        }
    }
    if (listen_fd >= 0) {
        (void)::shutdown(listen_fd, SHUT_RDWR);
        jrpc_hub->join_accept();
        (void)::close(listen_fd);
        listen_fd = -1;
    }
    if (!listen_path.empty()) {
        (void)::unlink(listen_path.c_str());
    }
    if (signal_thread.joinable()) {
        // sigwait 线程在等信号：给它发一个 SIGTERM（已屏蔽，由 sigwait
        // 接收）让它返回并退出。
        (void)::pthread_kill(signal_thread.native_handle(), SIGTERM);
        signal_thread.join();
    }
    (void)modal_registry.cancel_all("system:shutdown");
    if (rt_manager) {
        rt_manager.reset(); // joins all SessionRuntime loop threads safely
        rt_mgr_ptr = nullptr;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    std::signal(SIGPIPE, SIG_IGN);
    unsigned quit_after_ms = 0;
    std::optional<std::string> initial_wish;
    std::string model;
    std::string endpoint;
    std::string search_endpoint;
    std::string mode;
    std::string export_open_pack_dir;
    std::string export_session_filter;
    std::string agency_socket;
    bool agency_ask = false;
    std::string unix_socket;
    std::string unix_host;
    std::string remote_session_host;
    bool serve_requested = false;
    bool headless_requested = false;
    std::string screenshot_path;
    std::optional<std::size_t> max_steps_override;
    bool atspi_requested = false;
    bool fullscreen_requested = false;
    bool autostart_requested = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value =
                std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
            continue;
        }
        if (argument == "--wish" && i + 1 < argc) {
            initial_wish = std::string(argv[++i]);
            continue;
        }
        if (argument == "--model" && i + 1 < argc) {
            model = std::string(argv[++i]);
            continue;
        }
        if (argument == "--endpoint" && i + 1 < argc) {
            endpoint = std::string(argv[++i]);
            continue;
        }
        if (argument == "--search-endpoint" && i + 1 < argc) {
            search_endpoint = std::string(argv[++i]);
            continue;
        }
        if (argument == "--export-open-pack" && i + 1 < argc) {
            export_open_pack_dir = std::string(argv[++i]);
            continue;
        }
        if (argument == "--export-session-id" && i + 1 < argc) {
            export_session_filter = std::string(argv[++i]);
            continue;
        }
        if (argument == "--mode" && i + 1 < argc) {
            mode = std::string(argv[++i]);
            continue;
        }
        if (argument == "--rpc") {
            mode = "rpc";
            continue;
        }
        if (argument == "--agency-ask") {
            agency_ask = true;
            continue;
        }
        if (argument == "--agency" && i + 1 < argc) {
            agency_socket = std::string(argv[++i]);
            continue;
        }
        if (argument == "--atspi") {
            atspi_requested = true;
            continue;
        }
        if (argument == "--fullscreen") {
            fullscreen_requested = true;
            continue;
        }
        if (argument == "--autostart" || argument == "--hidden") {
            autostart_requested = true;
            continue;
        }
        if (argument == "--unix-socket" && i + 1 < argc) {
            unix_socket = std::string(argv[++i]);
            continue;
        }
        if (argument == "--unix-host" && i + 1 < argc) {
            unix_host = std::string(argv[++i]);
            continue;
        }
        if (argument == "--remote-session" && i + 1 < argc) {
            remote_session_host = std::string(argv[++i]);
            continue;
        }
        if (argument == "--serve") {
            serve_requested = true;
            continue;
        }
        if (argument == "--headless") {
            headless_requested = true;
            continue;
        }
        if (argument == "--screenshot" && i + 1 < argc) {
            screenshot_path = std::string(argv[++i]);
            continue;
        }
        if (argument == "--max-steps" && i + 1 < argc) {
            char *end = nullptr;
            const std::string value(argv[++i]);
            const unsigned long long parsed =
                std::strtoull(value.c_str(), &end, 10);
            if (value.empty() || value.front() == '-' ||
                end == value.c_str() || *end != '\0') {
                std::fprintf(stderr, "invalid --max-steps value\n");
                return 2;
            }
            max_steps_override = static_cast<std::size_t>(parsed);
            continue;
        }
        if (argument == "--help") {
            std::fprintf(stderr,
                         "usage: %s [--quit-after-ms N] [--wish TEXT] "
                         "[--model NAME] [--endpoint URL] "
                         "[--search-endpoint URL] "
                         "[--mode rpc] "
                         "[--agency SOCKET] [--atspi] "
                         "[--fullscreen] [--autostart] "
                         "[--unix-socket PATH] [--unix-host NAME] "
                         "[--remote-session HOST] [--serve] [--headless] "
                         "[--screenshot PATH] [--max-steps N] "
                         "[--export-open-pack DIR] [--export-session-id ID]\n",
                         argv[0]);
            return 0;
        }
        std::fprintf(stderr, "unknown argument: %.*s\n",
                     static_cast<int>(argument.size()), argument.data());
        return 2;
    }

    if (!mode.empty() && mode != "rpc") {
        std::fprintf(stderr, "unsupported mode: %s\n", mode.c_str());
        return 2;
    }
    if (!export_open_pack_dir.empty()) {
        // ST-01: headless-friendly offline export of self-contained open event-sourcing pack.
        auto opened_pack_store = jing::SessionStore::open(session_root());
        if (!opened_pack_store) {
            std::fprintf(stderr, "导出包打开存储失败: %s\n",
                         opened_pack_store.error().c_str());
            return 1;
        }
        auto pack_res = opened_pack_store->export_open_pack(
            std::filesystem::path(export_open_pack_dir), export_session_filter);
        if (!pack_res) {
            std::fprintf(stderr, "导出开放包失败: %s\n", pack_res.error().c_str());
            return 1;
        }
        std::printf("%s\n", pack_res->c_str());
        std::fflush(stdout);
        return 0;
    }

    if (headless_requested && !(mode == "rpc" && serve_requested)) {
        std::fprintf(stderr,
                     "--headless 只能与 --mode rpc --serve 一起使用\n");
        return 2;
    }

    // Remote host selection: --unix-socket PATH is an ad-hoc host and
    // --unix-host NAME picks a configured host from
    // app_settings.remote_hosts ("local" forces local). The window mode
    // always serves the local machine unless a host is named on the
    // command line: selecting a host in the settings "主机" tab opens a
    // separate Jing window (`--unix-host NAME`) so the local window keeps
    // the local channel. remote_host_default only applies to --mode rpc.
    // A host entry with an ssh target spawns an `ssh -N -L` tunnel when
    // its socket is not up.
    std::vector<RemoteHostConfig> remote_hosts;
    std::string active_host_name;
    std::string remote_ssh_target;
    std::optional<SshTunnel> ssh_tunnel;
    if (!remote_session_host.empty()) {
        // Remote session client: the server on the target host owns the
        // sessions; this window only mirrors/drives them, so no unixd
        // connection or ssh tunnel is needed here. "允许远程连接" gates the
        // whole remote path: with the switch off no ssh is started.
        // R9：抢锁前只读探测配置，绝不打开 SessionStore 直写主库。
        if (read_setting_readonly("remote_connections_enabled").value_or("") != "1") {
            std::fprintf(stderr,
                         "remote connections disabled: 允许远程连接已关闭"
                         "（设置 → 主机）\n");
            return 2;
        }
        remote_ssh_target = resolve_ssh_target(
            read_setting_readonly("remote_hosts").value_or(""),
            remote_session_host);
        active_host_name = remote_session_host;
    } else {
        const bool ad_hoc = !unix_socket.empty();
        if (ad_hoc) {
            active_host_name = "ad-hoc";
        } else {
            // R9：纯只读读取 hosts 配置，不打开 SessionStore。
            remote_hosts = parse_remote_hosts(
                read_setting_readonly("remote_hosts").value_or(""));
            std::string wanted = unix_host;
            if (wanted.empty() && mode == "rpc") {
                wanted = read_setting_readonly("remote_host_default")
                             .value_or("");
            }
            if (!wanted.empty() && wanted != "local") {
                const auto found = std::find_if(
                    remote_hosts.begin(), remote_hosts.end(),
                    [&](const RemoteHostConfig &host) {
                        return host.name == wanted;
                    });
                if (found == remote_hosts.end()) {
                    std::fprintf(stderr, "unknown unix host: %s\n",
                                 wanted.c_str());
                    return 2;
                }
                if (read_setting_readonly("remote_connections_enabled")
                        .value_or("") != "1") {
                    std::fprintf(
                        stderr,
                        "remote connections disabled: 允许远程连接已关闭"
                        "（设置 → 主机）\n");
                    return 2;
                }
                unix_socket = found->socket;
                active_host_name = found->name;
                ssh_tunnel.emplace();
                const std::string tunnel_error =
                    ssh_tunnel->ensure(*found);
                if (!tunnel_error.empty()) {
                    std::fprintf(stderr, "unix host %s: %s\n",
                                 found->name.c_str(),
                                 tunnel_error.c_str());
                    return 1;
                }
            }
        }
    }

    // Local RPC daemon client: when this machine runs the headless RPC
    // server (libliui-jing-rpc.service / `--mode rpc --serve --headless`),
    // a plain local window attaches to it as a client (same path as
    // --remote-session, over the local rpc-server.sock through a relay
    // child). The daemon is then the only writer of the session store, and
    // its session lock / queue / streamed state apply to this window too.
    // Without a running daemon the window keeps writing the store itself.
    bool local_daemon_client = false;
    if (remote_session_host.empty() && unix_socket.empty() &&
        (unix_host.empty() || unix_host == "local") &&
        !serve_requested && mode != "rpc" &&
        host_window_running(session_root(), "rpc-server")) {
        local_daemon_client = true;
        remote_session_host = "本机服务端";
        active_host_name = remote_session_host;
    }

    // One instance lock per execution host: a local window and a note
    // window can run side by side against the same state directory.
    // --serve marks this process as a remote session server: it shares the
    // state dir with a local Jing window (same sessions) and takes its own
    // lock so the window's single-instance lock does not block it.
    const bool serve_server = serve_requested && mode == "rpc";
    InstanceLock instance_lock;
    const std::string_view lock_host =
        serve_requested
            ? std::string_view("rpc-server")
            : (local_daemon_client
                   ? std::string_view()
                   : std::string_view(active_host_name));
    if (!acquire_instance_lock(session_root(), lock_host,
                               instance_lock,
                               serve_server && !headless_requested)) {
        if (serve_server && !headless_requested) {
            // 已有远程会话 server 在运行：把这条 ssh 通道接到它的 Unix
            // socket，作为第二个客户端共享同一个 server。
            return run_rpc_server_relay(session_root() +
                                        "/rpc-server.sock");
        }
        return 3;
    }

    std::optional<libliui::native::ServiceClient> unix_client;
    if (!unix_socket.empty()) {
        auto connected =
            libliui::native::ServiceClient::connect(unix_socket);
        if (!connected) {
            std::fprintf(stderr, "unixd connect %s failed: %.*s\n",
                         unix_socket.c_str(),
                         static_cast<int>(connected.error().message.size()),
                         connected.error().message.data());
            return 1;
        }
        // Bound every startup request (environment, hello) so a hung
        // unixd cannot block startup forever.
        (void)connected->set_timeout_ms(15000);
        unix_client.emplace(std::move(*connected));
    }
    std::string environment;
    if (unix_client) {
        auto remote_environment = unix_client->environment();
        if (!remote_environment) {
            std::fprintf(stderr, "unixd environment failed: %.*s\n",
                         static_cast<int>(
                             remote_environment.error().message.size()),
                         remote_environment.error().message.data());
            return 1;
        }
        environment = std::move(*remote_environment);
    } else {
        environment = environment_text();
    }
    jing::AgentSettings settings;
    settings.endpoint = endpoint.empty()
                            ? (env_or("JING_ENDPOINT").empty()
                                   ? settings.endpoint
                                   : env_or("JING_ENDPOINT"))
                            : endpoint;
    settings.model = model.empty()
                         ? (env_or("JING_MODEL").empty()
                                ? settings.model
                                : env_or("JING_MODEL"))
                         : model;
    if (!search_endpoint.empty()) {
        settings.search_endpoint = search_endpoint;
    } else if (!env_or("JING_SEARCH_ENDPOINT").empty()) {
        settings.search_endpoint = env_or("JING_SEARCH_ENDPOINT");
    }
    if (!env_or("JING_FETCH_ENDPOINT").empty()) {
        settings.fetch_endpoint = env_or("JING_FETCH_ENDPOINT");
    }
    settings.api_key = env_or("JING_API_KEY");
    if (settings.api_key.empty()) {
        settings.api_key = env_or("DEEPSEEK_API_KEY");
    }
    settings.provider =
        (is_kimi_model(settings.model) ||
         settings.endpoint.find("moonshot") != std::string::npos ||
         settings.endpoint.find("kimi") != std::string::npos)
            ? "kimi"
            : "deepseek";
    if (settings.provider == "kimi") {
        settings.kimi_api_key = env_or("KIMI_API_KEY");
        if (settings.kimi_api_key.empty()) {
            settings.kimi_api_key = env_or("MOONSHOT_API_KEY");
        }
        if (settings.kimi_api_key.empty()) {
            settings.kimi_api_key = settings.api_key;
        }
    }
    if (!env_or("JING_KIMI_ENDPOINT").empty()) {
        settings.kimi_endpoint = env_or("JING_KIMI_ENDPOINT");
    }
    if (!env_or("JING_KIMI_BASE_URL").empty()) {
        settings.kimi_base_url = env_or("JING_KIMI_BASE_URL");
    } else if (!env_or("JING_KIMI_ENDPOINT").empty()) {
        std::string base = settings.kimi_endpoint;
        constexpr std::string_view suffix = "/chat/completions";
        if (base.size() >= suffix.size() &&
            base.compare(base.size() - suffix.size(), suffix.size(),
                         suffix) == 0) {
            base.resize(base.size() - suffix.size());
        }
        settings.kimi_base_url = std::move(base);
    }
    if (const std::string ttl = env_or("JING_KIMI_CACHE_TTL");
        ttl == "5m" || ttl == "1h") {
        settings.kimi_cache_ttl = ttl;
    }
    configure_native_image_adapter(settings);
    configure_landlock_sandbox(settings);
    {
        jing::ModelCatalog::Options cat_opts;
        cat_opts.models_endpoint_override = env_or("JING_MODELS_ENDPOINT");
        cat_opts.cache_file_path =
            (std::filesystem::path(session_root()) /
             "model_catalog_cache.json").string();
        auto catalog =
            std::make_shared<jing::ModelCatalog>(std::move(cat_opts));
        catalog->load_from_disk();
        settings.model_catalog_keepalive = catalog;
    }
    settings.system_prompt = build_system_prompt(environment);
    const std::string env_max_steps = env_or("JING_MAX_STEPS");
    if (!env_max_steps.empty()) {
        char *end = nullptr;
        const unsigned long long parsed =
            std::strtoull(env_max_steps.c_str(), &end, 10);
        if (env_max_steps.front() == '-' || end == env_max_steps.c_str() ||
            *end != '\0') {
            std::fprintf(stderr, "invalid JING_MAX_STEPS value\n");
            return 2;
        }
        settings.max_steps = static_cast<std::size_t>(parsed);
    }
    if (max_steps_override.has_value()) {
        settings.max_steps = *max_steps_override;
    }
    const auto parse_unsigned_env =
        [](const std::string &value,
           unsigned long long &out) -> bool {
        if (value.empty() || value.front() == '-') {
            return false;
        }
        char *end = nullptr;
        out = std::strtoull(value.c_str(), &end, 10);
        return end != value.c_str() && *end == '\0';
    };
    if (const std::string value = env_or("JING_MAX_TOOL_CALLS");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed)) {
            std::fprintf(stderr, "invalid JING_MAX_TOOL_CALLS value\n");
            return 2;
        }
        settings.max_tool_calls_per_turn =
            static_cast<std::size_t>(parsed);
    }
    if (const std::string value = env_or("JING_TURN_BUDGET_MS");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed)) {
            std::fprintf(stderr, "invalid JING_TURN_BUDGET_MS value\n");
            return 2;
        }
        settings.turn_time_budget_ms = parsed;
    }
    if (const std::string value = env_or("JING_TURN_TOKEN_BUDGET");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed)) {
            std::fprintf(stderr,
                         "invalid JING_TURN_TOKEN_BUDGET value\n");
            return 2;
        }
        settings.turn_token_budget = parsed;
    }
    if (const std::string value = env_or("JING_MODEL_RETRY_LIMIT");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) || parsed > 10) {
            std::fprintf(stderr,
                         "invalid JING_MODEL_RETRY_LIMIT value\n");
            return 2;
        }
        settings.model_retry_limit = static_cast<std::uint32_t>(parsed);
    }
    if (const std::string value = env_or("JING_MODEL_RETRY_BACKOFF_MS");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) || parsed > 60000) {
            std::fprintf(
                stderr, "invalid JING_MODEL_RETRY_BACKOFF_MS value\n");
            return 2;
        }
        settings.model_retry_backoff_ms =
            static_cast<std::uint32_t>(parsed);
    }
    if (const std::string value = env_or("JING_MODEL_STREAM_IDLE_TIMEOUT_MS");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) || parsed > 3600000) {
            std::fprintf(
                stderr,
                "invalid JING_MODEL_STREAM_IDLE_TIMEOUT_MS value\n");
            return 2;
        }
        settings.model_stream_idle_timeout_ms =
            static_cast<std::uint32_t>(parsed);
    }
    if (const std::string value = env_or("JING_MODEL_FIRST_BYTE_TIMEOUT_MS");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) || parsed > 3600000) {
            std::fprintf(
                stderr, "invalid JING_MODEL_FIRST_BYTE_TIMEOUT_MS value\n");
            return 2;
        }
        settings.model_first_byte_timeout_ms =
            static_cast<std::uint32_t>(parsed);
    }
    if (const std::string value = env_or("JING_SUMMARY_MAX_TOKENS");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) || parsed < 1024 ||
            parsed > 65536) {
            std::fprintf(stderr, "invalid JING_SUMMARY_MAX_TOKENS value\n");
            return 2;
        }
        settings.summary_max_tokens = static_cast<std::uint32_t>(parsed);
    }
    if (const std::string value =
            env_or("JING_COMPACTION_THRESHOLD_PERCENT");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) || parsed < 5 ||
            parsed > 95) {
            std::fprintf(
                stderr,
                "invalid JING_COMPACTION_THRESHOLD_PERCENT value\n");
            return 2;
        }
        settings.context_compaction_threshold_percent =
            static_cast<std::uint64_t>(parsed);
    }
    if (const std::string value =
            env_or("JING_COMPACTION_TARGET_PERCENT");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) || parsed < 1 ||
            parsed > 90) {
            std::fprintf(
                stderr, "invalid JING_COMPACTION_TARGET_PERCENT value\n");
            return 2;
        }
        settings.context_compaction_target_percent =
            static_cast<std::uint64_t>(parsed);
    }
    if (settings.context_compaction_target_percent >=
        settings.context_compaction_threshold_percent) {
        std::fprintf(
            stderr,
            "JING_COMPACTION_TARGET_PERCENT must be smaller than "
            "JING_COMPACTION_THRESHOLD_PERCENT\n");
        return 2;
    }
    if (const std::string value =
            env_or("JING_COMPACTION_KEEP_RECENT_BYTES");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) ||
            parsed > 100000000ULL) {
            std::fprintf(
                stderr,
                "invalid JING_COMPACTION_KEEP_RECENT_BYTES value\n");
            return 2;
        }
        settings.compaction_keep_recent_bytes =
            static_cast<std::size_t>(parsed);
    }
    if (const std::string value = env_or("JING_COMPACTION_ENABLED");
        !value.empty()) {
        if (value == "0" || value == "false" || value == "off") {
            settings.compaction_enabled = false;
        } else if (value == "1" || value == "true" || value == "on") {
            settings.compaction_enabled = true;
        } else {
            std::fprintf(
                stderr, "invalid JING_COMPACTION_ENABLED value\n");
            return 2;
        }
    }
    if (const std::string value = env_or("JING_CONTEXT_BYTE_BUDGET");
        !value.empty()) {
        unsigned long long parsed = 0;
        if (!parse_unsigned_env(value, parsed) ||
            parsed > 200000000ULL) {
            std::fprintf(
                stderr, "invalid JING_CONTEXT_BYTE_BUDGET value\n");
            return 2;
        }
        settings.context_byte_budget = static_cast<std::size_t>(parsed);
    }
    if (const std::string value = env_or("JING_FALLBACK_MODELS");
        !value.empty()) {
        std::size_t start = 0;
        while (start <= value.size()) {
            const std::size_t comma = value.find(',', start);
            std::string name = value.substr(
                start, comma == std::string::npos
                           ? std::string::npos
                           : comma - start);
            while (!name.empty() &&
                   (name.front() == ' ' || name.front() == '\t')) {
                name.erase(name.begin());
            }
            while (!name.empty() &&
                   (name.back() == ' ' || name.back() == '\t')) {
                name.pop_back();
            }
            if (!name.empty()) {
                settings.fallback_models.push_back(std::move(name));
            }
            if (comma == std::string::npos) {
                break;
            }
            start = comma + 1;
        }
    }
    settings.tools_dir = session_root() + "/tools";
    if (unix_client) {
        settings.file_provider =
            std::make_shared<jing::RemoteFileProvider>(unix_socket);
        settings.file_workspace_root =
            std::filesystem::path(environment_cwd(environment));
    }
    {
        std::error_code workspace_error;
        const auto cwd =
            std::filesystem::current_path(workspace_error);
        if (!workspace_error) {
            settings.workspace_root = cwd;
        }
    }

    // Execution-host attribution: who runs shell/fs for this process.
    settings.exec_host = resolve_exec_host(unix_client);
    if (mode == "rpc") {
        jing::ShellRunner rpc_shell;
        if (!unix_socket.empty()) {
            rpc_shell = make_remote_shell_runner(unix_socket);
        }
        return run_rpc_mode(settings, std::move(rpc_shell),
                            active_host_name, serve_requested,
                            headless_requested);
    }

    auto application =
        libliui::core::Application::create(
            libliui::core::Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "application_create failed\n");
        return 1;
    }
    jing::app::JingThemeManager theme_mgr;
    std::atomic<bool> system_dark_pref{false};
    if (auto scheme = libliui::core::Application::read_color_scheme();
        scheme && *scheme == LIBLIUI_CORE_COLOR_SCHEME_DARK) {
        system_dark_pref.store(true);
    }
    theme_mgr.set_system_dark(system_dark_pref.load());
    std::atomic<bool> theme_dirty{true};

    App app;
    app.application = &*application;
    app.theme_ = theme_mgr.resolve_active();
    if (!remote_session_host.empty()) {
        auto link = std::make_shared<RemoteSessionLink>();
        link->set_event_callback([&app](nlohmann::json value) {
            app.enqueue_remote_event(std::move(value));
        });
        std::string link_error;
        const bool link_started =
            local_daemon_client
                ? link->start_local(link_error)
                : link->start(remote_ssh_target, link_error);
        if (!link_started) {
            std::fprintf(stderr, "%s session %s: %s\n",
                         local_daemon_client ? "local daemon" : "remote",
                         remote_session_host.c_str(),
                         link_error.c_str());
            return 1;
        }
        auto list_reply =
            link->request(rpcmsg::make_command(rpcmsg::kCmdSessionList), 20000);
        if (!list_reply || !list_reply->value("ok", false)) {
            std::fprintf(stderr,
                         "remote session %s: session.list failed\n",
                         remote_session_host.c_str());
            return 1;
        }
        const nlohmann::json list_data = (*list_reply)["data"];
        const std::string mirror_root = remote_mirror_root(
            local_daemon_client ? std::string("local-daemon")
                                : remote_session_host);
        std::error_code mirror_error;
        std::filesystem::remove_all(mirror_root, mirror_error);
        auto mirror = jing::SessionStore::open(mirror_root);
        if (!mirror) {
            std::fprintf(stderr, "session mirror failed: %s\n",
                         mirror.error().c_str());
            return 1;
        }
        jing::SessionStore mirror_store = std::move(*mirror);
        if (list_data.contains("sessions") &&
            list_data["sessions"].is_array()) {
            for (const auto &item : list_data["sessions"]) {
                const std::string id = json_string_field(item, "id");
                if (id.empty()) {
                    continue;
                }
                const std::int64_t updated =
                    json_int_field(item, "updated_at");
                (void)mirror_store.import_session(
                    id, json_string_field(item, "title"),
                    json_string_field(item, "parent_id"),
                    json_bool_field(item, "archived"), updated, updated);
            }
        }
        std::string current = json_string_field(list_data, "current");
        if (current.empty() || !mirror_store.switch_to(current)) {
            const auto sessions = mirror_store.sessions();
            if (!sessions.empty()) {
                current = sessions.front().id;
                (void)mirror_store.switch_to(current);
            }
        }
        if (!current.empty()) {
            std::uint64_t after_seq = 0;
            for (;;) {
                nlohmann::json request = rpcmsg::encode_session_entries(
                    current, after_seq, 5000);
                auto entries = link->request(request, 20000);
                if (!entries || !entries->value("ok", false)) {
                    break;
                }
                const nlohmann::json &data = (*entries)["data"];
                if (!data.contains("entries") ||
                    !data["entries"].is_array()) {
                    break;
                }
                std::uint64_t last_seq = after_seq;
                for (const auto &item : data["entries"]) {
                    last_seq = std::max<std::uint64_t>(
                        last_seq, static_cast<std::uint64_t>(
                                      json_int_field(item, "seq")));
                    (void)mirror_store.append(
                        entry_channel_from_key(json_string_field(
                            item, "channel", "conversation")),
                        entry_kind_from_key(json_string_field(
                            item, "kind", "assistant")),
                        json_string_field(item, "title"),
                        json_string_field(item, "text"),
                        json_int_field(item, "timestamp"));
                }
                const bool has_more =
                    data.contains("has_more")
                        ? data["has_more"].get<bool>()
                        : data["entries"].size() >= 5000;
                if (!has_more || last_seq <= after_seq) {
                    break;
                }
                after_seq = last_seq;
            }
        }
        app.session_store =
            std::make_unique<jing::SessionStore>(std::move(mirror_store));
        app.configure_remote_session(remote_session_host, link,
                                     local_daemon_client);
    } else {
    auto store = jing::SessionStore::open(session_root());
    if (!store) {
        std::fprintf(stderr, "session store failed: %s\n",
                     store.error().c_str());
        return 1;
    }
    jing::SessionStore initial_store = std::move(*store);
    if (!initial_store.sessions().empty()) {
        (void)initial_store.switch_to(initial_store.sessions().front().id);
    } else {
        (void)initial_store.create_new();
    }
    app.session_store =
        std::make_unique<jing::SessionStore>(std::move(initial_store));
    app.storage_actor_ = std::make_unique<jing::StorageActor>();
    app.storage_actor_->start();
    if (const auto key = app.session_store->app_setting("kimi_api_key")) {
        settings.kimi_api_key = *key;
    }
    settings.anonymous_user_id =
        ensure_anonymous_user_id(app.session_store.get());
    }
    {
        std::string workspace_error;
        if (!apply_workspace_root(settings, *app.session_store,
                                  &workspace_error)) {
            std::fprintf(stderr, "workspace failed: %s\n",
                         workspace_error.c_str());
            return 1;
        }
        append_workspace_guidance(settings, *app.session_store);
    }
    if (app.storage_actor_) {
        jing::SessionStore *sp = app.session_store.get();
        const std::filesystem::path ws_root = settings.workspace_root;
        app.storage_actor_->post("gui_startup_maintenance", [sp, ws_root]() {
            if (!sp) return;
            (void)sp->archive_idle_sessions();
            (void)sp->archive_idle_sessions(0, true);
            (void)jing::prune_state_backups_json(*sp);
            (void)jing::retain_git_history_json(
                *sp, make_backup_agent_config(*sp, ws_root));
        });
    }
    app.account = jing::DeepSeekAccount::open(session_root());
    if (settings.model_catalog_keepalive) {
        auto catalog = std::static_pointer_cast<jing::ModelCatalog>(
            settings.model_catalog_keepalive);
        settings.context_window_provider =
            [catalog, api_key = settings.api_key, account = app.account](
                std::string_view model) -> std::uint64_t {
            const std::string token =
                account ? account->token() : std::string{};
            const std::string ck =
                jing::credential_cache_key(api_key, token);
            return catalog->resolve_profile(model, ck).context_window;
        };
        settings.image_capability_lookup =
            [catalog, api_key = settings.api_key, account = app.account](
                std::string_view model) -> bool {
            const std::string token =
                account ? account->token() : std::string{};
            const std::string ck =
                jing::credential_cache_key(api_key, token);
            const auto prof = catalog->resolve_profile(model, ck);
            if (prof.provider != "deepseek") {
                return false;
            }
            return prof.supports_image;
        };
        app.model_catalog = catalog;
        settings.web_chat_mode =
            env_or("JING_WEB_CHAT_MODE") == "1" ||
            app.session_store->app_setting("web_chat_mode").value_or("off") == "on";
        settings.file_store = std::make_shared<jing::DeepSeekFileStore>(
            (std::filesystem::path(session_root()) /
             "deepseek_files_index.json").string());
        settings.file_upload_context =
            [endpoint = settings.endpoint, api_key = settings.api_key,
             account = app.account, &app]() -> jing::FileUploadConnection {
            jing::FileUploadConnection fc;
            fc.files_base_url = jing::files_base_url_from_chat(
                endpoint, env_or("JING_FILES_ENDPOINT"));
            fc.api_key = api_key;
            fc.account_token = account ? account->token() : std::string{};
            if (app.session_store) {
                const std::string mode =
                    app.session_store->app_setting("deepseek_auth_mode")
                        .value_or("auto");
                if (mode == "api_key") {
                    fc.account_token.clear();
                } else if (mode == "account") {
                    fc.api_key.clear();
                }
            }
            if (!fc.account_token.empty() &&
                !jing::endpoint_allows_account_token(endpoint)) {
                fc.account_token.clear();
            }
            return fc;
        };
        {
            const std::string fm = env_or("JING_IMAGE_FILE_MODE");
            if (fm == "inline") settings.image_file_mode = "inline";
        }
        app.deepseek_api_key_ = settings.api_key;
        app.deepseek_endpoint_ = settings.endpoint;
        app.maybe_start_catalog_refresh();
    }
    app.default_model = settings.model;
    app.set_kimi_api_key(settings.kimi_api_key);
    app.default_reasoning_effort = settings.reasoning_effort;
    app.default_permission_mode =
        std::string(jing::permission_mode_key(settings.permission_mode));
    app.backup_jobs = std::make_unique<jing::AsyncBackupJobs>(
        *app.session_store, [&app]() -> jing::BackupAgentConfig {
            const auto fallback =
                app.agent ? app.agent->workspace_root()
                          : std::filesystem::path{};
            return make_backup_agent_config(
                *app.session_store, fallback);
        });
    settings.search_sessions =
        [&app](std::string_view query, std::string_view session_id,
               std::size_t limit, std::int64_t since_ms,
               std::int64_t until_ms, std::string_view channel,
               std::string_view kind) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        std::optional<std::string_view> scope;
        if (!session_id.empty()) {
            scope = session_id;
        }
        return jing::session_search_json(*app.session_store, query,
                                         scope, limit, since_ms,
                                         until_ms, channel, kind);
    };
    settings.compare_sessions =
        [&app](std::string_view session_a, std::string_view session_b,
               std::size_t limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        return jing::session_compare_json(*app.session_store,
                                          session_a, session_b, limit);
    };
    settings.merge_sessions =
        [&app](std::string_view source_id, std::string_view target_id,
               std::optional<std::int64_t> from_seq,
               std::optional<std::int64_t> to_seq,
               std::size_t limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        return jing::session_merge_json(*app.session_store, source_id,
                                        target_id, from_seq, to_seq,
                                        limit);
    };
    settings.read_session =
        [&app](std::string_view session_id, std::uint64_t after_seq,
               std::size_t limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        return jing::session_read_json(*app.session_store, session_id,
                                       after_seq, limit);
    };
    settings.read_artifact =
        [&app](std::string_view artifact_id, std::uint64_t offset,
               std::uint64_t max_bytes) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        return jing::artifact_read_json(*app.session_store, artifact_id,
                                       offset, max_bytes);
    };
    settings.search_operations =
        [&app](std::string_view query, std::string_view workspace,
               std::int64_t since_ms, std::int64_t until_ms,
               std::size_t limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        return jing::operation_search_json(
            *app.session_store, query, workspace, since_ms, until_ms,
            limit);
    };
    settings.backup_status =
        [&app](std::size_t limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        const auto fallback =
            app.agent ? app.agent->workspace_root()
                      : std::filesystem::path{};
        return jing::backup_status_json(
            *app.session_store,
            make_backup_agent_config(*app.session_store,
                                     fallback),
            limit);
    };
    settings.memory_status = [&app]() -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        try {
            nlohmann::json status = nlohmann::json::parse(
                jing::memory_status_json(*app.session_store));
            status["local"] =
                app.agent_local_resource_status();
            return status.dump();
        } catch (...) {
            return R"({"error":"local resource status unavailable"})";
        }
    };
    settings.backup_search =
        [&app](std::string_view query, std::string_view kind,
               std::uint64_t before_id,
               std::size_t limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        return jing::backup_search_json(
            *app.session_store, query, kind, before_id, limit);
    };
    settings.backup_inspect =
        [&app](std::uint64_t backup_id, std::string_view path,
               std::size_t max_bytes) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        const auto fallback =
            app.agent ? app.agent->workspace_root()
                      : std::filesystem::path{};
        return jing::backup_inspect_json(
            *app.session_store,
            make_backup_agent_config(*app.session_store,
                                     fallback),
            backup_id, path, max_bytes);
    };
    settings.backup_compare =
        [&app](std::uint64_t backup_id_a, std::uint64_t backup_id_b,
               std::size_t limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        const auto fallback =
            app.agent ? app.agent->workspace_root()
                      : std::filesystem::path{};
        return jing::backup_compare_json(
            *app.session_store,
            make_backup_agent_config(*app.session_store, fallback),
            backup_id_a, backup_id_b, limit);
    };
    settings.recovery_preview =
        [&app](std::uint64_t backup_id,
               std::size_t limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        const auto fallback =
            app.agent ? app.agent->workspace_root()
                      : std::filesystem::path{};
        return jing::recovery_preview_json(
            *app.session_store,
            make_backup_agent_config(*app.session_store,
                                     fallback),
            backup_id, limit);
    };
    settings.recovery_apply =
        [&app](std::uint64_t backup_id,
               const std::vector<std::string> &paths,
               bool all, std::string_view call_id) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        if (!app.backup_jobs) {
            return R"({"error":"backup jobs unavailable"})";
        }
        return app.backup_jobs->submit_recovery(
            backup_id, paths, all, call_id);
    };
    settings.backup_run =
        [&app](std::string_view kind,
               std::string_view call_id) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        if (!app.backup_jobs) {
            return R"({"error":"backup jobs unavailable"})";
        }
        return app.backup_jobs->submit_backup(kind, call_id);
    };
    settings.backup_verify =
        [&app](std::uint64_t backup_id,
               std::string_view call_id) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        if (!app.backup_jobs) {
            return R"({"error":"backup jobs unavailable"})";
        }
        return app.backup_jobs->submit_verify(backup_id, call_id);
    };
    settings.backup_drill =
        [&app](std::uint64_t backup_id,
               std::string_view call_id) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        if (!app.backup_jobs) {
            return R"({"error":"backup jobs unavailable"})";
        }
        return app.backup_jobs->submit_drill(backup_id, call_id);
    };
    settings.job_poll =
        [&app](std::string_view job_id) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        if (!app.backup_jobs) {
            return R"({"error":"backup jobs unavailable"})";
        }
        return app.backup_jobs->poll(job_id);
    };
    settings.job_cancel =
        [&app](std::string_view job_id) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        if (!app.backup_jobs) {
            return R"({"error":"backup jobs unavailable"})";
        }
        return app.backup_jobs->cancel(job_id);
    };
    settings.job_retry =
        [&app](std::string_view job_id) -> std::string {
        if (!app.session_store || !app.backup_jobs) {
            return R"({"error":"backup jobs unavailable"})";
        }
        return app.backup_jobs->retry(job_id);
    };
    std::shared_ptr<jing::ToolCheckpointMerger> gui_cp_merger =
        app.session_store
            ? std::make_shared<jing::ToolCheckpointMerger>(
                  *app.session_store,
                  app.session_store->root().string())
            : nullptr;
    settings.before_tool =
        [gui_cp_merger](std::string_view tool, std::string_view arguments,
                        std::string_view call_id) {
        if (!gui_cp_merger) return;
        gui_cp_merger->submit(tool, arguments, call_id);
    };
    settings.check_shell_command =
        [&app](std::string_view command) -> std::string {
        if (!app.session_store) {
            return {};
        }
        const auto fallback =
            app.agent ? app.agent->workspace_root()
                      : std::filesystem::path{};
        return jing::backup_guard_shell_command(
            make_backup_agent_config(*app.session_store, fallback),
            command);
    };
    settings.check_write_path =
        [&app](std::string_view path) -> std::string {
        if (!app.session_store) {
            return {};
        }
        const auto fallback =
            app.agent ? app.agent->workspace_root()
                      : std::filesystem::path{};
        return jing::backup_guard_write_path(
            make_backup_agent_config(*app.session_store, fallback),
            path);
    };
    settings.memory_search =
        [&app](std::string_view query, std::size_t limit,
               std::int64_t since_ms, std::int64_t until_ms) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        return jing::memory_search_json(
            *app.session_store, query, limit, since_ms, until_ms);
    };
    settings.operation_context =
        [&app](std::uint64_t operation_id,
               std::size_t journal_limit) -> std::string {
        if (!app.session_store) {
            return R"({"error":"session store unavailable"})";
        }
        return jing::operation_context_with_provider_json(
            *app.session_store, operation_id, journal_limit,
            app.agent != nullptr ? app.agent->file_provider().get()
                                 : nullptr);
    };
    settings.desktop_control_status = [&app]() -> std::string {
        return app.desktop_control_status_json();
    };
    settings.desktop_hide_window = [&app]() -> std::string {
        return app.agent_hide_window();
    };
    settings.desktop_restore_window = [&app]() -> std::string {
        return app.agent_restore_window();
    };
    settings.desktop_windows = [&app](std::string_view) -> std::string {
        return app.agent_desktop_windows();
    };
    settings.desktop_observe =
        [&app](std::string_view arguments) -> std::string {
        return app.agent_desktop_observe(arguments);
    };
    settings.desktop_input =
        [&app](std::string_view arguments) -> std::string {
        return app.agent_desktop_input(arguments);
    };
    settings.desktop_activate_window =
        [&app](std::string_view arguments) -> std::string {
        return app.agent_desktop_activate_window(arguments);
    };
    settings.tool_filter = [&app](std::string_view name) {
        return app.agent_tool_allowed(name);
    };
    settings.timer_tool = true;
    settings.goal_tool =
        [&app](std::string_view name, std::string_view arguments)
            -> std::string {
        if (!app.session_store) {
            return R"({"ok":false,"error":"session store unavailable"})";
        }
        return jing::goal_tool_call(*app.session_store, name,
                                    arguments);
    };
    settings.memory_note_tool =
        [&app](std::string_view name, std::string_view arguments)
            -> std::string {
        if (!app.session_store) {
            return R"({"ok":false,"error":"session store unavailable"})";
        }
        if (name == "memory_note") {
            return jing::memory_note_json(*app.session_store,
                                          arguments);
        }
        return R"({"ok":false,"error":"未知工具"})";
    };
    settings.todo_tool =
        [&app](std::string_view name, std::string_view arguments)
            -> std::string {
        if (!app.session_store) {
            return R"({"ok":false,"error":"session store unavailable"})";
        }
        return jing::todo_tool_call(*app.session_store, name,
                                    arguments);
    };
    settings.tool_result_preview =
        [&app](std::string_view name, std::string_view result) {
        return app.agent_tool_result_preview(name, result);
    };
    settings.store_artifact =
        [&app](std::string_view text,
               std::string_view media_type) -> std::string {
        if (!app.session_store) {
            return {};
        }
        const auto stored =
            app.session_store->put_artifact(text, media_type);
        return stored ? stored->id : std::string{};
    };
    app.status =
        "模型 " + settings.model +
        (app.account && app.account->logged_in()
             ? " · DeepSeek 账号"
             : (settings.api_key.empty() ? " · 未配置账号/API key"
                                         : " · API key"));
    jing::ShellRunner shell_runner;
    if (!unix_socket.empty()) {
        shell_runner = make_remote_shell_runner(unix_socket);
    }

    app.configure_host(active_host_name);
    app.configure_agent_factory(
        [settings, &app, account = app.account, shell_runner](
            std::shared_ptr<SessionTag> tag)
        -> std::unique_ptr<jing::Agent> {
        jing::AgentSettings agent_settings = settings;
        agent_settings.anonymous_user_id =
            ensure_anonymous_user_id(app.session_store.get());
        agent_settings.timer_load = [&app](const std::string &sid) -> std::string {
            if (!app.session_store) {
                return {};
            }
            return app.session_store
                ->app_setting("session_timers:" + sid)
                .value_or("");
        };
        agent_settings.timer_save =
            [&app](const std::string &sid, std::string_view value) -> bool {
            if (!app.session_store) {
                return false;
            }
            const bool ok = app.session_store->set_app_setting(
                "session_timers:" + sid, value);
            if (ok) {
                app.notify_timer_changed();
            }
            return ok;
        };
        agent_settings.record_usage =
            [&app](const std::vector<jing::UsageLedgerRecord> &recs) -> bool {
            return app.session_store &&
                   app.session_store->record_usage_ledger(recs);
        };
        agent_settings.job_store_create =
            [&app](const std::string &req_json, const std::string &sid,
                   const std::string &call_id) -> std::string {
            if (!app.session_store) return {};
            const std::string id = app.session_store->create_job("shell", req_json, sid, call_id);
            if (!id.empty()) (void)app.session_store->start_job(id);
            return id;
        };
        agent_settings.job_store_finish =
            [&app](const std::string &db_id, bool ok,
                   const std::string &res_json, const std::string &err) {
            if (app.session_store) (void)app.session_store->finish_job(db_id, ok, res_json, err);
        };
        agent_settings.job_store_recent =
            [&app](const std::string &sid, std::size_t limit) -> nlohmann::json {
            nlohmann::json arr = nlohmann::json::array();
            if (!app.session_store) return arr;
            for (const auto &j : app.session_store->recent_jobs(200)) {
                if (j.kind != "shell") continue;
                if (!sid.empty() && j.session_id != sid) continue;
                arr.push_back(nlohmann::json{
                    {"job_id", j.call_id}, {"store_id", j.id},
                    {"status", j.status}, {"ok", j.status == "succeeded"},
                    {"result", j.result.substr(0, 4000)},
                    {"error", j.error}, {"created_at", j.created_at},
                    {"finished_at", j.finished_at}});
                if (arr.size() >= limit) break;
            }
            return arr;
        };
        agent_settings.native_title = [&app, tag](std::string_view title) {
            if (app.session_store) {
                (void)app.session_store->rename_session(tag->id, title);
            }
        };
        auto created_agent = std::make_unique<jing::Agent>(
            agent_settings,
            [settings, &app, account, tag](
                const nlohmann::json &request)
                -> std::expected<nlohmann::json, std::string> {
                jing::app::ModelBridgeOptions bridge_opts;
                bridge_opts.agent_getter = [tag] {
                    return tag->agent.load();
                };
                bridge_opts.external_cancelled = [&app] {
                    return app.shutting_down();
                };
                bridge_opts.auth_mode_getter = [&app] {
                    return app.session_store
                        ? app.session_store
                              ->app_setting("deepseek_auth_mode")
                              .value_or("auto")
                        : std::string("auto");
                };
                return jing::app::run_bridge_model(
                    settings, request, account.get(), bridge_opts,
                    [&app, tag](jing::ModelDeltaKind kind,
                                std::string_view text) {
                        jing::AgentEvent event;
                        if (kind == jing::ModelDeltaKind::reasoning) {
                            event.kind =
                                jing::AgentEventKind::reasoning_delta;
                        } else if (kind == jing::ModelDeltaKind::content) {
                            event.kind =
                                jing::AgentEventKind::assistant_delta;
                        } else if (kind == jing::ModelDeltaKind::server_tool) {
                            event.kind = jing::AgentEventKind::server_tool;
                        } else {
                            event.kind =
                                jing::AgentEventKind::tool_call_delta;
                        }
                        event.title = "景";
                        event.text = std::string(text);
                        app.enqueue_agent_for(tag->id,
                                              std::move(event));
                    });
            },
            [&app, tag](std::string_view command) {
                // 后台会话不弹审批：直接拒绝（不碰任何共享状态）。
                if (!tag->foreground.load()) {
                    return false;
                }
                return app.request_approval_for(tag, command);
            },
            [&app, tag](jing::AgentEvent event) {
                const std::string esid = event.session_id.empty()
                                             ? tag->id
                                             : event.session_id;
                app.enqueue_agent_for(esid, std::move(event));
            },
            shell_runner,
            [&app, tag](const jing::UserQuestion &question)
                -> std::optional<jing::UserQuestionAnswer> {
                if (!tag->foreground.load()) {
                    return std::nullopt;
                }
                return app.request_question_for(tag, question);
            });
        created_agent->set_session_id(tag->id);
        created_agent->reload_timers(tag->id);
        return created_agent;
        });
    // FE-02 主题联动：持久化外观模式、系统 color-scheme 监听与按需主题应用。
    bool theme_initialized_from_store = false;
    bool last_applied_system_dark = theme_mgr.preference() ==
                                    jing::app::ThemePreference::dark;
    auto apply_theme_now = [&]() {
        theme_mgr.set_system_dark(system_dark_pref.load());
        if (const auto *t = theme_mgr.resolve_active()) {
            app.set_active_theme(*t);
        }
        last_applied_system_dark = system_dark_pref.load();
        theme_dirty.store(false);
    };
    app.on_theme_preference_change =
        [&](std::string_view key) {
            theme_mgr.set_preference(jing::app::theme_preference_from_key(key));
            theme_dirty.store(true);
        };
    std::optional<libliui::core::EventSource> color_scheme_watch;
    if (auto watched = application->watch_color_scheme(
            [&system_dark_pref, &theme_dirty](std::uint32_t scheme) {
                system_dark_pref.store(
                    scheme == LIBLIUI_CORE_COLOR_SCHEME_DARK);
                theme_dirty.store(true);
            })) {
        color_scheme_watch = std::move(*watched);
    }
    (void)app.create_foreground_agent();
    (void)app.agent->set_history(app.session_store->agent_history());
    app.apply_session_settings();
    app.start_timer_pump();

    std::optional<libliui::core::Window> window;
    libliui::core::Window::Callbacks callbacks{
        .frame =
            [&](Canvas &canvas) {
                ++app.frame_count;
                if (!theme_initialized_from_store && app.session_store) {
                    theme_initialized_from_store = true;
                    const std::string mode =
                        app.session_store->app_setting("theme_mode")
                            .value_or("system");
                    theme_mgr.set_preference(
                        jing::app::theme_preference_from_key(mode));
                    theme_dirty.store(true);
                }
                if (theme_dirty.load() ||
                    system_dark_pref.load() != last_applied_system_dark) {
                    apply_theme_now();
                }
                app.prepare_frame_data();
                app.draw(canvas, *app.theme_);
                if (app.frame_snapshot.attached() &&
                    app.frame_snapshot.take_want() && app.window != nullptr) {
                    auto requested = app.window->capture_next(
                        [snapshot = &app.frame_snapshot](
                            std::uint32_t width, std::uint32_t height,
                            std::span<const std::uint8_t> pixels) {
                            snapshot->set_frame(pixels.data(), width, height);
                        });
                    if (!requested) {
                        app.frame_snapshot.mark();
                    }
                }
            },
        .close =
            [&] {
                app.handle_window_close();
            },
        .pointer =
            [&](const PointerEvent &event) {
                app.handle_pointer(event);
            },
        .touch =
            [&](const TouchEvent &event) {
                app.handle_touch(event);
            },
        .tablet = {},
        .tablet_pad = {},
        .drag = {},
        .drag_source = {},
        .pointer_constraint = {},
        .key =
            [&](const KeyEvent &event) {
                app.handle_key(event);
            },
        .focus =
            [&app](bool focused) {
                app.notify_window_focus(focused);
            },
        .text_input =
            [&](const TextInputEvent &event) {
                app.handle_text(event);
            },
        .paste =
            [&](const libliui::core::PasteEvent &event) {
                app.handle_paste(event.text);
            },
        .state =
            [&app](const libliui::core::WindowState &state) {
                app.notify_window_state(state);
            },
    };
    const std::string window_title =
        active_host_name.empty()
            ? std::string("景 · 实现愿望的窗口")
            : "景 · " + active_host_name + " · 实现愿望的窗口";
    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{
            .width = static_cast<std::uint32_t>(window_width),
            .height = static_cast<std::uint32_t>(window_height),
            .title = window_title,
        },
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window_create failed\n");
        return 1;
    }
    window = std::move(*created);
    app.window = &*window;
    if (const auto initial_state = window->state(); initial_state) {
        app.notify_window_state(*initial_state);
    }
    app.initialize_tray();
    (void)window->set_app_id("libliui-jing");
    (void)window->set_icon_name("libliui-jing");
    (void)window->set_decoration_mode(
        libliui::core::DecorationMode::server_side);
    (void)window->set_min_size(1024u, 600u);
    if (fullscreen_requested) {
        (void)window->set_fullscreen(true);
    }
    app.focus_composer();
    (void)window->request_frame();
    if (!agency_socket.empty() || atspi_requested) {
        if (!app.attach_agency(agency_socket, atspi_requested, agency_ask)) {
            std::fprintf(stderr, "jing Agency unavailable\n");
            return 1;
        }
    }
    if (autostart_requested) {
        app.hide_window_to_tray(false, false);
    }
    if (initial_wish) {
        app.set_input_text(*initial_wish);
        app.send_wish();
    }
    if (!screenshot_path.empty()) {
        const auto requested = window->capture_next(
            [&application, screenshot_path](
                std::uint32_t width, std::uint32_t height,
                std::span<const std::uint8_t> pixels) {
                std::ofstream file(screenshot_path,
                                   std::ios::binary |
                                       std::ios::trunc);
                if (file) {
                    file << "P6\n" << width << ' ' << height
                         << "\n255\n";
                    for (std::size_t i = 0;
                         i + 3 < pixels.size(); i += 4) {
                        const char rgb[3] = {
                            static_cast<char>(pixels[i + 2]),
                            static_cast<char>(pixels[i + 1]),
                            static_cast<char>(pixels[i])};
                        file.write(rgb, 3);
                    }
                }
                (void)application->stop();
            });
        if (!requested) {
            std::fprintf(stderr, "window capture request failed\n");
            return 1;
        }
    }

    std::optional<std::jthread> quit_thread;
    if (quit_after_ms != 0) {
        quit_thread.emplace([&application, quit_after_ms](
                                std::stop_token stop) {
            const auto deadline =
                std::chrono::steady_clock::now() +
                std::chrono::milliseconds(quit_after_ms);
            while (!stop.stop_requested()) {
                if (std::chrono::steady_clock::now() >= deadline) {
                    (void)application->stop();
                    return;
                }
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(25));
            }
        });
    }
    const auto run_result = application->run();
    app.shutdown();
    app.window = nullptr;
    if (quit_thread) {
        quit_thread->request_stop();
        quit_thread->join();
    }
    if (!run_result) {
        std::fprintf(stderr, "application_run failed\n");
        return 1;
    }
    if (app.frame_count == 0) {
        std::fprintf(stderr, "jing rendered no frames\n");
        return 1;
    }
    return 0;
}
