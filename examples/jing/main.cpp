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
#include "core/base64.hpp"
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
#include "rpc_messages.hpp"
#include "app_rpc_server.hpp"
#include "app_common.hpp"
#include "app_ui_common.hpp"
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
using jing::app::RemoteControlLink;
using jing::app::make_remote_shell_runner;
using jing::app::resolve_exec_host;
using jing::app::configure_landlock_sandbox;
using jing::app::configure_native_image_adapter;
using jing::app::image_dimensions_from_bytes;
using jing::app::prompt_image_attachment;

using namespace jing::app;

namespace {

// （布局几何、文本处理与共享辅助层已移至 app_ui_common.hpp/.cpp）



class App {
public:
    App() {
        if (auto created = TextEdit::create(true)) {
            input_edit_.emplace(std::move(*created));
        }
        if (auto created = TextEdit::create(false)) {
            search_edit_.emplace(std::move(*created));
        }
        if (auto created = TextEdit::create(false)) {
            host_edit_.emplace(std::move(*created));
        }
        if (auto created = TextEdit::create(false)) {
            kimi_edit_.emplace(std::move(*created));
        }
        if (auto created = TextEdit::create(false)) {
            rename_edit_.emplace(std::move(*created));
        }
        conversation_view_cache_.render_context = &entry_render_context_;
        system_view_cache_.render_context = &entry_render_context_;
        trajectory_view_cache_.render_context = &entry_render_context_;
    }
    App(const App &) = delete;
    App &operator=(const App &) = delete;
    ~App() { shutdown(); }

    libliui::core::Application *application = nullptr;
    libliui::core::Window *window = nullptr;
    const Theme *theme_ = nullptr;
    const Theme *cache_theme_ = nullptr;
    std::unique_ptr<jing::Agent> agent;
    std::unique_ptr<jing::SessionStore> session_store;
    std::unique_ptr<jing::AsyncBackupJobs> backup_jobs;
    std::shared_ptr<jing::DeepSeekAccount> account;
    std::shared_ptr<jing::ModelCatalog> model_catalog;
    std::string deepseek_api_key_;
    std::string deepseek_endpoint_;
    CatalogRefreshWorker catalog_refresher_;
    std::chrono::steady_clock::time_point catalog_last_check_{};
    std::string default_model = "deepseek-flash";
    std::string default_reasoning_effort = "high";
    std::string default_permission_mode = "workspace_write";
    std::string status;
    unsigned frame_count = 0;
    libliui_example::AgencyFrameSnapshot frame_snapshot;

    void apply_session_settings() {
        // Every session switch/fork/archive path ends here; keep the
        // foreground Agent's event tag on the visible session so its events
        // are not mistaken for a background session's.
        if (agent_tag && session_store) {
            agent_tag->id = session_store->current_id();
        }
        if (!agent || !session_store) {
            return;
        }
        turn_start_seq_ = 0;
        const std::string model = session_store->model_setting().empty()
                                      ? default_model
                                      : session_store->model_setting();
        const std::string effort =
            session_store->reasoning_effort_setting().empty()
                ? default_reasoning_effort
                : session_store->reasoning_effort_setting();
        refresh_kimi_key();
        agent->set_model(model);
        agent->set_reasoning_effort(
            is_kimi_model(model) && effort == "none" ? "low" : effort);
        agent->set_web_chat_mode(
            session_store->app_setting("web_chat_mode").value_or("off") == "on");
        apply_model_provider(model);
        const std::string mode_key =
            session_store->permission_mode_setting().empty()
                ? default_permission_mode
                : session_store->permission_mode_setting();
        agent->set_permission_mode(
            jing::parse_permission_mode(mode_key).value_or(
                jing::PermissionMode::workspace_write));
        agent->set_last_prompt_tokens(
            session_store->prompt_tokens_setting());
    }

    void refresh_kimi_key() {
        if (!session_store) {
            return;
        }
        if (const auto saved =
                session_store->app_setting("kimi_api_key")) {
            kimi_api_key_ = *saved;
        }
        if (kimi_edit_) {
            (void)kimi_edit_->set_text(kimi_api_key_);
            (void)kimi_edit_->set_selection(kimi_api_key_.size(),
                                            kimi_api_key_.size());
        }
    }

    void set_kimi_api_key(std::string key) {
        kimi_api_key_ = std::move(key);
        if (agent) {
            agent->set_kimi_api_key(kimi_api_key_);
        }
    }

    std::string current_catalog_cred_key() const {
        return jing::credential_cache_key(
            deepseek_api_key_,
            account ? account->token() : std::string{});
    }

    std::vector<std::string> available_models() const {
        std::vector<std::string> out;
        if (model_catalog) {
            for (const auto &e :
                 model_catalog->menu_models_for(current_catalog_cred_key())) {
                out.push_back(e.id);
            }
        } else {
            out = {"deepseek-flash", "deepseek-v4-pro", "kimi-k3.1-pro"};
        }
        const std::string current =
            agent ? agent->model() : default_model;
        if (!current.empty() &&
            std::find(out.begin(), out.end(), current) == out.end()) {
            out.push_back(current);
        }
        return out;
    }

    bool model_supports_image_hint(std::string_view model) const {
        if (!model_catalog) {
            return false;
        }
        return model_catalog
            ->resolve_profile(model, current_catalog_cred_key())
            .supports_image;
    }

    void maybe_start_catalog_refresh() {
        if (!model_catalog || catalog_refresher_.running()) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (catalog_last_check_.time_since_epoch().count() != 0 &&
            now - catalog_last_check_ < std::chrono::seconds(30)) {
            return;
        }
        catalog_last_check_ = now;
        const std::string cred_key = current_catalog_cred_key();
        if (!model_catalog->needs_refresh(cred_key)) {
            return;
        }
        const std::string chat_endpoint =
            deepseek_endpoint_.empty()
                ? std::string("https://api.deepseek.com/chat/completions")
                : deepseek_endpoint_;
        const std::string api_key = deepseek_api_key_;
        const std::string token =
            account ? account->token() : std::string{};
        auto catalog = model_catalog;
        catalog_refresher_.start(
            [catalog, cred_key, chat_endpoint, api_key, token](
                std::function<bool()> cancelled) {
                (void)catalog->refresh(cred_key, chat_endpoint, api_key,
                                       token, "0.3.0-rc.2",
                                       std::move(cancelled));
            });
    }

    void apply_model_provider(std::string_view model) {
        if (!agent) {
            return;
        }
        const bool kimi = is_kimi_model(model);
        agent->set_provider(kimi ? "kimi" : "deepseek");
        agent->set_kimi_api_key(kimi_api_key_);
    }

    void save_kimi_api_key() {
        if (kimi_edit_) {
            kimi_api_key_ = trim_copy(kimi_edit_->text());
        }
        if (session_store) {
            (void)session_store->set_app_setting("kimi_api_key",
                                                 kimi_api_key_);
        }
        if (agent) {
            agent->set_kimi_api_key(kimi_api_key_);
        }
        status = kimi_api_key_.empty() ? "已清除 Kimi API key"
                                       : "已保存 Kimi API key";
        request_frame();
    }

    std::vector<RemoteHostConfig> configured_hosts() const {
        if (remote_session_) {
            // The mirror store has no app settings; the host list lives in
            // the local state dir and was cached when the client started.
            return remote_hosts_cache_;
        }
        if (!session_store) {
            return {};
        }
        return parse_remote_hosts(
            session_store->app_setting("remote_hosts").value_or(""));
    }

    bool remote_connections_enabled() const {
        if (remote_session_) {
            return remote_enabled_cache_;
        }
        if (!session_store) {
            return false;
        }
        return session_store->app_setting("remote_connections_enabled")
                   .value_or("") == "1";
    }

    void toggle_remote_connections_enabled() {
        if (remote_session_ || !session_store) {
            return;
        }
        const bool next = !remote_connections_enabled();
        (void)session_store->set_app_setting(
            "remote_connections_enabled", next ? "1" : "0");
        status = next ? std::string("允许远程连接：开")
                      : std::string("允许远程连接：关");
        world_dirty_ = true;
        request_frame();
    }

    std::string host_input_text() const {
        if (!host_edit_) {
            return {};
        }
        return std::string(host_edit_->text());
    }

    // Settings "主机" tab: turns the typed target (IP, hostname or
    // user@host) into a configured host. A background ssh probe reads the
    // remote hostname / runtime dir so the list entry carries a proper
    // name (e.g. note) and remote socket; without ssh access the input
    // host part is used as the name.
    bool start_add_remote_host() {
        if (remote_session_) {
            status = "远程会话窗口不能修改主机列表";
            request_frame();
            return false;
        }
        if (!remote_connections_enabled()) {
            status = "允许远程连接已关闭：先打开“允许远程连接”";
            request_frame();
            return false;
        }
        if (host_probe_busy_.load()) {
            return false;
        }
        std::string input = host_input_text();
        while (!input.empty() &&
               (input.front() == ' ' || input.front() == '\t')) {
            input.erase(input.begin());
        }
        while (!input.empty() &&
               (input.back() == ' ' || input.back() == '\t')) {
            input.pop_back();
        }
        if (input.empty()) {
            status = "请输入目标 IP 或 user@host";
            request_frame();
            return false;
        }
        if (input.size() > 200) {
            status = "目标过长";
            request_frame();
            return false;
        }
        for (const char c : input) {
            const unsigned char u = static_cast<unsigned char>(c);
            const bool ok = std::isalnum(u) != 0 || c == '.' ||
                            c == '-' || c == '_' || c == '@' ||
                            c == ':';
            if (!ok) {
                status = "目标只允许 IP、主机名或 user@host";
                request_frame();
                return false;
            }
        }
        std::string ssh_target;
        std::string host_part;
        const std::size_t at = input.rfind('@');
        if (at != std::string::npos) {
            ssh_target = input;
            host_part = input.substr(at + 1);
        } else {
            bool ip_like =
                input.find(':') != std::string::npos;
            if (!ip_like) {
                ip_like = !input.empty();
                for (const char c : input) {
                    if (!std::isdigit(
                            static_cast<unsigned char>(c)) &&
                        c != '.') {
                        ip_like = false;
                        break;
                    }
                }
            }
            host_part = input;
            if (ip_like) {
                const std::string user = current_user_name();
                ssh_target = user.empty() ? input : user + "@" + input;
            } else {
                ssh_target = input;
            }
        }
        if (host_part.empty() || ssh_target.empty()) {
            status = "目标格式无效";
            request_frame();
            return false;
        }
        if (host_part.front() == '[' && host_part.back() == ']') {
            host_part = host_part.substr(1, host_part.size() - 2);
        }
        const std::string name_hint = sanitize_host_tag(host_part);
        if (host_probe_thread_.joinable()) {
            host_probe_thread_.join();
        }
        host_probe_busy_.store(true);
        host_probe_note_ = "正在探测 " + ssh_target + " …";
        status = host_probe_note_;
        request_frame();
        host_probe_thread_ = std::thread([this, ssh_target, name_hint]() {
            RemoteHostProbeOutcome outcome;
            std::string output;
            const std::string ssh_program =
                env_or("JING_REMOTE_SSH").empty()
                    ? std::string("ssh")
                    : env_or("JING_REMOTE_SSH");
            const std::string command =
                ssh_program +
                " -o BatchMode=yes -o ConnectTimeout=4 "
                "-o StrictHostKeyChecking=accept-new " +
                ssh_target +
                " 'hostname 2>/dev/null || uname -n; printf "
                "\"\\n\"; printf \"%s\" \"${XDG_RUNTIME_DIR:-}\"; "
                "printf \"\\n\"; id -u' 2>/dev/null";
            FILE *pipe = ::popen(command.c_str(), "r");
            int rc = -1;
            if (pipe != nullptr) {
                char buffer[512];
                while (output.size() < 4096 &&
                       std::fgets(buffer, sizeof(buffer), pipe) !=
                           nullptr) {
                    output += buffer;
                }
                rc = ::pclose(pipe);
            }
            std::vector<std::string> lines;
            {
                std::size_t start = 0;
                while (start <= output.size() && lines.size() < 4) {
                    const std::size_t newline = output.find('\n', start);
                    lines.push_back(output.substr(
                        start, newline == std::string::npos
                                   ? std::string::npos
                                   : newline - start));
                    if (newline == std::string::npos) {
                        break;
                    }
                    start = newline + 1;
                }
            }
            const auto trimmed = [](std::string text) {
                while (!text.empty() &&
                       (text.front() == ' ' || text.front() == '\t' ||
                        text.front() == '\r')) {
                    text.erase(text.begin());
                }
                while (!text.empty() &&
                       (text.back() == ' ' || text.back() == '\t' ||
                        text.back() == '\r')) {
                    text.pop_back();
                }
                return text;
            };
            std::string hostname =
                lines.size() > 0 ? trimmed(lines[0]) : std::string();
            const std::string runtime =
                lines.size() > 1 ? trimmed(lines[1]) : std::string();
            const std::string uid =
                lines.size() > 2 ? trimmed(lines[2]) : std::string();
            std::string name = name_hint;
            if (rc == 0 && !hostname.empty()) {
                const std::string cleaned =
                    sanitize_host_tag(hostname);
                if (!cleaned.empty() && cleaned != "local" &&
                    cleaned != "ad-hoc" && cleaned != "rpc-server") {
                    name = cleaned;
                }
            }
            std::string remote_socket;
            if (rc == 0 && !runtime.empty() && runtime.front() == '/') {
                remote_socket = runtime + "/libliui/unix.sock";
            } else if (rc == 0 && !uid.empty() &&
                       std::all_of(uid.begin(), uid.end(),
                                   [](unsigned char c) {
                                       return std::isdigit(c) != 0;
                                   })) {
                remote_socket =
                    "/run/user/" + uid + "/libliui/unix.sock";
            } else {
                remote_socket = "/run/user/1000/libliui/unix.sock";
            }
            outcome.host.name = name;
            outcome.host.ssh = ssh_target;
            outcome.host.socket = local_runtime_dir() + "/libliui/" +
                                  sanitize_host_tag(name) + ".sock";
            outcome.host.remote_socket = remote_socket;
            outcome.note =
                rc == 0
                    ? "已探测主机 " + name + " · 点击列表连接"
                    : "未能通过 ssh 探测远程主机（按 " + name +
                          " 加入列表）";
            {
                std::lock_guard lock(host_probe_mutex_);
                host_probe_outcome_ = std::move(outcome);
            }
            host_probe_busy_.store(false);
            wake_ui();
        });
        return true;
    }

    bool delete_remote_host(const std::string &name) {
        if (remote_session_ || !session_store || name.empty()) {
            return false;
        }
        if (host_delete_pending_ != name) {
            host_delete_pending_ = name;
            status = "再次点击确认删除主机: " + name;
            request_frame();
            return true;
        }
        auto hosts = configured_hosts();
        hosts.erase(
            std::remove_if(hosts.begin(), hosts.end(),
                           [&](const RemoteHostConfig &host) {
                               return host.name == name;
                           }),
            hosts.end());
        (void)session_store->set_app_setting(
            "remote_hosts", remote_hosts_to_json(hosts));
        host_delete_pending_.clear();
        status = "已删除主机 " + name;
        world_dirty_ = true;
        request_frame();
        return true;
    }

    // Opens another Jing window bound to `name` ("" = local machine).
    // Each host runs as its own process with its own instance lock, so the
    // local window keeps the local channel while a remote window serves
    // the selected host; its title bar shows the host name.
    bool open_host_window(const std::string &name) {
        if (name == active_host_name_) {
            status = name.empty() ? std::string("当前窗口已连接本机")
                                  : "当前窗口已连接主机 " + name;
            request_frame();
            return true;
        }
        if (!name.empty()) {
            if (!remote_connections_enabled()) {
                status =
                    "允许远程连接已关闭：先在设置 → 主机打开“允许远程连接”";
                request_frame();
                return false;
            }
            const auto hosts = configured_hosts();
            const bool known = std::any_of(
                hosts.begin(), hosts.end(),
                [&](const RemoteHostConfig &host) {
                    return host.name == name;
                });
            if (!known) {
                status = "未知主机：" + name;
                request_frame();
                return false;
            }
        }
        if (host_window_running(session_root(), name)) {
            status = name.empty()
                         ? std::string("本机窗口已在运行")
                         : "主机 " + name + " 的窗口已在运行";
            request_frame();
            return true;
        }
        std::string error;
        if (!spawn_host_window(name, error)) {
            status = "打开窗口失败：" + error;
            request_frame();
            return false;
        }
        status = name.empty() ? std::string("已打开本机窗口")
                              : "已打开主机 " + name + " 的窗口";
        request_frame();
        return true;
    }

    void notify_account_changed() {
        wake_ui();
    }

    void notify_window_resized(std::uint32_t width,
                               std::uint32_t height) {
        if (width > 0 && height > 0) {
            window_width = static_cast<float>(width);
            window_height = static_cast<float>(height);
        }
        if (input_focused_) {
            set_input_focus(true);
        } else {
            request_frame();
        }
    }

    void notify_window_focus(bool focused) {
        window_active_.store(focused && !window_minimized_.load());
        if (focused) {
            const bool was_minimized = window_minimized_.exchange(false);
            agent_hidden_window_.store(false);
            if (was_minimized) {
                update_tray_menu();
            }
        }
        request_frame();
    }

    void notify_window_state(
        const libliui::core::WindowState &state) {
        notify_window_resized(state.width, state.height);
        window_active_.store(state.activated &&
                             !window_minimized_.load());
        if (state.activated) {
            const bool was_minimized = window_minimized_.exchange(false);
            agent_hidden_window_.store(false);
            if (was_minimized) {
                update_tray_menu();
            }
        }
        request_frame();
    }

    void set_input_text(std::string text) {
        input_clear_state();
        if (input_edit_) {
            (void)input_edit_->set_text(text);
        }
        request_frame();
    }

    std::string_view input_text() const {
        return input_edit_ ? input_edit_->text() : std::string_view{};
    }

    void input_clear_state() {
        if (input_edit_) {
            (void)input_edit_->set_text(std::string_view{});
        }
        input_scroll_line_ = 0;
        input_scroll_x_ = 0.0f;
        input_dragging_ = false;
    }

    void reset_appearance_caches() {
        // Scale changes keep these logical layout caches; core glyph/icon/path
        // mask caches re-rasterize by physical size. A different theme can
        // change style metrics, so drop theme-dependent app caches and the
        // borrowed-theme hit tester.
        conversation_view_cache_.clear();
        system_view_cache_.clear();
        trajectory_view_cache_.clear();
        hit_tester_.reset();
    }

    std::string_view search_text() const {
        return search_edit_ ? search_edit_->text() : std::string_view{};
    }

    bool search_has_selection() const {
        return search_edit_ && search_edit_->has_selection();
    }

    std::pair<std::size_t, std::size_t> search_selection() const {
        if (!search_edit_) {
            return {0, 0};
        }
        return std::minmax(search_edit_->anchor(),
                           search_edit_->cursor());
    }

    void search_set_cursor(std::size_t target, bool extend) {
        if (!search_edit_) {
            return;
        }
        target = std::min(target, search_edit_->text().size());
        (void)search_edit_->set_selection(
            extend ? search_edit_->anchor() : target, target);
    }

    void search_insert_text(std::string_view text) {
        if (!search_edit_ || text.empty()) {
            return;
        }
        (void)search_edit_->insert_text(text);
        search_refresh();
    }

    bool search_active() const {
        return !trim_copy(search_text()).empty();
    }

    std::string session_title_for(std::string_view id) const {
        if (session_store) {
            const auto sessions = session_store->sessions_snapshot();
            for (const jing::SessionSummary &summary :
                 *sessions) {
                if (summary.id == id) {
                    return summary.title.empty() ? "新对话"
                                                 : summary.title;
                }
            }
        }
        return std::string(id);
    }

    void search_refresh() {
        search_hits_.clear();
        if (!session_store) {
            request_frame();
            return;
        }
        const std::string query = trim_copy(search_text());
        if (query.empty()) {
            request_frame();
            return;
        }
        std::optional<std::string_view> scope;
        if (search_current_only_ && session_store->has_current()) {
            scope = session_store->current_id();
        }
        search_hits_ = session_store->search(query, scope, 50);
        if (search_active()) {
            sidebar_scroll_ = 0.0f;
            sidebar_scroll_target_ = 0.0f;
        }
        request_frame();
    }

    [[nodiscard]] bool input_has_selection() const {
        return input_edit_ && input_edit_->has_selection();
    }

    [[nodiscard]] std::pair<std::size_t, std::size_t>
    input_selection() const {
        if (!input_edit_) {
            return {0, 0};
        }
        return std::minmax(input_edit_->anchor(), input_edit_->cursor());
    }

    void input_undo() {
        if (input_edit_) {
            (void)input_edit_->undo();
        }
    }

    void input_redo() {
        if (input_edit_) {
            (void)input_edit_->redo();
        }
    }

    void input_set_cursor(std::size_t position, bool extend) {
        if (!input_edit_) {
            return;
        }
        position = std::min(position, input_edit_->text().size());
        (void)input_edit_->set_selection(
            extend ? input_edit_->anchor() : position, position);
    }

    void input_insert_text(std::string_view text) {
        if (!input_edit_) {
            return;
        }
        (void)input_edit_->insert_text(text);
    }

    void input_insert_key_text(std::string_view text) {
        if (!input_edit_) {
            return;
        }
        (void)input_edit_->insert_key_text(text);
    }

    void input_discard_key_fallback(std::string_view composition) {
        if (input_edit_) {
            (void)input_edit_->discard_key_fallback(composition);
        }
    }

    bool input_erase_selection() {
        if (!input_edit_) {
            return false;
        }
        const auto erased = input_edit_->erase_selection();
        return erased && *erased;
    }

    void input_delete_backward() {
        if (input_edit_) {
            (void)input_edit_->delete_backward();
        }
    }

    void input_delete_forward() {
        if (input_edit_) {
            (void)input_edit_->delete_forward();
        }
    }

    void input_select_all() {
        if (input_edit_) {
            (void)input_edit_->select_all();
        }
    }

    libliui::ui::TextLayout *input_text_layout() const {
        if (theme_ == nullptr) {
            return nullptr;
        }
        if (!input_text_layout_engine_ ||
            input_text_layout_theme_ != theme_) {
            input_text_layout_engine_.reset();
            input_text_layout_theme_ = nullptr;
            auto created = libliui::ui::TextLayout::create(*theme_);
            if (!created) {
                return nullptr;
            }
            input_text_layout_engine_.emplace(std::move(*created));
            input_text_layout_theme_ = theme_;
        }
        return &*input_text_layout_engine_;
    }

    float input_layout_width() const {
        return std::max(1.0f, input_field_rect().width - 28.0f);
    }

    std::pair<std::size_t, std::size_t>
    input_line_bounds(std::size_t offset) {
        auto *layout = input_text_layout();
        if (!layout || !input_edit_) {
            return {offset, offset};
        }
        offset = std::min(offset, input_text().size());
        if (input_edit_->cursor() != offset) {
            (void)input_edit_->set_selection(offset, offset);
        }
        const float width = input_layout_width();
        const auto caret =
            layout->caret_rect(*input_edit_, TextRole::label, width);
        if (!caret) {
            return {offset, offset};
        }
        const auto metrics =
            layout->measure(*input_edit_, TextRole::label, width);
        const float end_x =
            std::max(width, metrics ? metrics->width : 0.0f) + 1.0f;
        const float y = caret->y + caret->height * 0.5f;
        const auto start_position = layout->position_at(
            *input_edit_, TextRole::label, width, 0.0f, y);
        const auto end_position = layout->position_at(
            *input_edit_, TextRole::label, width, end_x, y);
        const std::size_t start =
            start_position && start_position->hit
                ? start_position->byte_offset
                : offset;
        const std::size_t end =
            end_position && end_position->hit
                ? end_position->byte_offset
                : offset;
        return {std::min(start, end), std::max(start, end)};
    }

    std::size_t input_offset_from_point(float x, float y) const {
        auto *layout = input_text_layout();
        if (!layout || !input_edit_ || input_text().empty()) {
            return 0;
        }
        const float width = input_layout_width();
        const auto metrics =
            layout->measure(*input_edit_, TextRole::label, width);
        if (!metrics) {
            return 0;
        }
        const Rect field = input_field_rect();
        const float top = field.y + 10.0f;
        const float line_height =
            input_line_height_ > 0.0f ? input_line_height_ : 22.0f;
        float local_x = x - (field.x + 14.0f) + input_scroll_x_;
        float local_y = y - top +
                        static_cast<float>(input_scroll_line_) *
                            line_height;
        const float content_width =
            std::max(width, metrics->width);
        local_x = std::clamp(local_x, 0.0f,
                             std::max(0.0f, content_width - 0.01f));
        local_y = std::clamp(
            local_y, 0.0f,
            std::max(0.0f, metrics->height - 0.01f));
        const auto position = layout->position_at(
            *input_edit_, TextRole::label, width, local_x, local_y);
        if (position && position->hit) {
            return position->byte_offset;
        }
        return local_y > 0.0f ? input_text().size() : 0;
    }

    void input_move_vertical(int delta, bool extend) {
        auto *layout = input_text_layout();
        if (!layout || !input_edit_) {
            return;
        }
        const float width = input_layout_width();
        const auto caret =
            layout->caret_rect(*input_edit_, TextRole::label, width);
        if (!caret) {
            return;
        }
        const float line_height =
            input_line_height_ > 0.0f ? input_line_height_ : caret->height;
        const float y = caret->y +
                        (delta < 0 ? -line_height : line_height) +
                        caret->height * 0.5f;
        const auto position = layout->position_at(
            *input_edit_, TextRole::label, width, caret->x, y);
        if (position && position->hit) {
            input_set_cursor(position->byte_offset, extend);
        } else if (delta < 0) {
            input_set_cursor(0, extend);
        } else {
            input_set_cursor(input_text().size(), extend);
        }
    }

    void input_delete_word_backward() {
        if (input_edit_) {
            (void)input_edit_->delete_backward(true);
        }
    }

    void input_delete_word_forward() {
        if (input_edit_) {
            (void)input_edit_->delete_forward(true);
        }
    }

    void input_select_word_at(std::size_t offset) {
        if (input_edit_) {
            (void)input_edit_->select_word(offset);
        }
    }

    void input_select_line_at(std::size_t offset) {
        if (!input_edit_) {
            return;
        }
        const auto [start, end] = input_line_bounds(offset);
        (void)input_edit_->set_selection(start, end);
    }

    std::size_t background_task_row_count() const {
        return std::min<std::size_t>(background_turns_.size(), 3);
    }

    float background_tasks_strip_height() const {
        const std::size_t rows = background_task_row_count();
        return rows == 0
                   ? 0.0f
                   : 30.0f * static_cast<float>(rows) + 4.0f;
    }

    Rect background_tasks_strip_rect() const {
        const float height = background_tasks_strip_height();
        if (height <= 0.0f) {
            return {};
        }
        const Rect base = conversation_rect();
        return Rect{base.x, base.y + base.height - height, base.width,
                    height};
    }

    Rect background_task_row_rect(std::size_t index) const {
        const Rect strip = background_tasks_strip_rect();
        return Rect{strip.x,
                    strip.y + 30.0f * static_cast<float>(index),
                    strip.width, 28.0f};
    }

    bool activate_background_task_row(float x, float y) {
        const std::size_t rows = background_task_row_count();
        for (std::size_t index = 0; index < rows; ++index) {
            if (contains(background_task_row_rect(index), x, y)) {
                const std::string id =
                    background_turns_[index]->session_id;
                (void)open_conversation(id);
                return true;
            }
        }
        return false;
    }

    void draw_background_tasks_strip(libliui::ui::Canvas &canvas) {
        const std::size_t rows = background_task_row_count();
        if (rows == 0) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        for (std::size_t index = 0; index < rows; ++index) {
            const BackgroundTurn &turn = *background_turns_[index];
            const Rect row = background_task_row_rect(index);
            (void)canvas.fill(row, 8.0f, ThemeColor::fill);
            (void)canvas.stroke(row, 8.0f, 1.0f, ThemeColor::line);
            (void)canvas.fill(
                Rect{row.x + 10.0f, row.y + 10.0f, 8.0f, 8.0f},
                4.0f, ThemeColor::accent);
            const std::int64_t elapsed =
                std::chrono::duration_cast<std::chrono::seconds>(
                    now - turn.started_at)
                    .count();
            const std::string title =
                turn.title.empty() ? session_title_for(turn.session_id)
                                   : turn.title;
            std::string label = "后台 · " + title + " · " +
                                std::to_string(std::max<std::int64_t>(
                                    0, elapsed)) +
                                "s";
            if (!turn.activity.empty()) {
                label += " · " + turn.activity;
            }
            if (index + 1 == rows &&
                background_turns_.size() > rows) {
                label += " · 另有 " +
                         std::to_string(background_turns_.size() -
                                        rows) +
                         " 个";
            }
            (void)canvas.draw_text(
                row.x + 26.0f, row.y + 19.0f,
                ellipsize_utf8(label, 56), TextRole::label,
                ThemeColor::text);
            (void)canvas.draw_text(
                row.x + row.width - 68.0f, row.y + 19.0f, "切回",
                TextRole::caption, ThemeColor::accent);
        }
    }

    Rect conversation_viewport_rect() const {
        Rect viewport = conversation_rect();
        if (goal_) {
            const float reserved = goal_strip_height + 8.0f;
            viewport.y += reserved;
            viewport.height =
                std::max(80.0f, viewport.height - reserved);
        }
        const float background_height = background_tasks_strip_height();
        if (background_height > 0.0f) {
            viewport.height = std::max(
                80.0f,
                viewport.height - background_height - 8.0f);
        }
        return viewport;
    }

    Rect goal_strip_rect() const {
        if (!goal_) {
            return {};
        }
        const Rect base = conversation_rect();
        return Rect{base.x, base.y, base.width, goal_strip_height};
    }

    Rect goal_toggle_rect() const {
        if (!goal_) {
            return {};
        }
        const Rect strip = goal_strip_rect();
        return Rect{strip.x + strip.width - 148.0f,
                    strip.y + 13.0f, 66.0f, 26.0f};
    }

    Rect goal_clear_rect() const {
        if (!goal_) {
            return {};
        }
        const Rect strip = goal_strip_rect();
        return Rect{strip.x + strip.width - 76.0f,
                    strip.y + 13.0f, 64.0f, 26.0f};
    }

    float conversation_max_scroll() const {
        return std::max(
            0.0f, conversation_view_cache_.last_content_height -
                      conversation_viewport_rect().height);
    }

    float system_max_scroll() const {
        return std::max(
            0.0f, system_view_cache_.last_content_height -
                      system_rect().height);
    }

    float trajectory_max_scroll() const {
        return std::max(
            0.0f, trajectory_view_cache_.last_content_height -
                      conversation_viewport_rect().height);
    }

    float sidebar_max_scroll() const {
        if (search_active()) {
            const float content =
                static_cast<float>(search_hits_.size()) *
                search_result_height;
            return std::max(
                0.0f, content -
                          sidebar_session_viewport().height + 8.0f);
        }
        if (!session_store) {
            return 0.0f;
        }
        const auto sessions = session_store->sessions_snapshot();
        const auto &items = cached_sidebar_session_items(sessions);
        float content = 0.0f;
        for (const SidebarSessionItem &item : items) {
            content += item.height;
        }
        return std::max(
            0.0f, content - sidebar_session_viewport().height + 8.0f);
    }

    const std::vector<SidebarSessionItem> &
    cached_sidebar_session_items(
        const std::shared_ptr<
            const std::vector<jing::SessionSummary>> &sessions) const {
        static const std::vector<SidebarSessionItem> empty;
        if (!sessions) {
            return empty;
        }
        if (sidebar_items_sessions_ != sessions) {
            sidebar_items_sessions_ = sessions;
            sidebar_items_cache_ =
                sidebar_session_items(*sessions);
        }
        return sidebar_items_cache_;
    }

    double animation_time_seconds() const {
        if (world_ != nullptr) {
            return libliui_agency_world_time(world_) / 1000.0;
        }
        return std::chrono::duration<double>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    void settle_scroll_animation() {
        conversation_scroll_target_ = conversation_scroll_;
        system_scroll_target_ = system_scroll_;
        sidebar_scroll_target_ = sidebar_scroll_;
        trajectory_scroll_target_ = trajectory_scroll_;
        scroll_animation_active_.store(false);
    }

    void start_scroll_animation() {
        if (scroll_animation_active_.load()) {
            return;
        }
        if (scroll_pump_.joinable()) {
            scroll_pump_.join();
        }
        if (application == nullptr) {
            return;
        }
        scroll_animation_active_.store(true);
        scroll_animation_last_seconds_ = animation_time_seconds();
        scroll_pump_ = std::jthread(
            [this](std::stop_token stop) {
                while (!stop.stop_requested() &&
                       !shutting_down_.load()) {
                    if (!scroll_animation_active_.load()) {
                        break;
                    }
                    (void)application->post(&App::scroll_tick_task,
                                            this);
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(16));
                }
            });
    }

    static void LIBLIUI_CALL scroll_tick_task(void *userdata) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || app->shutting_down_.load()) {
            return;
        }
        if (app->advance_scroll_animation()) {
            app->request_frame();
        }
    }

    bool advance_scroll_animation() {
        if (!scroll_animation_active_.load()) {
            return false;
        }
        conversation_scroll_target_ =
            std::clamp(conversation_scroll_target_, 0.0f,
                       conversation_max_scroll());
        system_scroll_target_ =
            std::clamp(system_scroll_target_, 0.0f,
                       system_max_scroll());
        sidebar_scroll_target_ =
            std::clamp(sidebar_scroll_target_, 0.0f,
                       sidebar_max_scroll());
        trajectory_scroll_target_ =
            std::clamp(trajectory_scroll_target_, 0.0f,
                       trajectory_max_scroll());
        conversation_scroll_ =
            std::clamp(conversation_scroll_, 0.0f,
                       conversation_max_scroll());
        system_scroll_ =
            std::clamp(system_scroll_, 0.0f, system_max_scroll());
        sidebar_scroll_ =
            std::clamp(sidebar_scroll_, 0.0f, sidebar_max_scroll());
        trajectory_scroll_ =
            std::clamp(trajectory_scroll_, 0.0f,
                       trajectory_max_scroll());
        const double now = animation_time_seconds();
        const double elapsed = now - scroll_animation_last_seconds_;
        const float dt =
            static_cast<float>(std::clamp(elapsed, 0.0, 0.05));
        scroll_animation_last_seconds_ = now;
        if (dt <= 0.0f) {
            return false;
        }
        const float factor = 1.0f - std::exp(-dt * 18.0f);
        const auto approach = [&](float &current, float target,
                                  float epsilon) {
            if (std::abs(target - current) <= epsilon) {
                current = target;
                return;
            }
            current += (target - current) * factor;
        };
        approach(conversation_scroll_, conversation_scroll_target_,
                 0.35f);
        approach(system_scroll_, system_scroll_target_, 0.35f);
        approach(sidebar_scroll_, sidebar_scroll_target_, 0.35f);
        approach(trajectory_scroll_, trajectory_scroll_target_,
                 0.35f);
        const bool settled =
            std::abs(conversation_scroll_ -
                     conversation_scroll_target_) <= 0.35f &&
            std::abs(system_scroll_ - system_scroll_target_) <= 0.35f &&
            std::abs(sidebar_scroll_ - sidebar_scroll_target_) <= 0.35f &&
            std::abs(trajectory_scroll_ -
                     trajectory_scroll_target_) <= 0.35f;
        if (settled) {
            conversation_scroll_ = conversation_scroll_target_;
            system_scroll_ = system_scroll_target_;
            sidebar_scroll_ = sidebar_scroll_target_;
            trajectory_scroll_ = trajectory_scroll_target_;
            scroll_animation_active_.store(false);
        }
        return true;
    }

    bool begin_content_pan(float x, float y) {
        if (contains(conversation_viewport_rect(), x, y) &&
            ((center_tab_ == CenterTab::trajectory &&
              trajectory_max_scroll() > 0.0f) ||
             (center_tab_ == CenterTab::chat &&
              conversation_max_scroll() > 0.0f))) {
            content_pan_target_ =
                center_tab_ == CenterTab::trajectory
                    ? ContentPanTarget::trajectory
                    : ContentPanTarget::conversation;
            content_pan_last_y_ = y;
            if (window != nullptr) {
                (void)window->set_cursor(
                    libliui::core::Cursor::grabbing);
            }
            return true;
        }
        if (contains(system_rect(), x, y) &&
            system_max_scroll() > 0.0f) {
            content_pan_target_ = ContentPanTarget::system;
            content_pan_last_y_ = y;
            if (window != nullptr) {
                (void)window->set_cursor(
                    libliui::core::Cursor::grabbing);
            }
            return true;
        }
        return false;
    }

    void update_content_pan(float y) {
        if (content_pan_target_ == ContentPanTarget::none) {
            return;
        }
        const float delta = content_pan_last_y_ - y;
        content_pan_last_y_ = y;
        if (content_pan_target_ == ContentPanTarget::trajectory) {
            trajectory_scroll_ = std::clamp(
                trajectory_scroll_ + delta, 0.0f,
                trajectory_max_scroll());
            trajectory_scroll_target_ = trajectory_scroll_;
            trajectory_scroll_to_bottom_ = false;
        } else if (content_pan_target_ ==
                   ContentPanTarget::conversation) {
            conversation_scroll_ = std::clamp(
                conversation_scroll_ + delta, 0.0f,
                conversation_max_scroll());
            conversation_scroll_target_ = conversation_scroll_;
            conversation_scroll_to_bottom_ = false;
            conversation_follow_live_ = false;
        } else if (content_pan_target_ ==
                   ContentPanTarget::system) {
            system_scroll_ = std::clamp(
                system_scroll_ + delta, 0.0f,
                system_max_scroll());
            system_scroll_target_ = system_scroll_;
            system_scroll_to_bottom_ = false;
        }
        request_frame();
    }

    void end_content_pan() {
        content_pan_target_ = ContentPanTarget::none;
        if (window != nullptr) {
            (void)window->set_cursor(
                libliui::core::Cursor::arrow);
        }
    }

    bool begin_scroll_drag(float x, float y) {
        const auto attempt = [&](Rect viewport, float content_height,
                                 float &scroll, bool &scroll_to_bottom,
                                 ScrollDragTarget target) -> bool {
            if (content_height <= viewport.height) {
                return false;
            }
            const ScrollDragGeometry geometry =
                vertical_scroll_drag_geometry(viewport, content_height,
                                              scroll);
            const auto hit = libliui::ui::hit_scrollbar(
                geometry.scrollbar, geometry.track, x, y);
            if (!hit || hit->part == ScrollbarPart::none) {
                return false;
            }
            scroll_drag_grab_ = hit->grab;
            if (hit->part == ScrollbarPart::track) {
                scroll = hit->value * geometry.max_scroll;
            }
            scroll_drag_target_ = target;
            if (target == ScrollDragTarget::conversation) {
                conversation_scroll_target_ = conversation_scroll_;
                conversation_follow_live_ =
                    conversation_scroll_target_ >=
                    conversation_max_scroll() - 1.0f;
            } else if (target == ScrollDragTarget::system) {
                system_scroll_target_ = system_scroll_;
            } else if (target == ScrollDragTarget::trajectory) {
                trajectory_scroll_target_ = trajectory_scroll_;
            }
            scroll_to_bottom = false;
            request_frame();
            return true;
        };
        if (center_tab_ == CenterTab::trajectory) {
            if (attempt(conversation_viewport_rect(),
                        trajectory_view_cache_.last_content_height,
                        trajectory_scroll_,
                        trajectory_scroll_to_bottom_,
                        ScrollDragTarget::trajectory)) {
                return true;
            }
        } else {
            if (attempt(conversation_viewport_rect(),
                        conversation_view_cache_.last_content_height,
                        conversation_scroll_,
                        conversation_scroll_to_bottom_,
                        ScrollDragTarget::conversation)) {
                return true;
            }
        }
        return attempt(system_rect(),
                       system_view_cache_.last_content_height,
                       system_scroll_, system_scroll_to_bottom_,
                       ScrollDragTarget::system);
    }

    void update_scroll_drag(float y) {
        Rect viewport;
        float content_height = 0.0f;
        float *scroll = nullptr;
        bool *scroll_to_bottom = nullptr;
        if (scroll_drag_target_ == ScrollDragTarget::conversation) {
            viewport = conversation_viewport_rect();
            content_height =
                conversation_view_cache_.last_content_height;
            scroll = &conversation_scroll_;
            scroll_to_bottom = &conversation_scroll_to_bottom_;
        } else if (scroll_drag_target_ ==
                   ScrollDragTarget::trajectory) {
            viewport = conversation_viewport_rect();
            content_height =
                trajectory_view_cache_.last_content_height;
            scroll = &trajectory_scroll_;
            scroll_to_bottom = &trajectory_scroll_to_bottom_;
        } else if (scroll_drag_target_ == ScrollDragTarget::system) {
            viewport = system_rect();
            content_height = system_view_cache_.last_content_height;
            scroll = &system_scroll_;
            scroll_to_bottom = &system_scroll_to_bottom_;
        } else {
            return;
        }
        if (scroll == nullptr || content_height <= viewport.height) {
            scroll_drag_target_ = ScrollDragTarget::none;
            return;
        }
        const ScrollDragGeometry geometry =
            vertical_scroll_drag_geometry(viewport, content_height,
                                          *scroll);
        const auto value = libliui::ui::scrollbar_drag_value(
            geometry.scrollbar, geometry.track, scroll_drag_grab_,
            geometry.track.x, y);
        if (!value) {
            return;
        }
        *scroll = *value * geometry.max_scroll;
        if (scroll_drag_target_ == ScrollDragTarget::conversation) {
            conversation_scroll_target_ = conversation_scroll_;
            conversation_follow_live_ =
                conversation_scroll_target_ >=
                conversation_max_scroll() - 1.0f;
        } else if (scroll_drag_target_ ==
                   ScrollDragTarget::system) {
            system_scroll_target_ = system_scroll_;
        } else if (scroll_drag_target_ ==
                   ScrollDragTarget::trajectory) {
            trajectory_scroll_target_ = trajectory_scroll_;
        }
        *scroll_to_bottom = false;
        request_frame();
    }

    void focus_composer() {
        set_input_focus(true);
    }

    bool submit_wish(std::string_view text) {
        if (!agent) {
            return false;
        }
        std::string wish = trim_copy(text);
        if (wish.empty()) {
            return false;
        }
        set_input_text(std::move(wish));
        send_wish();
        return true;
    }

    bool new_conversation() {
        if (!session_store || !agent_factory) {
            status = "会话存储不可用";
            request_frame();
            return false;
        }
        if (remote_session_mode()) {
            if (remote_link_closed_) {
                status = "远端会话连接已断开";
                request_frame();
                return false;
            }
            if (busy_) {
                status = "远端回合运行中，完成后再新建会话";
                request_frame();
                return false;
            }
            auto reply =
                remote_link_->request(rpcmsg::make_command(rpcmsg::kCmdSessionNew), 15000);
            if (!reply || !reply->value("ok", false)) {
                status = "远端无法新建会话";
                request_frame();
                return false;
            }
            const std::string next =
                json_string_field((*reply)["data"], "id");
            if (next.empty()) {
                status = "远端未返回会话 id";
                request_frame();
                return false;
            }
            const std::int64_t now =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch())
                    .count();
            (void)session_store->import_session(next, "新对话", "",
                                                false, now, now);
            if (!session_store->switch_to(next)) {
                status = "无法切换到新会话";
                request_frame();
                return false;
            }
            if (agent_tag) {
                agent_tag->id = session_store->current_id();
            }
            clear_published_messages();
            input_clear_state();
            model_menu_open_ = false;
            permission_menu_open_ = false;
            conversation_scroll_ = 0.0f;
            conversation_scroll_to_bottom_ = true;
            system_scroll_ = 0.0f;
            sidebar_scroll_ = 0.0f;
            trajectory_scroll_ = 0.0f;
            settle_scroll_animation();
            conversation_follow_live_ = false;
            context_usage_valid_ = false;
            context_tokens_ = 0;
            context_window_tokens_ = 0;
            status = "新对话（" + remote_host_ + "）";
            set_input_focus(true);
            request_frame();
            return true;
        }
        bool detached = false;
        if (busy_ && worker_.joinable()) {
            if (!detach_current_turn()) {
                status = "当前任务运行中，无法新建会话";
                request_frame();
                return false;
            }
            detached = true;
            status = "原会话在后台继续";
        }
        if (!detached && session_store->has_current() &&
            session_store->newest_entry_id() == 0 &&
            session_store->current_title() == "新对话") {
            input_clear_state();
            conversation_scroll_ = 0.0f;
            conversation_scroll_to_bottom_ = true;
            system_scroll_ = 0.0f;
            trajectory_scroll_ = 0.0f;
            trajectory_scroll_to_bottom_ = false;
            settle_scroll_animation();
            context_usage_valid_ = false;
            context_tokens_ = 0;
            context_window_tokens_ = 0;
            status = "新对话";
            set_input_focus(true);
            return true;
        }
        if (!detached && worker_.joinable()) {
            worker_.join();
        }
        if (detached && account_thread_.joinable()) {
            account_thread_.request_stop();
            account_thread_.join();
        }
        if (!detached) {
            persist_agent_history();
        }
        clear_published_messages();
        if (!session_store->create_new()) {
            if (detached) {
                (void)reattach_background_turn(
                    session_store->current_id());
            }
            status = "无法创建新会话";
            request_frame();
            return false;
        }
        if (detached || !agent) {
            (void)create_foreground_agent();
        } else if (agent_tag) {
            agent_tag->id = session_store->current_id();
        }
        (void)agent->set_history(nlohmann::json::array());
        apply_session_settings();
        model_menu_open_ = false;
        permission_menu_open_ = false;
        input_clear_state();
        approval_command_.reset();
        conversation_scroll_ = 0.0f;
        conversation_scroll_to_bottom_ = true;
        system_scroll_ = 0.0f;
        sidebar_scroll_ = 0.0f;
        trajectory_scroll_ = 0.0f;
        trajectory_scroll_to_bottom_ = false;
        settle_scroll_animation();
        conversation_follow_live_ = false;
        context_usage_valid_ = false;
        context_tokens_ = 0;
        context_window_tokens_ = 0;
        status = "新对话";
        set_input_focus(true);
        return true;
    }

    bool fork_conversation() {
        if (busy_ || !session_store || !agent) {
            status = busy_ ? "当前任务运行中，完成后再创建分支"
                           : "会话存储不可用";
            request_frame();
            return false;
        }
        if (session_store->newest_entry_id() == 0) {
            status = "当前会话还没有内容可分支";
            request_frame();
            return false;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        persist_agent_history();
        clear_published_messages();
        if (!session_store->fork_current()) {
            status = "无法创建会话分支";
            request_frame();
            return false;
        }
        (void)agent->set_history(session_store->agent_history());
        apply_session_settings();
        model_menu_open_ = false;
        permission_menu_open_ = false;
        input_clear_state();
        approval_command_.reset();
        conversation_scroll_ = 0.0f;
        conversation_scroll_to_bottom_ = true;
        system_scroll_ = 0.0f;
        sidebar_scroll_ = 0.0f;
        trajectory_scroll_ = 0.0f;
        trajectory_scroll_to_bottom_ = false;
        settle_scroll_animation();
        conversation_follow_live_ = false;
        context_usage_valid_ = false;
        context_tokens_ = 0;
        context_window_tokens_ = 0;
        status = "已创建分支";
        set_input_focus(true);
        return true;
    }

    bool fork_conversation_from_entry(std::uint64_t entry_seq,
                                      std::string &prefill) {
        if (busy_ || !session_store || !agent) {
            status = busy_ ? "当前任务运行中，完成后再创建分支"
                           : "会话存储不可用";
            request_frame();
            return false;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        persist_agent_history();
        clear_published_messages();
        std::string selected_text;
        if (!session_store->fork_from_entry(entry_seq, selected_text)) {
            status = "这条消息没有可用的分支快照";
            request_frame();
            return false;
        }
        (void)agent->set_history(session_store->agent_history());
        apply_session_settings();
        model_menu_open_ = false;
        permission_menu_open_ = false;
        input_clear_state();
        approval_command_.reset();
        conversation_scroll_ = 0.0f;
        conversation_scroll_to_bottom_ = true;
        system_scroll_ = 0.0f;
        sidebar_scroll_ = 0.0f;
        trajectory_scroll_ = 0.0f;
        trajectory_scroll_to_bottom_ = false;
        settle_scroll_animation();
        conversation_follow_live_ = false;
        context_usage_valid_ = false;
        context_tokens_ = 0;
        context_window_tokens_ = 0;
        turn_cancelled_ = false;
        set_input_text(std::move(selected_text));
        set_input_focus(true);
        prefill = std::string(input_text());
        status = "已从消息创建分支；可编辑后发送";
        request_frame();
        return true;
    }

    // In-place edit/resend: truncate the current session at this user
    // message, restore the Agent checkpoint, and put the message back in the
    // input box for editing before sending again.
    bool begin_edit_resend(std::uint64_t entry_seq) {
        if (busy_ || !session_store || !agent) {
            status = busy_ ? "当前任务运行中，完成后再编辑重发"
                           : "会话存储不可用";
            request_frame();
            return false;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        std::string prefill;
        if (!session_store->truncate_from_entry(entry_seq, prefill)) {
            status = "这条消息无法编辑重发";
            request_frame();
            return false;
        }
        clear_published_messages();
        (void)agent->set_history(session_store->agent_history());
        apply_session_settings();
        model_menu_open_ = false;
        permission_menu_open_ = false;
        input_clear_state();
        approval_command_.reset();
        conversation_scroll_ = 0.0f;
        conversation_scroll_to_bottom_ = true;
        system_scroll_ = 0.0f;
        sidebar_scroll_ = 0.0f;
        trajectory_scroll_ = 0.0f;
        trajectory_scroll_to_bottom_ = false;
        settle_scroll_animation();
        conversation_follow_live_ = false;
        context_usage_valid_ = false;
        context_tokens_ = 0;
        context_window_tokens_ = 0;
        turn_cancelled_ = false;
        clear_live_stream_state();
        turn_process_log_.clear();
        turn_process_labels_.clear();
        set_input_text(std::move(prefill));
        set_input_focus(true);
        status = "已撤回这条消息，编辑后重新发送";
        request_frame();
        return true;
    }

    // Exports one entry as a Markdown file under <state>/exports/.
    bool export_entry_by_id(std::uint64_t entry_id) {
        if (!session_store || entry_id == 0) {
            return false;
        }
        const auto entries = session_store->entries_snapshot();
        if (!entries) {
            return false;
        }
        const Entry *found = nullptr;
        for (const Entry &entry : *entries) {
            if (entry.id == entry_id) {
                found = &entry;
                break;
            }
        }
        if (found == nullptr) {
            return false;
        }
        std::string body;
        if (!found->artifact_id.empty()) {
            const auto read = session_store->read_artifact(
                found->artifact_id, 0, 16u * 1024u * 1024u);
            if (read) {
                body = *read;
            }
        }
        if (body.empty()) {
            body = strip_artifact_preview(found->text, found->artifact_id);
        }
        if (body.empty()) {
            status = "这条消息没有可导出的文本";
            request_frame();
            return false;
        }
        std::string content = "# " + found->title + "\n\n";
        if (found->timestamp > 0) {
            content += "时间: ";
            content += entry_time_label(found->timestamp);
            content += "\n\n";
        }
        if (found->kind == Entry::Kind::tool) {
            content += "```\n";
            content += body;
            content += "\n```\n";
        } else {
            content += body;
            if (content.empty() || content.back() != '\n') {
                content.push_back('\n');
            }
        }
        const std::filesystem::path directory =
            session_store->root() / "exports";
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error) {
            status = "不能创建导出目录: " + error.message();
            request_frame();
            return false;
        }
        const std::filesystem::path path =
            directory /
            (session_store->current_id() + "-entry-" +
             std::to_string(entry_id) + ".md");
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream) {
            status = "写入单条导出文件失败";
            request_frame();
            return false;
        }
        stream.write(content.data(),
                     static_cast<std::streamsize>(content.size()));
        if (!stream.good()) {
            status = "写入单条导出文件失败";
            request_frame();
            return false;
        }
        status = "已导出此条: " + path.string();
        request_frame();
        return true;
    }

    bool export_context_entry() {
        return export_entry_by_id(text_context_menu_entry_id_);
    }

    void open_rename_session_dialog(const std::string &id) {
        if (!session_store || id.empty()) {
            return;
        }
        rename_session_id_ = id;
        rename_session_dialog_open_ = true;
        session_context_menu_open_ = false;
        if (rename_edit_) {
            const std::string title = session_title_for(id);
            (void)rename_edit_->set_text(
                title == "新对话" ? std::string() : title);
            (void)rename_edit_->select_all();
            (void)rename_edit_->clear_preedit();
        }
        if (input_focused_) {
            set_input_focus(false);
        }
        if (search_focused_) {
            set_search_focus(false);
        }
        request_frame();
    }

    void close_rename_session_dialog() {
        rename_session_dialog_open_ = false;
        if (rename_edit_) {
            (void)rename_edit_->clear_preedit();
        }
        request_frame();
    }

    bool confirm_rename_session() {
        if (!rename_session_dialog_open_ || !session_store ||
            !rename_edit_) {
            return false;
        }
        const std::string title = trim_copy(rename_edit_->text());
        if (title.empty()) {
            status = "会话名称不能为空";
            request_frame();
            return false;
        }
        if (!session_store->rename_session(rename_session_id_, title)) {
            status = "重命名会话失败";
            request_frame();
            return false;
        }
        rename_session_dialog_open_ = false;
        if (rename_edit_) {
            (void)rename_edit_->clear_preedit();
        }
        status = "已重命名会话";
        request_frame();
        return true;
    }

    bool export_conversation(std::string *jsonl_path = nullptr,
                             std::string *html_path = nullptr) {
        if (!session_store || !session_store->has_current()) {
            status = "会话存储不可用";
            request_frame();
            return false;
        }
        const std::string id = session_store->current_id();
        const auto jsonl = session_store->export_jsonl(id);
        if (!jsonl) {
            status = "会话导出失败: " + jsonl.error();
            request_frame();
            return false;
        }
        const auto html = session_store->export_html(id);
        if (!html) {
            status = "会话导出失败: " + html.error();
            request_frame();
            return false;
        }
        const std::filesystem::path directory =
            session_store->root() / "exports";
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error) {
            status = "不能创建导出目录: " + error.message();
            request_frame();
            return false;
        }
        const std::filesystem::path jsonl_file =
            directory / (id + ".jsonl");
        const std::filesystem::path html_file =
            directory / (id + ".html");
        const auto write_file = [](const std::filesystem::path &path,
                                   std::string_view data) {
            std::ofstream stream(path, std::ios::binary |
                                           std::ios::trunc);
            if (!stream) {
                return false;
            }
            stream.write(data.data(),
                         static_cast<std::streamsize>(data.size()));
            return stream.good();
        };
        if (!write_file(jsonl_file, *jsonl) ||
            !write_file(html_file, *html)) {
            status = "写入会话导出文件失败";
            request_frame();
            return false;
        }
        if (jsonl_path != nullptr) {
            *jsonl_path = jsonl_file.string();
        }
        if (html_path != nullptr) {
            *html_path = html_file.string();
        }
        status = "已导出会话 JSONL/HTML";
        request_frame();
        return true;
    }

    bool archive_conversation(std::string_view id, bool archived) {
        if (busy_ || !session_store || !agent) {
            status = busy_ ? "当前任务运行中，完成后再归档"
                           : "会话存储不可用";
            request_frame();
            return false;
        }
        if (id.empty()) {
            return false;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        persist_agent_history();
        const std::string current = session_store->current_id();
        if (!session_store->set_archived(id, archived)) {
            status = "会话归档操作失败";
            request_frame();
            return false;
        }
        if (archived && id == current) {
            std::string next;
            const auto sessions = session_store->sessions_snapshot();
            for (const jing::SessionSummary &summary :
                 *sessions) {
                if (!summary.archived && summary.id != id) {
                    next = summary.id;
                    break;
                }
            }
            if (!next.empty()) {
                if (!session_store->switch_to(next)) {
                    status = "已归档，但无法切换会话";
                    request_frame();
                    return false;
                }
            } else if (!session_store->create_new()) {
                status = "已归档，但无法创建新会话";
                request_frame();
                return false;
            }
            (void)agent->set_history(session_store->agent_history());
            apply_session_settings();
            clear_published_messages();
            input_clear_state();
            approval_command_.reset();
            model_menu_open_ = false;
            permission_menu_open_ = false;
            conversation_scroll_ = 0.0f;
            conversation_scroll_to_bottom_ = true;
            system_scroll_ = 0.0f;
            sidebar_scroll_ = 0.0f;
            trajectory_scroll_ = 0.0f;
            trajectory_scroll_to_bottom_ = false;
            settle_scroll_animation();
            conversation_follow_live_ = false;
            context_usage_valid_ = false;
            context_tokens_ = 0;
            context_window_tokens_ = 0;
            status = "已归档并切换会话";
            set_input_focus(true);
        } else {
            status = archived ? "已归档会话" : "已取消归档";
        }
        request_frame();
        return true;
    }

    bool open_conversation(std::string_view id) {
        if (!session_store || !agent_factory) {
            status = "会话存储不可用";
            request_frame();
            return false;
        }
        if (id.empty() || id == session_store->current_id()) {
            return false;
        }
        if (remote_session_mode()) {
            if (remote_link_closed_) {
                status = "远端会话连接已断开";
                request_frame();
                return false;
            }
            if (busy_) {
                status = "远端回合运行中，完成后再切换会话";
                request_frame();
                return false;
            }
            const std::string wanted(id);
            if (session_store->read_entries(wanted, 0, 1).empty()) {
                if (!mirror_remote_entries(wanted)) {
                    status = "无法读取远端会话";
                    request_frame();
                    return false;
                }
            }
            auto reply = remote_link_->request(
                rpcmsg::encode_session_open(wanted),
                15000);
            if (!reply || !reply->value("ok", false)) {
                status = "远端无法打开会话";
                request_frame();
                return false;
            }
        }
        bool detached = false;
        if (busy_ && worker_.joinable()) {
            // Switching away keeps the running turn alive in the background
            // (parallel sessions).
            if (!detach_current_turn()) {
                status = "当前任务运行中，无法切换会话";
                request_frame();
                return false;
            }
            detached = true;
            status = "原会话在后台继续";
        } else if (worker_.joinable()) {
            worker_.join();
        }
        if (!detached) {
            persist_agent_history();
        }
        if (!session_store->switch_to(id)) {
            if (detached) {
                (void)reattach_background_turn(
                    session_store->current_id());
            } else if (!agent) {
                (void)create_foreground_agent();
            }
            status = "无法打开会话";
            request_frame();
            return false;
        }
        bool reattached = false;
        if (session_is_running_background(session_store->current_id())) {
            // 目标会话还有回合在后台跑：把它的 agent 接回前台，而不是再给
            // 它建一个空 history 的前台 agent（否则同一会话有两个 agent，
            // 后台 turn 的完成事件也会被当成前台事件处理）。
            reattached = reattach_background_turn(
                session_store->current_id());
        }
        if (!reattached) {
            if (detached || !agent) {
                (void)create_foreground_agent();
            } else if (agent_tag) {
                agent_tag->id = session_store->current_id();
            }
            (void)agent->set_history(session_store->agent_history());
            apply_session_settings();
        }
        model_menu_open_ = false;
        permission_menu_open_ = false;
        clear_published_messages();
        input_clear_state();
        approval_command_.reset();
        conversation_scroll_ = 0.0f;
        conversation_scroll_to_bottom_ = true;
        system_scroll_ = 0.0f;
        sidebar_scroll_ = 0.0f;
        trajectory_scroll_ = 0.0f;
        trajectory_scroll_to_bottom_ = false;
        settle_scroll_animation();
        conversation_follow_live_ = false;
        context_usage_valid_ = false;
        context_tokens_ = 0;
        context_window_tokens_ = 0;
        if (!reattached) {
            status = "已打开会话";
        }
        set_input_focus(true);
        return true;
    }

    bool entry_loaded(std::uint64_t seq) const {
        if (!session_store) {
            return false;
        }
        const auto entries = session_store->entries_snapshot();
        return std::any_of(
            entries->begin(), entries->end(),
            [&](const Entry &entry) { return entry.id == seq; });
    }

    bool open_search_hit(std::size_t index) {
        if (!session_store || index >= search_hits_.size()) {
            return false;
        }
        const jing::SessionSearchHit hit = search_hits_[index];
        if (hit.session_id != session_store->current_id()) {
            if (!open_conversation(hit.session_id)) {
                return false;
            }
        } else {
            if (worker_.joinable()) {
                worker_.join();
            }
            if (search_focused_) {
                set_search_focus(false);
                set_input_focus(true);
            }
        }
        while (!entry_loaded(hit.seq) &&
               session_store->has_older_entries()) {
            if (!load_older_conversation()) {
                break;
            }
        }
        if (!entry_loaded(hit.seq)) {
            status = "搜索命中不在已加载的会话记录中";
            request_frame();
            return false;
        }
        clear_text_selection();
        search_jump_seq_ = hit.seq;
        search_jump_channel_ =
            hit.channel == "system" ? Entry::Channel::system
                                    : Entry::Channel::conversation;
        status = "正在定位搜索命中…";
        request_frame();
        return true;
    }

    void resolve_trajectory_jump(
        const std::vector<Entry> &entries) {
        if (trajectory_jump_seq_ == 0) {
            return;
        }
        for (std::size_t index = 0;
             index < trajectory_view_cache_.indices.size(); ++index) {
            const std::size_t entry_index =
                trajectory_view_cache_.indices[index];
            if (entry_index >= entries.size() ||
                entries[entry_index].id != trajectory_jump_seq_) {
                continue;
            }
            float target = 0.0f;
            float height = 0.0f;
            if (!trajectory_view_cache_.entry_metrics(index, target,
                                                      height)) {
                continue;
            }
            trajectory_scroll_ = target;
            trajectory_scroll_target_ = target;
            trajectory_scroll_to_bottom_ = false;
            settle_scroll_animation();
            trajectory_jump_seq_ = 0;
            status = "已定位到搜索结果";
            request_frame();
            return;
        }
    }

    void resolve_search_jump(
        libliui::ui::Canvas &canvas,
        const std::shared_ptr<const std::vector<Entry>> &entries_snapshot) {
        if (search_jump_seq_ == 0 || !entries_snapshot) {
            return;
        }
        const std::vector<Entry> &entries = *entries_snapshot;
        const bool system =
            search_jump_channel_ == Entry::Channel::system;
        EntryViewCache &cache =
            system ? system_view_cache_ : conversation_view_cache_;
        cache.ensure_all(canvas, entries_snapshot);
        for (std::size_t index = 0; index < cache.indices.size();
             ++index) {
            const std::size_t entry_index = cache.indices[index];
            if (entry_index >= entries.size() ||
                entries[entry_index].id != search_jump_seq_) {
                continue;
            }
            float offset = 0.0f;
            float height = 0.0f;
            if (!cache.entry_metrics(index, offset, height)) {
                continue;
            }
            const float target = std::max(0.0f, offset - 16.0f);
            if (system) {
                system_scroll_ = target;
                system_scroll_target_ = target;
                system_scroll_to_bottom_ = false;
            } else {
                conversation_scroll_ = target;
                conversation_scroll_target_ = target;
                conversation_scroll_to_bottom_ = false;
                conversation_follow_live_ = false;
            }
            settle_scroll_animation();
            search_jump_seq_ = 0;
            status = "已定位到搜索结果";
            request_frame();
            return;
        }
    }

    bool load_older_conversation() {
        if (!session_store ||
            !session_store->has_older_entries()) {
            return false;
        }
        if (session_store->load_previous_entries(500) == 0) {
            return false;
        }
        conversation_view_cache_.clear();
        system_view_cache_.clear();
        trajectory_view_cache_.clear();
        clear_published_messages();
        conversation_scroll_ = 0.0f;
        system_scroll_ = 0.0f;
        trajectory_scroll_ = 0.0f;
        trajectory_scroll_to_bottom_ = false;
        settle_scroll_animation();
        conversation_scroll_to_bottom_ = false;
        conversation_follow_live_ = false;
        system_scroll_to_bottom_ = false;
        status = "已加载更早消息";
        request_frame();
        return true;
    }

    void enqueue_agent_for(const std::string &session_id,
                           jing::AgentEvent event) {
        {
            std::lock_guard lock(queue_mutex_);
            events_.push_back(QueuedEvent{
                .kind = QueuedEvent::Kind::agent,
                .agent = std::move(event),
                .session_id = session_id});
        }
        wake_ui();
    }

    void enqueue_agent(jing::AgentEvent event) {
        enqueue_agent_for(
            session_store ? session_store->current_id() : std::string{},
            std::move(event));
    }

    // `tag->foreground` is checked twice: in the agent factory's approval
    // lambda (a background turn never reaches the UI) and again here.
    // Each request carries its own state object, so a stale modal or a
    // background request can never wake or resolve another request.
    bool request_approval_for(const std::shared_ptr<SessionTag> &tag,
                              std::string_view command) {
        if (!tag || shutting_down_.load() || !tag->foreground.load()) {
            return false;
        }
        jing::Agent *tagged = tag->agent.load();
        const std::string command_text(command);
        auto request = std::make_shared<ApprovalRequestState>();
        request->session_id = tag->id;
        request->command = command_text;
        {
            std::lock_guard lock(approval_mutex_);
            if (turn_allow_all_approvals_ ||
                trusted_approval_commands_.find(command_text) !=
                    trusted_approval_commands_.end()) {
                return true;
            }
            if (shutting_down_.load() ||
                (tagged && tagged->stop_requested()) ||
                approval_active_) {
                return false;
            }
            approval_active_ = request;
        }
        {
            std::lock_guard lock(queue_mutex_);
            events_.push_back(QueuedEvent{
                .kind = QueuedEvent::Kind::approval,
                .command = request->command,
                .session_id = request->session_id,
                .approval_request = request});
        }
        wake_ui();
        std::unique_lock lock(approval_mutex_);
        approval_cv_.wait(lock, [&] {
            return request->decided || shutting_down_.load() ||
                   (tagged && tagged->stop_requested());
        });
        const bool allowed = request->decided && request->granted &&
                             !shutting_down_.load() &&
                             !(tagged && tagged->stop_requested());
        if (approval_active_ == request) {
            approval_active_.reset();
        }
        return allowed;
    }

    void reset_turn_approvals() {
        std::lock_guard lock(approval_mutex_);
        turn_allow_all_approvals_ = false;
    }

    // `for_turn`: also auto-approve every remaining approval request in this
    // turn; `remember`: remember this exact command for this session.
    void resolve_approval(bool allow, bool for_turn = false,
                          bool remember = false) {
        if (remote_session_mode() && remote_approval_pending_) {
            remote_approval_pending_ = false;
            {
                std::lock_guard lock(approval_mutex_);
                if (allow && for_turn) {
                    turn_allow_all_approvals_ = true;
                }
                if (allow && remember && approval_command_) {
                    trusted_approval_commands_.insert(*approval_command_);
                }
                if (approval_active_) {
                    approval_active_->decided = true;
                    approval_active_->granted = allow;
                    approval_active_.reset();
                }
            }
            approval_command_.reset();
            send_remote_command(
                rpcmsg::encode_approval(allow));
            request_frame();
            return;
        }
        {
            std::lock_guard lock(approval_mutex_);
            if (allow && for_turn) {
                turn_allow_all_approvals_ = true;
            }
            if (allow && remember && approval_command_) {
                trusted_approval_commands_.insert(*approval_command_);
            }
            if (approval_active_) {
                approval_active_->decided = true;
                approval_active_->granted = allow;
                approval_active_.reset();
            }
        }
        approval_command_.reset();
        approval_cv_.notify_all();
        request_frame();
    }

    std::optional<jing::UserQuestionAnswer> request_question_for(
        const std::shared_ptr<SessionTag> &tag,
        const jing::UserQuestion &question) {
        if (!tag || shutting_down_.load() || !tag->foreground.load()) {
            return std::nullopt;
        }
        jing::Agent *tagged = tag->agent.load();
        auto request = std::make_shared<QuestionRequestState>();
        request->session_id = tag->id;
        request->question = question;
        {
            std::lock_guard lock(question_mutex_);
            if (shutting_down_.load() ||
                (tagged && tagged->stop_requested()) ||
                question_active_) {
                return std::nullopt;
            }
            question_active_ = request;
        }
        {
            std::lock_guard lock(queue_mutex_);
            events_.push_back(QueuedEvent{
                .kind = QueuedEvent::Kind::question,
                .question = question,
                .session_id = request->session_id,
                .question_request = request});
        }
        wake_ui();
        std::unique_lock lock(question_mutex_);
        question_cv_.wait(lock, [&] {
            return request->answered || shutting_down_.load() ||
                   (tagged && tagged->stop_requested());
        });
        if (question_active_ == request) {
            question_active_.reset();
        }
        if (shutting_down_.load() ||
            (tagged && tagged->stop_requested())) {
            return std::nullopt;
        }
        return request->answer;
    }

    void resolve_question(bool skipped, std::size_t index,
                          std::string custom = {}) {
        if (!pending_question_) {
            return;
        }
        jing::UserQuestionAnswer answer;
        if (skipped) {
            answer.skipped = true;
        } else if (!custom.empty() &&
                   pending_question_->allow_free_text) {
            std::string text = trim_copy(custom);
            if (text.empty()) {
                return;
            }
            answer.text = std::move(text);
        } else if (index < pending_question_->options.size()) {
            answer.selected =
                pending_question_->options[index].label;
        } else {
            return;
        }
        if (remote_session_mode() && remote_question_pending_) {
            remote_question_pending_ = false;
            {
                std::lock_guard lock(question_mutex_);
                if (question_active_) {
                    question_active_->answer = answer;
                    question_active_->answered = true;
                    question_active_.reset();
                }
                question_displayed_.reset();
            }
            pending_question_.reset();
            question_edit_.reset();
            question_cv_.notify_all();
            send_remote_command(
                rpcmsg::encode_question(skipped, answer.selected, answer.text));
            status = busy_ ? "景正在思考…" : "待命";
            request_frame();
            return;
        }
        {
            std::lock_guard lock(question_mutex_);
            if (question_displayed_) {
                question_displayed_->answer = std::move(answer);
                question_displayed_->answered = true;
                question_displayed_.reset();
            }
        }
        pending_question_.reset();
        question_edit_.reset();
        question_cv_.notify_all();
        status = busy_ ? "景正在思考…" : "待命";
        request_frame();
    }

    void cancel_question() {
        if (remote_session_mode()) {
            remote_question_pending_ = false;
        }
        {
            std::lock_guard lock(question_mutex_);
            if (question_active_) {
                question_active_->answer = jing::UserQuestionAnswer{};
                question_active_->answer.skipped = true;
                question_active_->answered = true;
                question_active_.reset();
            }
            if (question_displayed_) {
                question_displayed_->answered = true;
                question_displayed_.reset();
            }
        }
        pending_question_.reset();
        question_edit_.reset();
        question_cv_.notify_all();
        request_frame();
    }

    void refresh_goal() {
        if (!session_store) {
            goal_.reset();
            return;
        }
        goal_ = jing::read_goal(*session_store);
    }

    void toggle_goal() {
        if (!session_store) {
            return;
        }
        auto goal = jing::read_goal(*session_store);
        if (!goal || goal->status == "completed") {
            return;
        }
        if (goal->status == "active") {
            goal->status = "paused";
        } else {
            goal->status = "active";
            goal->blocked_reason.clear();
            if (goal->round >= goal->max_rounds) {
                goal->max_rounds = goal->round + 1;
            }
        }
        goal->revision += 1;
        goal->updated_at = jing::goal_now_ms();
        if (!jing::write_goal(*session_store, *goal)) {
            status = "目标保存失败";
            request_frame();
            return;
        }
        goal_ = goal;
        if (goal->status == "active") {
            (void)maybe_continue_goal();
        }
        request_frame();
    }

    void clear_goal() {
        if (!session_store) {
            return;
        }
        if (!session_store->set_goal({})) {
            status = "目标清除失败";
            request_frame();
            return;
        }
        goal_.reset();
        request_frame();
    }

    void pause_goal_for_stop() {
        if (!session_store) {
            return;
        }
        auto goal = jing::read_goal(*session_store);
        if (!goal || goal->status != "active") {
            return;
        }
        goal->status = "paused";
        goal->revision += 1;
        goal->updated_at = jing::goal_now_ms();
        if (jing::write_goal(*session_store, *goal)) {
            goal_ = goal;
        }
    }

    bool shutting_down() const noexcept { return shutting_down_.load(); }

    bool attach_agency(std::string_view socket, bool atspi_requested) {
        if (host_ != nullptr) {
            return true;
        }
        libliui_agency_grant grant{};
        grant.struct_size = static_cast<std::uint32_t>(sizeof(grant));
        grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
        grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                             LIBLIUI_AGENCY_CAPABILITY_ACT |
                             LIBLIUI_AGENCY_CAPABILITY_INPUT |
                             LIBLIUI_AGENCY_CAPABILITY_COMMAND |
                             LIBLIUI_AGENCY_CAPABILITY_TIME |
                             LIBLIUI_AGENCY_CAPABILITY_RENDER;
        const std::string socket_path(socket);
        libliui_agency_server_desc server{};
        if (!socket_path.empty()) {
            server.struct_size =
                static_cast<std::uint32_t>(sizeof(server));
            server.socket_path = socket_path.c_str();
            server.grant = &grant;
            server.max_clients = 4;
        }
        libliui_agency_host_desc description{};
        description.struct_size =
            static_cast<std::uint32_t>(sizeof(description));
        description.app_name = "景";
        description.app_version = "0.1";
        description.mode = LIBLIUI_AGENCY_MODE_LIVE;
        description.server =
            socket_path.empty() ? nullptr : &server;
        description.atspi_application_name =
            atspi_requested ? "libliui jing" : nullptr;
        libliui_agency_host *created = nullptr;
        if (libliui_agency_host_create(&description, &created) !=
                LIBLIUI_RESULT_OK ||
            created == nullptr) {
            return false;
        }
        host_ = created;
        world_ = libliui_agency_host_world(host_);
        if (world_ == nullptr) {
            libliui_agency_host_destroy(host_);
            host_ = nullptr;
            return false;
        }
        if (!socket_path.empty()) {
            (void)frame_snapshot.attach(world_);
            frame_snapshot.set_refresh([this] { request_frame(); });
        }
        static constexpr char kWishArgs[] =
            "{\"type\":\"object\",\"properties\":{\"text\":"
            "{\"type\":\"string\"}},\"required\":[\"text\"]}";
        static constexpr char kNoArgs[] = "{}";
        static constexpr char kIdArgs[] =
            "{\"type\":\"object\",\"properties\":{\"id\":"
            "{\"type\":\"string\"}},\"required\":[\"id\"]}";
        static constexpr char kEntryArgs[] =
            "{\"type\":\"object\",\"properties\":{\"entry_seq\":"
            "{\"type\":\"integer\"}},\"required\":[\"entry_seq\"]}";
        static constexpr char kSearchArgs[] =
            "{\"type\":\"object\",\"properties\":{\"query\":"
            "{\"type\":\"string\"},\"session_id\":{\"type\":\"string\"},"
            "\"since\":{\"type\":\"string\"},"
            "\"until\":{\"type\":\"string\"},"
            "\"limit\":{\"type\":\"integer\"}}}";
        static constexpr char kReadArgs[] =
            "{\"type\":\"object\",\"properties\":{\"session_id\":"
            "{\"type\":\"string\"},\"after_seq\":{\"type\":\"integer\"},"
            "\"limit\":{\"type\":\"integer\"}},\"required\":[\"session_id\"]}";
        static constexpr char kArtifactArgs[] =
            "{\"type\":\"object\",\"properties\":{\"artifact_id\":"
            "{\"type\":\"string\"},\"offset\":{\"type\":\"integer\"},"
            "\"max_bytes\":{\"type\":\"integer\"}},\"required\":[\"artifact_id\"]}";
        static constexpr char kPermissionArgs[] =
            "{\"type\":\"object\",\"properties\":{\"mode\":"
            "{\"type\":\"string\",\"enum\":[\"read_only\","
            "\"workspace_write\",\"full_access\"]}},\"required\":[\"mode\"]}";
        static constexpr char kModelArgs[] =
            "{\"type\":\"object\",\"properties\":{\"model\":"
            "{\"type\":\"string\",\"description\":\"模型 id（如 deepseek-flash、"
            "deepseek-v4-pro 或 /models 目录中的模型，允许显式手填合法 id）\"},"
            "\"effort\":{\"type\":\"string\","
            "\"enum\":[\"none\",\"low\",\"high\",\"max\"]}},"
            "\"required\":[\"model\",\"effort\"]}";
        const libliui_agency_command_desc commands[] = {
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "wish.submit",
                .description = "Submit a wish to the Jing window",
                .arguments_json = kWishArgs,
                .example_json = "{\"text\":\"Hello\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "wish.cancel",
                .description = "Stop the current Jing turn",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "approval.allow",
                .description = "Allow the pending shell command",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "approval.allow_turn",
                .description =
                    "Allow the pending command and every later approval in this turn",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "approval.remember",
                .description =
                    "Allow the pending command and remember it for this session",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.new",
                .description = "Create a new conversation session",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.fork",
                .description = "Create a branch of the current conversation",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.fork_from",
                .description = "Branch before a historical user message",
                .arguments_json = kEntryArgs,
                .example_json = "{\"entry_seq\":3}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.list",
                .description = "List conversation sessions and current id",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.open",
                .description = "Open a prior conversation session",
                .arguments_json = kIdArgs,
                .example_json = "{\"id\":\"...\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.export",
                .description = "Export the current session as JSONL and HTML",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.search",
                .description = "Search local session events with FTS5",
                .arguments_json = kSearchArgs,
                .example_json = "{\"query\":\"...\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.read",
                .description = "Read session events by seq range",
                .arguments_json = kReadArgs,
                .example_json = "{\"session_id\":\"...\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "artifact.read",
                .description = "Read a local session artifact range",
                .arguments_json = kArtifactArgs,
                .example_json = "{\"artifact_id\":\"...\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "desktop.windows",
                .description =
                    "List KWin windows with logical geometry and scale",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "desktop.activate_window",
                .description = "Activate a KWin window by window_id",
                .arguments_json =
                    "{\"type\":\"object\",\"properties\":{"
                    "\"window_id\":{\"type\":\"string\"}},"
                    "\"required\":[\"window_id\"]}",
                .example_json = "{\"window_id\":\"{...}\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "approval.deny",
                .description = "Deny the pending shell command",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "permission.set",
                .description = "Set the Jing file permission mode",
                .arguments_json = kPermissionArgs,
                .example_json = "{\"mode\":\"workspace_write\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "model.set",
                .description = "Set the Jing model and reasoning effort",
                .arguments_json = kModelArgs,
                .example_json =
                    "{\"model\":\"deepseek-flash\",\"effort\":\"high\"}"},
        };
        for (const libliui_agency_command_desc &command : commands) {
            (void)libliui_agency_world_add_command(world_, &command);
        }
        std::uint64_t command_token = 0;
        (void)libliui_agency_world_add_command_result_handler(
            world_, &App::command_result, this, &command_token);
        (void)libliui_agency_world_set_action_handler(
            world_, &App::world_action, this);
        (void)libliui_agency_world_set_input_handler(
            world_, &App::input_event, this);
        (void)libliui_agency_world_set_desktop_observe_handler(
            world_, &App::desktop_observe_result, this);
        (void)libliui_agency_world_set_desktop_input_handler(
            world_, &App::desktop_input_event, this);
        if (atspi_requested &&
            !libliui_agency_host_atspi_available(host_)) {
            std::fprintf(stderr, "atspi unavailable: libliui jing\n");
        }
        published_entry_count_ = 0;
        world_dirty_ = true;
        sync_world();
        start_agency_pump();
        return true;
    }

    void manual_compact() {
        if (!agent || !session_store) {
            status = "会话不可用，无法压缩上下文";
            request_frame();
            return;
        }
        if (busy_ || worker_.joinable()) {
            status = "当前回合运行中，完成后再压缩上下文";
            request_frame();
            return;
        }
        if (remote_session_mode()) {
            if (!remote_link_ || remote_link_closed_) {
                status = "远端会话连接已断开，无法压缩上下文";
                request_frame();
                return;
            }
            const long long request_id =
                remote_link_->send_async(rpcmsg::make_command(rpcmsg::kCmdCompact));
            if (request_id == 0) {
                status = "远端会话连接已断开，无法压缩上下文";
            } else {
                remote_compact_request_id_ = request_id;
                status = "正在压缩远端上下文…";
            }
            request_frame();
            return;
        }
        model_menu_open_ = false;
        permission_menu_open_ = false;
        clear_live_stream_state();
        turn_process_log_.clear();
        turn_process_labels_.clear();
        begin_turn_timing();
        compaction_only_turn_ = true;
        compaction_only_succeeded_ = false;
        busy_ = true;
        turn_cancelled_ = false;
        conversation_follow_live_ = true;
        status = "正在压缩上下文…";
        request_frame();
        launch_compaction_worker();
    }

    void send_wish() {
        if (!agent) {
            return;
        }
        if (remote_session_mode() && remote_link_closed_) {
            status = "远端会话连接已断开，无法发送";
            request_frame();
            return;
        }
        std::string wish = trim_copy(input_text());
        if (wish.empty()) {
            return;
        }
        if (wish == "/compact") {
            input_clear_state();
            manual_compact();
            return;
        }
        if (busy_) {
            if (remote_session_mode()) {
                input_clear_state();
                send_remote_command(
                    rpcmsg::encode_prompt(wish));
                status = "已排队，远端当前回合下一步骤继续";
                request_frame();
                return;
            }
            if (!agent->enqueue_message(wish)) {
                return;
            }
            input_clear_state();
            status = "已排队，当前回合下一步骤继续";
            request_frame();
            return;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        input_clear_state();
        model_menu_open_ = false;
        permission_menu_open_ = false;
        clear_live_stream_state();
        turn_process_log_.clear();
        turn_process_labels_.clear();
        begin_turn_timing();
        busy_ = true;
        turn_cancelled_ = false;
        conversation_follow_live_ = true;
        status = "景正在思考…";
        const std::uint64_t entry_id = append_entry(
            Entry::Channel::conversation, Entry::Kind::user, "你",
            wish);
        turn_start_seq_ = entry_id;
        if (entry_id != 0 && agent && session_store) {
            (void)session_store->save_user_checkpoint(
                entry_id, agent->history());
        }
        conversation_scroll_to_bottom_ = true;
        if (remote_session_mode()) {
            status = "景正在思考（" + remote_host_ + "）…";
            request_frame();
            // 本地已经记了这条用户消息：带 client_msg_id 发给 server，
            // server 广播 queued_message 时回带同一个 id，窗口按 id 跳过
            // 重复条目（不再依赖文本比对）。
            ++remote_msg_seq_;
            const std::string msg_id =
                "m" + std::to_string(remote_msg_seq_);
            remote_inflight_msg_ids_.push_back(msg_id);
            if (remote_inflight_msg_ids_.size() > 64) {
                remote_inflight_msg_ids_.erase(
                    remote_inflight_msg_ids_.begin());
            }
            send_remote_command(
                rpcmsg::encode_prompt(wish, msg_id));
            return;
        }
        request_frame();
        launch_worker(std::move(wish));
    }

    void launch_compaction_worker() {
        if (!agent) {
            return;
        }
        reset_turn_approvals();
        auto state = std::make_shared<AgentWorkerState>();
        worker_state_ = state;
        agent->set_account_token(account ? account->token() : "");
        jing::Agent *worker_agent = agent.get();
        worker_ = std::thread([this, worker_agent, state] {
            bool compacted = false;
            bool failed = false;
            try {
                compacted = worker_agent->compact_now();
            } catch (const std::exception &error) {
                failed = true;
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "上下文",
                    .text = std::string("压缩上下文失败: ") +
                            error.what()});
            } catch (...) {
                failed = true;
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "上下文",
                    .text = "压缩上下文失败"});
            }
            if (!compacted && !failed) {
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "上下文",
                    .text = "没有可压缩的历史（需要至少两条消息且能缩小体积）"});
            }
            enqueue_agent(jing::AgentEvent{
                .kind = jing::AgentEventKind::turn_finished,
                .title = "景",
                .text = {}});
            state->finished.store(true);
            wake_ui();
        });
    }

    void launch_worker(std::string wish) {
        if (!agent) {
            return;
        }
        reset_turn_approvals();
        auto state = std::make_shared<AgentWorkerState>();
        worker_state_ = state;
        agent->set_account_token(account ? account->token() : "");
        jing::Agent *worker_agent = agent.get();
        worker_ = std::thread([this, wish = std::move(wish),
                               worker_agent, state] {
            try {
                (void)worker_agent->run_turn(wish);
            } catch (const std::exception &error) {
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "景",
                    .text = std::string("内部错误: ") + error.what()});
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::turn_finished,
                    .title = "景",
                    .text = {}});
            } catch (...) {
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "景",
                    .text = "内部错误"});
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::turn_finished,
                    .title = "景",
                    .text = {}});
            }
            state->finished.store(true);
            wake_ui();
        });
    }

    // ---- parallel sessions: background turns ---------------------------

    struct BackgroundTurn {
        std::string session_id;
        std::string title;
        std::chrono::steady_clock::time_point started_at{};
        std::string activity;
        std::unique_ptr<jing::Agent> agent;
        std::thread worker;
        std::shared_ptr<AgentWorkerState> state;
        std::shared_ptr<SessionTag> tag;
    };

    bool create_foreground_agent() {
        if (!agent_factory) {
            return false;
        }
        auto tag = std::make_shared<SessionTag>();
        tag->id = session_store ? session_store->current_id()
                                : std::string{};
        agent = agent_factory(tag);
        if (!agent) {
            return false;
        }
        tag->agent.store(agent.get());
        agent_tag = tag;
        return true;
    }

    // Move the running foreground turn into the background list so the
    // user can switch to (or create) another session while it keeps
    // running. Background events are routed by session id in drain_events.
    bool detach_current_turn() {
        if (!agent || !session_store || !worker_.joinable() || !busy_) {
            return false;
        }
        auto turn = std::make_unique<BackgroundTurn>();
        turn->session_id = session_store->current_id();
        turn->title = session_store->current_title();
        turn->started_at = std::chrono::steady_clock::now();
        turn->activity = "正在思考…";
        turn->agent = std::move(agent);
        turn->worker = std::move(worker_);
        turn->state = worker_state_;
        worker_state_.reset();
        if (agent_tag) {
            agent_tag->foreground.store(false);
        }
        turn->tag = agent_tag;
        agent_tag.reset();
        background_turns_.push_back(std::move(turn));
        busy_ = false;
        turn_cancelled_ = false;
        compaction_only_turn_ = false;
        compaction_only_succeeded_ = false;
        clear_live_stream_state();
        turn_process_log_.clear();
        turn_process_labels_.clear();
        approval_command_.reset();
        // 被 detach 的回合可能正卡在审批/询问的等待上：按拒绝/跳过结束，
        // 否则它会永远停在条件变量上（后台 turn 不弹模态框）。
        {
            std::lock_guard lock(approval_mutex_);
            if (approval_active_) {
                approval_active_->decided = true;
                approval_active_->granted = false;
                approval_active_.reset();
            }
        }
        approval_cv_.notify_all();
        cancel_question();
        return true;
    }

    // Undo detach_current_turn() when the switch/new-session operation it
    // was made for fails: the background turn becomes the foreground turn
    // again (only valid while the user is still on that session). Also
    // used when opening a session whose turn is still running in the
    // background: an idle foreground agent (if any) is dropped first.
    bool reattach_background_turn(const std::string &session_id) {
        if (busy_) {
            return false;
        }
        for (auto it = background_turns_.begin();
             it != background_turns_.end(); ++it) {
            if ((*it)->session_id != session_id) {
                continue;
            }
            if (agent) {
                if (worker_.joinable()) {
                    worker_.join();
                }
                agent.reset();
                agent_tag.reset();
                worker_state_.reset();
            }
            auto turn = std::move(*it);
            background_turns_.erase(it);
            agent = std::move(turn->agent);
            worker_ = std::move(turn->worker);
            worker_state_ = turn->state;
            agent_tag = turn->tag;
            if (agent_tag) {
                agent_tag->foreground.store(true);
            }
            busy_ = true;
            status = "景正在思考…";
            world_dirty_ = true;
            return true;
        }
        return false;
    }

    bool session_is_running_background(std::string_view session_id) const {
        for (const auto &turn : background_turns_) {
            if (turn->session_id == session_id) {
                return true;
            }
        }
        return false;
    }

    void finish_background_turn(const std::string &session_id) {
        for (auto it = background_turns_.begin();
             it != background_turns_.end(); ++it) {
            if ((*it)->session_id != session_id) {
                continue;
            }
            BackgroundTurn *turn = it->get();
            const std::string finished_title =
                turn->title.empty() ? session_title_for(session_id)
                                    : turn->title;
            if (turn->worker.joinable()) {
                turn->worker.join();
            }
            if (session_store && turn->agent) {
                (void)session_store->save_agent_history_for(
                    session_id, turn->agent->history());
                (void)session_store->append_to(
                    session_id, Entry::Channel::system,
                    Entry::Kind::process, "后台 · 完成",
                    "会话在后台完成了回合；切回该会话可查看结果。");
            }
            background_turns_.erase(it);
            if (session_store && session_store->has_current() &&
                session_id != session_store->current_id()) {
                append_entry(
                    Entry::Channel::conversation, Entry::Kind::meta,
                    "后台完成",
                    "后台会话「" + ellipsize_utf8(finished_title, 24) +
                        "」已完成回合 · 点击上方后台条切回查看");
                if (conversation_follow_live_) {
                    conversation_scroll_to_bottom_ = true;
                }
            }
            if (!last_background_reply_.empty()) {
                if (window_unattended()) {
                    notify_desktop("后台会话已完成回合",
                                   last_background_reply_);
                }
                last_background_reply_.clear();
            }
            status = "后台会话已完成回合";
            world_dirty_ = true;
            request_frame();
            return;
        }
    }

    void handle_background_event(const std::string &session_id,
                                 const jing::AgentEvent &event) {
        if (!session_store) {
            return;
        }
        const auto append = [&](Entry::Channel channel, Entry::Kind kind,
                                std::string title, std::string text) {
            // append_to() stores entries over 16 KiB as an artifact
            // preview, same as the foreground path; do not truncate here.
            (void)session_store->append_to(
                session_id, channel, kind, std::move(title),
                std::move(text));
            world_dirty_ = true;
        };
        for (auto &turn : background_turns_) {
            if (turn->session_id != session_id) {
                continue;
            }
            switch (event.kind) {
                case jing::AgentEventKind::reasoning_delta:
                    turn->activity = "正在思考…";
                    break;
                case jing::AgentEventKind::assistant_delta:
                    turn->activity = "正在回答…";
                    break;
                case jing::AgentEventKind::model_started:
                    turn->activity = "正在请求模型…";
                    break;
                case jing::AgentEventKind::compaction:
                    turn->activity = "压缩上下文…";
                    break;
                case jing::AgentEventKind::model_retry:
                    turn->activity = "模型重试…";
                    break;
                default:
                    break;
            }
            break;
        }
        switch (event.kind) {
            case jing::AgentEventKind::assistant_message:
                append(Entry::Channel::conversation,
                       Entry::Kind::assistant, "景", event.text);
                last_background_reply_ = event.text;
                for (auto &turn : background_turns_) {
                    if (turn->session_id == session_id) {
                        turn->activity = "已回复";
                    }
                }
                break;
            case jing::AgentEventKind::tool_call:
                append(Entry::Channel::system, Entry::Kind::process,
                       event.title, event.text);
                for (auto &turn : background_turns_) {
                    if (turn->session_id == session_id) {
                        turn->activity =
                            "调用工具 · " +
                            tool_step_label(event.title, event.text);
                    }
                }
                break;
            case jing::AgentEventKind::tool_result:
                append(Entry::Channel::system, Entry::Kind::tool,
                       event.title, event.text);
                for (auto &turn : background_turns_) {
                    if (turn->session_id == session_id) {
                        turn->activity = "处理工具结果…";
                    }
                }
                break;
            case jing::AgentEventKind::error:
                append(Entry::Channel::conversation,
                       Entry::Kind::error, "注意", event.text);
                if (window_unattended()) {
                    notify_desktop("后台会话遇到错误", event.text, 2);
                }
                break;
            case jing::AgentEventKind::compaction:
                append(Entry::Channel::system, Entry::Kind::process,
                       "上下文 · 压缩", event.text);
                break;
            case jing::AgentEventKind::job_finished:
                append(Entry::Channel::system, Entry::Kind::tool,
                       "shell · 后台完成", event.text);
                if (window_unattended()) {
                    notify_desktop("后台命令完成", event.text);
                }
                break;
            case jing::AgentEventKind::turn_cancelled:
                append(Entry::Channel::system, Entry::Kind::process,
                       "控制 · 停止",
                       event.text.empty()
                           ? std::string("当前回合已停止")
                           : event.text);
                break;
            case jing::AgentEventKind::turn_finished:
                finish_background_turn(session_id);
                break;
            default:
                break;
        }
        request_frame();
    }

    bool start_goal_round(const jing::Goal &goal) {
        if (!agent || !session_store || busy_) {
            return false;
        }
        model_menu_open_ = false;
        permission_menu_open_ = false;
        clear_live_stream_state();
        turn_process_log_.clear();
        turn_process_labels_.clear();
        begin_turn_timing();
        busy_ = true;
        turn_cancelled_ = false;
        conversation_follow_live_ = true;
        status = "目标 · 第 " + std::to_string(goal.round) + "/" +
                 std::to_string(goal.max_rounds) + " 轮";
        const std::uint64_t entry_id = append_entry(
            Entry::Channel::conversation, Entry::Kind::process,
            "目标 · 继续",
            "继续推进目标：\n" + goal.objective);
        turn_start_seq_ = entry_id;
        conversation_scroll_to_bottom_ = true;
        request_frame();
        launch_worker(jing::goal_continuation_prompt(goal));
        return true;
    }

    bool maybe_continue_goal() {
        if (shutting_down() || busy_ || worker_.joinable() || !agent ||
            !session_store) {
            return false;
        }
        auto goal = jing::read_goal(*session_store);
        if (!goal || goal->status != "active") {
            return false;
        }
        if (goal->round >= goal->max_rounds) {
            goal->status = "blocked";
            goal->blocked_reason =
                "已达到最大轮次 " +
                std::to_string(goal->max_rounds);
            goal->revision += 1;
            goal->updated_at = jing::goal_now_ms();
            if (jing::write_goal(*session_store, *goal)) {
                goal_ = goal;
                status = "目标已达到最大轮次";
            }
            request_frame();
            return false;
        }
        goal->round += 1;
        goal->revision += 1;
        goal->updated_at = jing::goal_now_ms();
        if (!jing::write_goal(*session_store, *goal)) {
            status = "目标保存失败";
            request_frame();
            return false;
        }
        goal_ = goal;
        return start_goal_round(*goal);
    }

    bool maybe_fire_timer() {
        if (!agent || !session_store || busy_ ||
            worker_.joinable() || shutting_down()) {
            return false;
        }
        auto timer = agent->take_due_timer(main_now_unix_ms());
        if (!timer) {
            return false;
        }
        model_menu_open_ = false;
        permission_menu_open_ = false;
        clear_live_stream_state();
        turn_process_log_.clear();
        turn_process_labels_.clear();
        begin_turn_timing();
        busy_ = true;
        turn_cancelled_ = false;
        conversation_follow_live_ = true;
        const std::string wish =
            "【定时触发 " + timer->id + "】" + timer->prompt;
        status = "定时触发 · " + timer->id;
        const std::uint64_t entry_id = append_entry(
            Entry::Channel::conversation, Entry::Kind::process,
            "定时 · 触发", wish);
        turn_start_seq_ = entry_id;
        conversation_scroll_to_bottom_ = true;
        request_frame();
        launch_worker(wish);
        return true;
    }

    void start_timer_pump() {
        if (timer_pump_.joinable() || !agent) {
            return;
        }
        timer_pump_ = std::jthread([this](std::stop_token stop) {
            while (!stop.stop_requested() && !shutting_down_.load()) {
                std::int64_t wait_ms = 500;
                if (agent) {
                    const auto due = agent->next_timer_due_unix_ms();
                    if (due) {
                        const std::int64_t remaining =
                            *due - main_now_unix_ms();
                        if (remaining <= 0) {
                            if (application != nullptr) {
                                (void)application->post(
                                    &App::drain_task, this);
                            }
                            wait_ms = 100;
                        } else {
                            wait_ms =
                                std::min<std::int64_t>(remaining, 1000);
                        }
                    }
                }
                const std::int64_t live_due =
                    live_refresh_due_unix_ms_.load(
                        std::memory_order_relaxed);
                if (live_due > 0) {
                    const std::int64_t remaining =
                        live_due - main_now_unix_ms();
                    if (remaining <= 0) {
                        if (application != nullptr) {
                            (void)application->post(
                                &App::drain_task, this);
                        }
                        wait_ms = std::min<std::int64_t>(wait_ms, 50);
                    } else {
                        wait_ms = std::min<std::int64_t>(
                            wait_ms, remaining + 10);
                    }
                }
                std::unique_lock lock(timer_pump_mutex_);
                timer_pump_cv_.wait_for(
                    lock, stop,
                    std::chrono::milliseconds(wait_ms),
                    [&] { return stop.stop_requested(); });
            }
        });
    }

    bool cancel_current_turn() {
        if (!agent || !busy_) {
            return false;
        }
        if (remote_session_mode() && remote_link_closed_) {
            status = "远端会话连接已断开";
            request_frame();
            return false;
        }
        pause_goal_for_stop();
        if (remote_session_mode()) {
            send_remote_command(rpcmsg::make_command(rpcmsg::kCmdAbort));
        } else {
            agent->request_abort();
        }
        resolve_approval(false);
        cancel_question();
        status = "正在停止当前回合…";
        request_frame();
        return true;
    }

    void shutdown() {
        if (remote_link_ && !shutting_down_.exchange(true)) {
            (void)remote_link_->send(rpcmsg::make_command(rpcmsg::kCmdShutdown));
            remote_link_->stop();
        }
        shutting_down_.store(true);
        window_action_request_.store(
            static_cast<int>(AgentWindowAction::none));
        window_action_result_.store(
            static_cast<int>(AgentWindowResult::shutting_down));
        window_action_cv_.notify_all();
        {
            std::lock_guard lock(approval_mutex_);
            if (approval_active_) {
                approval_active_->decided = true;
                approval_active_->granted = false;
                approval_active_.reset();
            }
        }
        approval_cv_.notify_all();
        {
            std::lock_guard lock(question_mutex_);
            if (question_active_) {
                question_active_->answer = jing::UserQuestionAnswer{};
                question_active_->answer.skipped = true;
                question_active_->answered = true;
                question_active_.reset();
            }
            question_displayed_.reset();
        }
        pending_question_.reset();
        question_edit_.reset();
        question_cv_.notify_all();
        if (agency_pump_.joinable()) {
            agency_pump_.request_stop();
            agency_pump_.join();
        }
        timer_pump_cv_.notify_all();
        if (timer_pump_.joinable()) {
            timer_pump_.request_stop();
            timer_pump_.join();
        }
        scroll_animation_active_.store(false);
        if (scroll_pump_.joinable()) {
            scroll_pump_.request_stop();
            scroll_pump_.join();
        }
        if (path_picker_thread_.joinable()) {
            path_picker_thread_.request_stop();
            path_picker_thread_.join();
        }
        if (git_backup_thread_.joinable()) {
            git_backup_thread_.request_stop();
            git_backup_thread_.join();
        }
        if (snapshot_thread_.joinable()) {
            snapshot_thread_.request_stop();
            snapshot_thread_.join();
        }
        if (recovery_thread_.joinable()) {
            recovery_thread_.request_stop();
            recovery_thread_.join();
        }
        if (state_backup_thread_.joinable()) {
            state_backup_thread_.request_stop();
            state_backup_thread_.join();
        }
        if (host_probe_thread_.joinable()) {
            host_probe_thread_.join();
        }
        if (tray_notification_thread_.joinable()) {
            tray_notification_thread_.request_stop();
            tray_notification_thread_.join();
        }
        if (tray_ != nullptr) {
            libliui_tray_destroy(tray_);
            tray_ = nullptr;
            tray_available_.store(false);
        }
        for (auto &turn : background_turns_) {
            if (turn->agent) {
                turn->agent->cancel();
                turn->agent->stop_all_shells();
            }
        }
        for (auto &turn : background_turns_) {
            if (turn->worker.joinable()) {
                turn->worker.join();
            }
        }
        background_turns_.clear();
        if (agent) {
            agent->cancel();
        }
        if (desktop_session_ != nullptr) {
            std::lock_guard<std::recursive_mutex> lock(
                desktop_session_mutex_);
            libliui_desktop_session_close(desktop_session_);
            desktop_session_ = nullptr;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        persist_agent_history();
        frame_snapshot.detach();
        if (host_ != nullptr) {
            libliui_agency_host_destroy(host_);
            host_ = nullptr;
            world_ = nullptr;
        }
    }

    static void LIBLIUI_CALL desktop_state_callback(void *userdata,
                                                    uint32_t state,
                                                    uint32_t granted) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr) {
            return;
        }
        app->desktop_public_state_.store(state);
        app->desktop_public_granted_.store(granted);
        if (!app->shutting_down_.load()) {
            app->wake_ui();
        }
    }

    std::string desktop_control_state_text() const {
        const auto state =
            desktop_session_ != nullptr
                ? libliui_desktop_session_get_state(desktop_session_)
                : LIBLIUI_DESKTOP_SESSION_CLOSED;
        switch (state) {
        case LIBLIUI_DESKTOP_SESSION_OPENING:
            return "请求中";
        case LIBLIUI_DESKTOP_SESSION_READY:
            return "已授权";
        case LIBLIUI_DESKTOP_SESSION_CANCELLED:
            return "已取消";
        case LIBLIUI_DESKTOP_SESSION_ERROR:
            return "失败";
        case LIBLIUI_DESKTOP_SESSION_CLOSED:
        default:
            return "关闭";
        }
    }

    bool desktop_control_opening() const {
        return desktop_session_ != nullptr &&
               libliui_desktop_session_get_state(desktop_session_) ==
                   LIBLIUI_DESKTOP_SESSION_OPENING;
    }

    bool desktop_control_ready() const {
        return desktop_session_ != nullptr &&
               libliui_desktop_session_get_state(desktop_session_) ==
                   LIBLIUI_DESKTOP_SESSION_READY;
    }

    std::uint32_t desktop_data_plane_capabilities() const {
        std::lock_guard<std::recursive_mutex> lock(
            desktop_session_mutex_);
        if (desktop_session_ == nullptr) {
            return 0u;
        }
        return libliui_desktop_session_data_plane_capabilities(
            desktop_session_);
    }

    std::string desktop_control_description() const {
        const auto state =
            desktop_session_ != nullptr
                ? libliui_desktop_session_get_state(desktop_session_)
                : LIBLIUI_DESKTOP_SESSION_CLOSED;
        if (state == LIBLIUI_DESKTOP_SESSION_READY) {
            return "Wayland 屏幕与键鼠授权已授予；数据面见 capabilities/status";
        }
        if (state == LIBLIUI_DESKTOP_SESSION_OPENING) {
            return "等待 Wayland 屏幕与键鼠控制授权";
        }
        if (state == LIBLIUI_DESKTOP_SESSION_CANCELLED) {
            return "用户取消了屏幕与键鼠控制授权";
        }
        if (state == LIBLIUI_DESKTOP_SESSION_ERROR) {
            char error[256] = {};
            if (desktop_session_ != nullptr) {
                (void)libliui_desktop_session_error(
                    desktop_session_, error, sizeof(error));
            }
            return error[0] != '\0'
                       ? std::string("授权失败: ") + error
                       : std::string("屏幕与键鼠控制授权失败");
        }
        return "请求系统屏幕与键鼠控制授权";
    }

    void sync_desktop_control_state() {
        const auto state =
            desktop_session_ != nullptr
                ? libliui_desktop_session_get_state(desktop_session_)
                : LIBLIUI_DESKTOP_SESSION_CLOSED;
        const std::uint32_t current =
            static_cast<std::uint32_t>(state);
        const std::uint32_t granted =
            desktop_session_ != nullptr
                ? libliui_desktop_session_granted_capabilities(
                      desktop_session_)
                : 0u;
        desktop_public_state_.store(current);
        desktop_public_granted_.store(granted);
        if (current == last_desktop_state_) {
            return;
        }
        last_desktop_state_ = current;
        switch (state) {
        case LIBLIUI_DESKTOP_SESSION_OPENING:
            status = "等待 Wayland 屏幕与键鼠控制授权…";
            break;
        case LIBLIUI_DESKTOP_SESSION_READY:
            status = "屏幕和键鼠控制已授权（数据面见 status）";
            break;
        case LIBLIUI_DESKTOP_SESSION_CANCELLED:
            status = "屏幕和键鼠控制授权已取消";
            break;
        case LIBLIUI_DESKTOP_SESSION_ERROR: {
            char error[256] = {};
            if (desktop_session_ != nullptr) {
                (void)libliui_desktop_session_error(
                    desktop_session_, error, sizeof(error));
            }
            status = error[0] != '\0'
                         ? std::string("屏幕和键鼠控制授权失败: ") + error
                         : std::string("屏幕和键鼠控制授权失败");
            break;
        }
        case LIBLIUI_DESKTOP_SESSION_CLOSED:
        default:
            if (desktop_session_ != nullptr) {
                status = "屏幕和键鼠控制已关闭";
            }
            break;
        }
        request_frame();
    }

    void stop_desktop_control(bool update_status = true) {
        std::lock_guard<std::recursive_mutex> lock(
            desktop_session_mutex_);
        desktop_session_generation_.fetch_add(1);
        {
            std::lock_guard cache_lock(desktop_ocr_cache_mutex_);
            desktop_ocr_cache_.clear();
            desktop_last_frame_hash_ = 0;
            desktop_last_frame_hash_generation_ = 0;
        }
        if (desktop_session_ != nullptr) {
            libliui_desktop_session_close(desktop_session_);
            desktop_session_ = nullptr;
        }
        last_desktop_state_ =
            static_cast<std::uint32_t>(LIBLIUI_DESKTOP_SESSION_CLOSED);
        desktop_public_state_.store(
            static_cast<std::uint32_t>(LIBLIUI_DESKTOP_SESSION_CLOSED));
        desktop_public_granted_.store(0u);
        if (update_status) {
            status = "屏幕和键鼠控制已关闭";
            request_frame();
        }
    }

    void start_desktop_control() {
        std::lock_guard<std::recursive_mutex> lock(
            desktop_session_mutex_);
        if (desktop_session_ != nullptr) {
            return;
        }
        desktop_session_generation_.fetch_add(1);
        {
            std::lock_guard cache_lock(desktop_ocr_cache_mutex_);
            desktop_ocr_cache_.clear();
            desktop_last_frame_hash_ = 0;
            desktop_last_frame_hash_generation_ = 0;
        }
        {
            char *capabilities = nullptr;
            if (libliui_desktop_probe_capabilities_json(
                    0, &capabilities) == LIBLIUI_RESULT_OK) {
                libliui_desktop_string_free(capabilities);
            }
        }
        libliui_desktop_open_options options{};
        options.struct_size = sizeof(options);
        options.capabilities =
            LIBLIUI_DESKTOP_CAPTURE | LIBLIUI_DESKTOP_INPUT_POINTER |
            LIBLIUI_DESKTOP_INPUT_KEYBOARD | LIBLIUI_DESKTOP_INPUT_TOUCH;
        options.source_types = LIBLIUI_DESKTOP_SOURCE_MONITOR;
        options.cursor_mode = LIBLIUI_DESKTOP_CURSOR_HIDDEN;
        options.persist_mode = 0;
        options.state_changed = &App::desktop_state_callback;
        options.state_userdata = this;
        libliui_desktop_session *session = nullptr;
        const libliui_result result =
            libliui_desktop_session_open(&options, &session);
        if (result != LIBLIUI_RESULT_OK || session == nullptr) {
            status = "屏幕和键鼠控制初始化失败";
            request_frame();
            return;
        }
        desktop_session_ = session;
        last_desktop_state_ =
            static_cast<std::uint32_t>(LIBLIUI_DESKTOP_SESSION_OPENING);
        desktop_public_state_.store(
            static_cast<std::uint32_t>(LIBLIUI_DESKTOP_SESSION_OPENING));
        desktop_public_granted_.store(0u);
        status = "等待 Wayland 屏幕与键鼠控制授权…";
        request_frame();
    }

    void toggle_desktop_control() {
        if (desktop_session_ == nullptr) {
            start_desktop_control();
            return;
        }
        const auto state =
            libliui_desktop_session_get_state(desktop_session_);
        if (state == LIBLIUI_DESKTOP_SESSION_OPENING) {
            return;
        }
        if (state == LIBLIUI_DESKTOP_SESSION_READY) {
            stop_desktop_control();
            return;
        }
        stop_desktop_control(false);
        start_desktop_control();
    }

    static void LIBLIUI_CALL tray_activate_callback(void *userdata) {
        auto *app = static_cast<App *>(userdata);
        if (app != nullptr && !app->shutting_down_.load()) {
            app->tray_restore_requested_.store(true);
            app->wake_ui();
        }
    }

    static void LIBLIUI_CALL tray_menu_callback(void *userdata,
                                                std::uint32_t item_id) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || app->shutting_down_.load()) {
            return;
        }
        if (item_id == tray_show_item_id) {
            app->tray_toggle_requested_.store(true);
            app->wake_ui();
        } else if (item_id == tray_exit_item_id) {
            app->tray_exit_requested_.store(true);
            app->wake_ui();
        }
    }

    void update_tray_menu() {
        if (tray_ == nullptr) {
            return;
        }
        libliui_tray_menu_item items[2]{};
        for (libliui_tray_menu_item &item : items) {
            item.struct_size = sizeof(item);
        }
        items[0].id = tray_show_item_id;
        items[0].label =
            window_minimized_.load() ? "显示窗口" : "隐藏到托盘";
        items[0].flags = LIBLIUI_TRAY_MENU_ENABLED;
        items[1].id = tray_exit_item_id;
        items[1].label =
            tray_exit_confirmation_pending_.load() ? "确认退出"
                                                   : "退出";
        items[1].flags = LIBLIUI_TRAY_MENU_ENABLED;
        (void)libliui_tray_set_menu(tray_, items, 2);
    }

    void update_tray_icon() {
        if (tray_ == nullptr) {
            return;
        }
        const std::array<std::uint32_t, 3> sizes = {64u, 32u, 22u};
        std::array<std::vector<std::uint8_t>, 3> images{};
        std::array<libliui_tray_pixmap, 3> pixmaps{};
        for (std::size_t index = 0; index < sizes.size(); ++index) {
            images[index] = make_jing_tray_icon(sizes[index]);
            pixmaps[index].struct_size =
                static_cast<std::uint32_t>(sizeof(
                    libliui_tray_pixmap));
            pixmaps[index].width = sizes[index];
            pixmaps[index].height = sizes[index];
            pixmaps[index].data = images[index].data();
        }
        (void)libliui_tray_set_icon_pixmaps(
            tray_, pixmaps.data(),
            static_cast<std::uint32_t>(pixmaps.size()));
    }

    void initialize_tray() {
        if (tray_ != nullptr || tray_available_.load()) {
            return;
        }
        libliui_tray_menu_item items[2]{};
        for (libliui_tray_menu_item &item : items) {
            item.struct_size = sizeof(item);
        }
        items[0].id = tray_show_item_id;
        items[0].label = "隐藏到托盘";
        items[0].flags = LIBLIUI_TRAY_MENU_ENABLED;
        items[1].id = tray_exit_item_id;
        items[1].label = "退出";
        items[1].flags = LIBLIUI_TRAY_MENU_ENABLED;

        libliui_tray_options options{};
        options.struct_size = sizeof(options);
        options.id = "libliui-jing";
        options.title = "景";
        options.icon_name = "libliui-jing";
        options.activate = &App::tray_activate_callback;
        options.activate_userdata = this;
        options.menu = &App::tray_menu_callback;
        options.menu_userdata = this;
        options.items = items;
        options.item_count = 2;
        libliui_tray *tray = nullptr;
        if (libliui_tray_create(&options, &tray) ==
                LIBLIUI_RESULT_OK &&
            tray != nullptr) {
            tray_ = tray;
            tray_available_.store(true);
            update_tray_icon();
            update_tray_menu();
            (void)libliui_tray_set_tooltip(
                tray_, "景", "点击恢复窗口");
        }
    }

    void handle_window_close() {
        if (tray_ != nullptr && !shutting_down_.load()) {
            hide_window_to_tray(false);
            return;
        }
        shutdown();
        if (application != nullptr) {
            (void)application->stop();
        }
    }

    // System notifications fire only when the user is not looking at the
    // window (minimized to tray or not the active window). Tests set
    // JING_DESKTOP_NOTIFY=0 so they never poke the live session bus.
    bool desktop_notify_enabled() const {
        const char *setting = std::getenv("JING_DESKTOP_NOTIFY");
        if (setting == nullptr) {
            return true;
        }
        const std::string_view value(setting);
        return !(value == "0" || value == "off" || value == "false" ||
                 value == "no");
    }

    bool window_unattended() const {
        return window_minimized_.load() || !window_active_.load();
    }

    void notify_desktop(std::string summary, std::string body,
                        std::uint8_t urgency = 1) {
        if (!desktop_notify_enabled()) {
            return;
        }
        for (char &character : body) {
            if (character == '\n' || character == '\r') {
                character = ' ';
            }
        }
        body = truncate_text(body, 200);
        std::thread([summary = std::move(summary),
                     body = std::move(body), urgency] {
            send_desktop_notification(summary, body, urgency);
        }).detach();
    }

    void notify_shell_job_finished(const std::string &text) {
        notify_desktop("后台命令完成", text);
    }

    void notify_tray_background_once() {
        if (tray_notification_sent_.exchange(true)) {
            return;
        }
        if (tray_notification_thread_.joinable()) {
            tray_notification_thread_.join();
        }
        tray_notification_thread_ = std::jthread(
            [](std::stop_token) {
                send_tray_background_notification();
            });
    }

    void hide_window_to_tray(bool by_agent, bool notify = true) {
        if (window == nullptr) {
            return;
        }
        (void)window->minimize();
        window_minimized_.store(true);
        window_active_.store(false);
        update_tray_menu();
        if (by_agent) {
            agent_hidden_window_.store(true);
        } else if (notify) {
            notify_tray_background_once();
        }
        status = "已缩到系统托盘";
        request_frame();
    }

    void restore_window_from_tray() {
        if (window == nullptr) {
            return;
        }
        (void)window->request_activation();
        window_minimized_.store(false);
        agent_hidden_window_.store(false);
        update_tray_menu();
        status = "待命";
        request_frame();
    }

    std::string agent_window_result_json(
        AgentWindowResult result) const {
        if (result == AgentWindowResult::ok) {
            return nlohmann::json{
                {"ok", true},
                {"window", window_minimized_.load() ? "tray"
                                                    : "visible"}}
                .dump();
        }
        const char *error = "窗口操作失败";
        switch (result) {
        case AgentWindowResult::tray_unavailable:
            error = "系统托盘不可用";
            break;
        case AgentWindowResult::desktop_not_ready:
            error = "屏幕和键鼠控制尚未授权";
            break;
        case AgentWindowResult::window_unavailable:
            error = "窗口不可用";
            break;
        case AgentWindowResult::busy:
            error = "窗口操作正在进行";
            break;
        case AgentWindowResult::shutting_down:
            error = "景正在退出";
            break;
        case AgentWindowResult::timeout:
            error = "窗口操作超时";
            break;
        default:
            break;
        }
        return nlohmann::json{
            {"ok", false},
            {"error", error},
            {"window", window_minimized_.load() ? "tray"
                                                : "visible"}}
            .dump();
    }

    AgentWindowResult request_agent_window_action(
        AgentWindowAction action) {
        if (shutting_down_.load()) {
            return AgentWindowResult::shutting_down;
        }
        int expected = static_cast<int>(AgentWindowAction::none);
        if (!window_action_request_.compare_exchange_strong(
                expected, static_cast<int>(action))) {
            return AgentWindowResult::busy;
        }
        window_action_result_.store(
            static_cast<int>(AgentWindowResult::pending));
        wake_ui();
        std::unique_lock lock(window_action_mutex_);
        const bool finished = window_action_cv_.wait_for(
            lock, std::chrono::seconds(5), [&] {
                return window_action_result_.load() !=
                           static_cast<int>(
                               AgentWindowResult::pending) ||
                       shutting_down_.load();
            });
        if (!finished) {
            int pending = static_cast<int>(action);
            (void)window_action_request_.compare_exchange_strong(
                pending, static_cast<int>(AgentWindowAction::none));
            return AgentWindowResult::timeout;
        }
        if (shutting_down_.load() &&
            window_action_result_.load() ==
                static_cast<int>(AgentWindowResult::pending)) {
            return AgentWindowResult::shutting_down;
        }
        return static_cast<AgentWindowResult>(
            window_action_result_.load());
    }

    std::string agent_hide_window() {
        if (!tray_available_.load()) {
            return agent_window_result_json(
                AgentWindowResult::tray_unavailable);
        }
        if (desktop_public_state_.load() !=
            static_cast<std::uint32_t>(
                LIBLIUI_DESKTOP_SESSION_READY)) {
            return agent_window_result_json(
                AgentWindowResult::desktop_not_ready);
        }
        return agent_window_result_json(
            request_agent_window_action(AgentWindowAction::hide));
    }

    std::string agent_restore_window() {
        if (!tray_available_.load()) {
            return agent_window_result_json(
                AgentWindowResult::tray_unavailable);
        }
        return agent_window_result_json(
            request_agent_window_action(AgentWindowAction::restore));
    }

    void process_agent_window_action() {
        const int raw_action =
            window_action_request_.exchange(
                static_cast<int>(AgentWindowAction::none));
        if (raw_action == static_cast<int>(AgentWindowAction::none)) {
            return;
        }
        const auto action = static_cast<AgentWindowAction>(raw_action);
        AgentWindowResult result = AgentWindowResult::ok;
        if (action == AgentWindowAction::hide) {
            if (!tray_available_.load()) {
                result = AgentWindowResult::tray_unavailable;
            } else if (desktop_public_state_.load() !=
                       static_cast<std::uint32_t>(
                           LIBLIUI_DESKTOP_SESSION_READY)) {
                result = AgentWindowResult::desktop_not_ready;
            } else if (window == nullptr) {
                result = AgentWindowResult::window_unavailable;
            } else {
                hide_window_to_tray(true);
            }
        } else if (action == AgentWindowAction::restore) {
            if (window == nullptr) {
                result = AgentWindowResult::window_unavailable;
            } else {
                restore_window_from_tray();
            }
        }
        window_action_result_.store(static_cast<int>(result));
        window_action_cv_.notify_all();
    }

    std::string desktop_capabilities_report_json() const {
        char *json = nullptr;
        const libliui_result result =
            libliui_desktop_probe_capabilities_json(0, &json);
        if (result != LIBLIUI_RESULT_OK || json == nullptr) {
            return R"({"schema":1,"error":"desktop capability probe failed"})";
        }
        std::string report(json);
        libliui_desktop_string_free(json);
        return report;
    }

    std::string desktop_control_status_json() const {
        const std::uint32_t state = desktop_public_state_.load();
        const std::uint32_t granted = desktop_public_granted_.load();
        std::string label = "关闭";
        std::string authorization = "inactive";
        switch (static_cast<libliui_desktop_session_state>(state)) {
        case LIBLIUI_DESKTOP_SESSION_OPENING:
            label = "请求中";
            authorization = "pending";
            break;
        case LIBLIUI_DESKTOP_SESSION_READY:
            label = "已授权";
            authorization = "granted";
            break;
        case LIBLIUI_DESKTOP_SESSION_CANCELLED:
            label = "已取消";
            authorization = "cancelled";
            break;
        case LIBLIUI_DESKTOP_SESSION_ERROR:
            label = "失败";
            authorization = "error";
            break;
        case LIBLIUI_DESKTOP_SESSION_CLOSED:
        default:
            authorization = "inactive";
            break;
        }
        nlohmann::json authorized_capabilities =
            nlohmann::json::array();
        if ((granted & LIBLIUI_DESKTOP_CAPTURE) != 0) {
            authorized_capabilities.push_back("capture");
        }
        if ((granted & LIBLIUI_DESKTOP_INPUT_POINTER) != 0) {
            authorized_capabilities.push_back("pointer");
        }
        if ((granted & LIBLIUI_DESKTOP_INPUT_KEYBOARD) != 0) {
            authorized_capabilities.push_back("keyboard");
        }
        if ((granted & LIBLIUI_DESKTOP_INPUT_TOUCH) != 0) {
            authorized_capabilities.push_back("touch");
        }
        nlohmann::json capabilities_report = nlohmann::json::object();
        try {
            capabilities_report = nlohmann::json::parse(
                desktop_capabilities_report_json());
        } catch (...) {
            capabilities_report = {
                {"schema", 1},
                {"error", "desktop capability report is invalid"}};
        }
        const std::uint32_t data_bits =
            desktop_data_plane_capabilities();
        nlohmann::json ready_capabilities =
            nlohmann::json::array();
        if ((data_bits & LIBLIUI_DESKTOP_CAPTURE) != 0) {
            ready_capabilities.push_back("capture");
        }
        if ((data_bits & LIBLIUI_DESKTOP_INPUT_POINTER) != 0) {
            ready_capabilities.push_back("pointer");
        }
        if ((data_bits & LIBLIUI_DESKTOP_INPUT_KEYBOARD) != 0) {
            ready_capabilities.push_back("keyboard");
        }
        if ((data_bits & LIBLIUI_DESKTOP_INPUT_TOUCH) != 0) {
            ready_capabilities.push_back("touch");
        }
        const bool input_ready =
            (data_bits & (LIBLIUI_DESKTOP_INPUT_POINTER |
                          LIBLIUI_DESKTOP_INPUT_KEYBOARD |
                          LIBLIUI_DESKTOP_INPUT_TOUCH)) != 0;
        const bool capture_ready =
            (data_bits & LIBLIUI_DESKTOP_CAPTURE) != 0;
        std::string capture_error;
        std::string input_error;
        {
            std::lock_guard<std::recursive_mutex> lock(
                desktop_session_mutex_);
            if (desktop_session_ != nullptr) {
                char buffer[256] = {};
                if (libliui_desktop_session_capture_error(
                        desktop_session_, buffer, sizeof(buffer)) ==
                    LIBLIUI_RESULT_OK) {
                    capture_error = buffer;
                }
                buffer[0] = '\0';
                if (libliui_desktop_session_input_error(
                        desktop_session_, buffer, sizeof(buffer)) ==
                    LIBLIUI_RESULT_OK) {
                    input_error = buffer;
                }
            }
        }
        std::string data_plane = "unavailable";
        if (data_bits != 0) {
            data_plane =
                granted != 0 && (data_bits & granted) == granted
                    ? "ready"
                    : "partial";
        }
        return nlohmann::json{{"enabled",
                               state == static_cast<std::uint32_t>(
                                            LIBLIUI_DESKTOP_SESSION_READY)},
                              {"state", label},
                              {"authorization", authorization},
                              {"data_plane", data_plane},
                              {"ready", data_bits != 0},
                              {"capabilities",
                               std::move(ready_capabilities)},
                              {"authorized_capabilities",
                               std::move(authorized_capabilities)},
                              {"capture_ready", capture_ready},
                              {"input_ready", input_ready},
                              {"capture_error", capture_error},
                              {"input_error", input_error},
                              {"capabilities_report",
                               std::move(capabilities_report)},
                              {"window", window_minimized_.load() ? "tray"
                                                                  : "visible"}}
            .dump();
    }

    std::string agent_desktop_windows() {
        char *json = nullptr;
        const libliui_result result =
            libliui_desktop_windows_json(&json);
        if (result != LIBLIUI_RESULT_OK || json == nullptr) {
            libliui_desktop_string_free(json);
            return nlohmann::json{{"error", "desktop windows unavailable"},
                                  {"code", static_cast<int>(result)}}
                .dump();
        }
        std::string text(json);
        libliui_desktop_string_free(json);
        return text;
    }

    std::string agent_desktop_activate_window(
        std::string_view arguments) {
        try {
            const nlohmann::json args = arguments.empty()
                                            ? nlohmann::json::object()
                                            : nlohmann::json::parse(
                                                  arguments);
            if (!args.is_object() || !args.contains("window_id") ||
                !args["window_id"].is_string()) {
                return R"({"error":"window_id is required"})";
            }
            char *json = nullptr;
            const libliui_result result =
                libliui_desktop_activate_window_json(
                    args["window_id"].get<std::string>().c_str(), &json);
            if (result != LIBLIUI_RESULT_OK || json == nullptr) {
                libliui_desktop_string_free(json);
                return nlohmann::json{
                    {"error", "desktop window activation failed"},
                    {"code", static_cast<int>(result)}}
                    .dump();
            }
            std::string text(json);
            libliui_desktop_string_free(json);
            return text;
        } catch (...) {
            return R"({"error":"invalid desktop window arguments"})";
        }
    }

    std::string agent_desktop_observe(std::string_view arguments) {
        try {
            nlohmann::json args = arguments.empty()
                                      ? nlohmann::json::object()
                                      : nlohmann::json::parse(arguments);
            if (!args.is_object()) {
                return R"({"error":"desktop observe arguments must be an object"})";
            }
            if (!args.contains("transport")) {
                args["transport"] = "artifact";
            }
            if (!args.contains("encoding")) {
                args["encoding"] = "jpeg";
            }
            if (!args.contains("max_width") &&
                !args.contains("max_height")) {
                args["max_width"] = 1280;
                args["max_height"] = 720;
            }
            if (!args.contains("ocr")) {
                args["ocr"] = true;
            }
            const std::string merged = args.dump();
            char *json = nullptr;
            const libliui_result result = desktop_observe_result(
                this, merged.c_str(), &json);
            if (result != LIBLIUI_RESULT_OK || json == nullptr) {
                std::free(json);
                return nlohmann::json{
                    {"error", "desktop observe failed"},
                    {"code", static_cast<int>(result)}}
                    .dump();
            }
            std::string text(json);
            std::free(json);
            nlohmann::json parsed = nlohmann::json::parse(text);
            parsed.erase("image_base64");
            return parsed.dump();
        } catch (...) {
            return R"({"error":"invalid desktop observe arguments"})";
        }
    }

    std::string agent_desktop_input(std::string_view arguments) {
        const std::string text(arguments);
        const libliui_result result =
            desktop_input_event(this, text.c_str());
        if (result == LIBLIUI_RESULT_OK) {
            return R"({"accepted":true})";
        }
        return nlohmann::json{{"accepted", false},
                              {"code", static_cast<int>(result)}}
            .dump();
    }

    // Built-in tools are always exposed: hiding schemas by keyword made
    // the tool list disagree with the system prompt and broke recall/backup
    // lookups when the user's wording lacked a magic word. Only desktop
    // tools stay gated on the live desktop authorization state;
    // desktop_control_status is always available so the model can explain
    // what is missing.
    bool agent_tool_allowed(std::string_view name) {
        if (name.starts_with("desktop_") &&
            name != "desktop_control_status") {
            return desktop_public_state_.load() ==
                   LIBLIUI_DESKTOP_SESSION_READY;
        }
        return true;
    }

    std::string agent_tool_result_preview(std::string_view name,
                                          std::string_view result) {
        if (!session_store || result.size() <= 8192) {
            return {};
        }
        const jing::ToolResultPreview preview =
            jing::tool_result_preview(*session_store, name, result);
        if (!preview.folded) {
            return {};
        }
        tool_result_preview_count_.fetch_add(1);
        if (result.size() > preview.kept_chars) {
            tool_result_preview_chars_saved_.fetch_add(
                result.size() - preview.kept_chars);
        }
        return preview.json;
    }

    nlohmann::json agent_local_resource_status() {
        nlohmann::json cache = nlohmann::json::array();
        const auto parse_cache_size = [](std::string text)
            -> std::uint64_t {
            while (!text.empty() &&
                   (text.back() == '\n' || text.back() == '\r' ||
                    text.back() == ' ' || text.back() == '\t')) {
                text.pop_back();
            }
            const std::size_t first =
                text.find_first_not_of(" \t");
            if (first != std::string::npos) {
                text.erase(0, first);
            }
            std::uint64_t multiplier = 1;
            if (text.size() >= 2 &&
                (text.ends_with("kB") || text.ends_with("KB"))) {
                multiplier = 1024;
                text.resize(text.size() - 2);
            }
            if (!text.empty()) {
                const char unit = text.back();
                if (unit == 'K' || unit == 'k') {
                    multiplier = 1024;
                    text.pop_back();
                } else if (unit == 'M' || unit == 'm') {
                    multiplier = 1024 * 1024;
                    text.pop_back();
                } else if (unit == 'G' || unit == 'g') {
                    multiplier = 1024ULL * 1024 * 1024;
                    text.pop_back();
                }
            }
            try {
                return std::stoull(text) * multiplier;
            } catch (...) {
                return std::uint64_t{0};
            }
        };
        std::error_code fs_error;
        for (int index = 0; index < 16; ++index) {
            const std::filesystem::path root =
                "/sys/devices/system/cpu/cpu0/cache/index" +
                std::to_string(index);
            if (!std::filesystem::exists(root, fs_error)) {
                break;
            }
            std::ifstream level_file(root / "level");
            std::ifstream type_file(root / "type");
            std::ifstream size_file(root / "size");
            std::string level;
            std::string type;
            std::string size;
            std::getline(level_file, level);
            std::getline(type_file, type);
            std::getline(size_file, size);
            if (!level.empty() && !size.empty()) {
                cache.push_back({{"level", level},
                                 {"type", type},
                                 {"bytes", parse_cache_size(size)}});
            }
        }
        std::uint64_t ram_total = 0;
        std::uint64_t ram_available = 0;
        {
            std::ifstream meminfo("/proc/meminfo");
            std::string line;
            while (std::getline(meminfo, line)) {
                if (line.starts_with("MemTotal:")) {
                    ram_total = parse_cache_size(
                        line.substr(line.find(':') + 1));
                } else if (line.starts_with("MemAvailable:")) {
                    ram_available = parse_cache_size(
                        line.substr(line.find(':') + 1));
                }
            }
        }
        const bool kfd_device =
            std::filesystem::exists("/dev/kfd", fs_error);
        const bool rocm_runtime = std::filesystem::exists(
            "/opt/rocm/bin/rocminfo", fs_error);
        const bool npu_device = std::filesystem::exists(
            "/dev/accel/accel0", fs_error);
        bool openvino_runtime = false;
        std::filesystem::directory_iterator library_it(
            "/usr/lib", fs_error);
        if (!fs_error) {
            for (const auto &entry : library_it) {
                const std::string filename =
                    entry.path().filename().string();
                if (filename.starts_with("libopenvino.so")) {
                    openvino_runtime = true;
                    break;
                }
            }
        }
        std::size_t cache_entries = 0;
        std::size_t cache_bytes = 0;
        {
            std::lock_guard lock(desktop_ocr_cache_mutex_);
            cache_entries = desktop_ocr_cache_.size();
            for (const auto &entry : desktop_ocr_cache_) {
                cache_bytes += entry.text.size();
            }
        }
        nlohmann::json result = nlohmann::json::object();
        result["cache"]["l2"]["ocr"] = {
            {"entries", cache_entries},
            {"capacity", 8},
            {"bytes", cache_bytes},
            {"limit_bytes", 1u << 20},
            {"hits", desktop_ocr_cache_hits_.load()},
            {"misses", desktop_ocr_cache_misses_.load()},
        };
        result["cache"]["l2"]["frames"] = {
            {"changed", desktop_frame_changed_count_.load()},
            {"unchanged", desktop_frame_unchanged_count_.load()},
        };
        result["cache"]["l2"]["tool_results"] = {
            {"previews", tool_result_preview_count_.load()},
            {"chars_saved", tool_result_preview_chars_saved_.load()},
        };
        result["l3"] = {
            {"ram_total_bytes", ram_total},
            {"ram_available_bytes", ram_available},
        };
        result["cpu"] = {
            {"threads", std::thread::hardware_concurrency()},
            {"caches", std::move(cache)},
        };
        result["accelerators"] = {
            {"rocm",
             {{"device", kfd_device},
              {"runtime", rocm_runtime},
              {"available", kfd_device && rocm_runtime}}},
            {"npu",
             {{"device", npu_device},
              {"openvino_runtime", openvino_runtime},
              {"available", npu_device && openvino_runtime}}},
            {"cpu_fallback", true},
            {"semantic_backend", false},
        };
        return result;
    }

    void start_account_login() {
        if (!account || account_busy_.load()) {
            return;
        }
        if (account_thread_.joinable()) {
            account_thread_.join();
        }
        account_busy_.store(true);
        {
            std::lock_guard lock(account_state_mutex_);
            account_error_.clear();
        }
        status = "等待浏览器完成 DeepSeek 登录…";
        request_frame();
        auto account_ptr = account;
        account_thread_ = std::jthread(
            [this, account_ptr](std::stop_token stop) {
                std::string error;
                bool ok = false;
                try {
                    ok = account_ptr->login(stop, error);
                } catch (const std::exception &exception) {
                    error = exception.what();
                } catch (...) {
                    error = "DeepSeek 登录发生未知错误";
                }
                if (!ok && error.empty()) {
                    error = "DeepSeek 登录失败";
                }
                {
                    std::lock_guard lock(account_state_mutex_);
                    account_error_ = ok ? std::string{} : error;
                }
                account_busy_.store(false);
                notify_account_changed();
            });
    }

    void start_account_logout() {
        if (!account || account_busy_.load()) {
            return;
        }
        if (account_thread_.joinable()) {
            account_thread_.join();
        }
        account_busy_.store(true);
        {
            std::lock_guard lock(account_state_mutex_);
            account_error_.clear();
        }
        status = "正在退出 DeepSeek 账号…";
        request_frame();
        auto account_ptr = account;
        account_thread_ = std::jthread(
            [this, account_ptr](std::stop_token) {
                std::string error;
                try {
                    (void)account_ptr->logout(error);
                } catch (const std::exception &exception) {
                    error = exception.what();
                } catch (...) {
                    error = "DeepSeek 退出发生未知错误";
                }
                {
                    std::lock_guard lock(account_state_mutex_);
                    account_error_ = error;
                }
                account_busy_.store(false);
                notify_account_changed();
            });
    }

    void start_directory_picker(PathPickerTarget target) {
        if (path_picker_busy_.load()) {
            return;
        }
        if (path_picker_thread_.joinable()) {
            path_picker_thread_.join();
        }
        path_picker_busy_.store(true);
        {
            std::lock_guard lock(path_picker_mutex_);
            path_picker_result_.reset();
        }
        status = "正在选择目录…";
        request_frame();
        path_picker_thread_ = std::jthread(
            [this, target](std::stop_token) {
                std::string path = choose_directory_dialog();
                {
                    std::lock_guard lock(path_picker_mutex_);
                    path_picker_result_ =
                        PathPickerResult{target, std::move(path)};
                }
                wake_ui();
            });
    }

    bool set_workspace_root_path(const std::string &path) {
        if (busy_) {
            status = "当前任务运行中，完成后再切换工作区";
            request_frame();
            return false;
        }
        std::error_code error;
        if (!std::filesystem::is_directory(path, error)) {
            status = "工作区目录不存在";
            request_frame();
            return false;
        }
        const auto absolute =
            std::filesystem::absolute(path, error).lexically_normal();
        if (error) {
            status = "不能解析工作区路径";
            request_frame();
            return false;
        }
        std::string previous;
        if (agent) {
            previous = agent->workspace_root().string();
        }
        std::filesystem::current_path(absolute, error);
        if (error) {
            status = "不能切换工作区: " + error.message();
            request_frame();
            return false;
        }
        if (agent) {
            agent->set_workspace_root(absolute);
        }
        if (session_store) {
            (void)session_store->set_app_setting(
                "workspace_root", absolute.string());
            const auto backup_source =
                session_store->app_setting("backup_source");
            if (!backup_source || backup_source->empty() ||
                *backup_source == previous) {
                (void)session_store->set_app_setting(
                    "backup_source", absolute.string());
            }
        }
        status = "工作区已切换为 " + absolute.string();
        request_frame();
        return true;
    }

    bool set_git_backup_path(const std::string &path) {
        std::error_code error;
        if (!std::filesystem::is_directory(path, error)) {
            status = "Git 备份目录不存在";
            request_frame();
            return false;
        }
        const auto absolute =
            std::filesystem::absolute(path, error).lexically_normal();
        if (error || !session_store) {
            status = "不能解析 Git 备份目录";
            request_frame();
            return false;
        }
        if (jing::path_is_within(backup_source_path(), absolute)) {
            status = "Git 备份目录不能位于备份范围内";
            request_frame();
            return false;
        }
        (void)session_store->set_app_setting(
            "git_backup_path", absolute.string());
        status = "Git 备份目录已设置为 " + absolute.string();
        request_frame();
        return true;
    }

    std::string state_backup_path() const {
        if (!session_store) {
            return {};
        }
        return session_store->app_setting("state_backup_path")
            .value_or(std::string{});
    }

    bool set_state_backup_path(const std::string &path) {
        std::error_code error;
        if (!std::filesystem::is_directory(path, error) ||
            !session_store) {
            status = "状态备份目录不存在";
            request_frame();
            return false;
        }
        const auto absolute =
            std::filesystem::absolute(path, error).lexically_normal();
        if (error) {
            status = "不能解析状态备份目录";
            request_frame();
            return false;
        }
        if (jing::path_is_within(session_store->root(), absolute)) {
            status = "状态备份目录不能位于状态目录内";
            request_frame();
            return false;
        }
        (void)session_store->set_app_setting(
            "state_backup_path", absolute.string());
        state_backup_note_ = "状态备份目录已设置为 " +
                             absolute.string();
        status = state_backup_note_;
        request_frame();
        return true;
    }

    void start_state_backup() {
        if (state_backup_busy_.load() || !session_store) {
            return;
        }
        if (busy_ || git_backup_busy_.load() ||
            snapshot_busy_.load() || recovery_busy_.load() ||
            path_picker_busy_.load()) {
            state_backup_note_ =
                "当前有任务或其他备份操作，完成后再备份状态";
            request_frame();
            return;
        }
        const std::string destination = state_backup_path();
        if (destination.empty()) {
            state_backup_note_ = "请先设置状态备份目录";
            request_frame();
            return;
        }
        if (state_backup_thread_.joinable()) {
            state_backup_thread_.join();
        }
        state_backup_busy_.store(true);
        state_backup_note_ = "正在备份景状态…";
        request_frame();
        const std::string source = session_store->root().string();
        const std::uint64_t turn_anchor_seq =
            session_store->newest_entry_id();
        const std::uint64_t turn_start_seq = turn_start_seq_;
        state_backup_thread_ = std::jthread(
            [this, source, destination,
             turn_anchor_seq, turn_start_seq](std::stop_token) {
                StateBackupOutcome outcome;
                outcome.turn_anchor_seq = turn_anchor_seq;
                outcome.turn_start_seq = turn_start_seq;
                try {
                    const auto result =
                        jing::create_state_backup(source,
                                                  destination);
                    if (result) {
                        outcome.ok = true;
                        outcome.path = result->path;
                    } else {
                        outcome.message = result.error();
                    }
                } catch (const std::exception &error) {
                    outcome.message = error.what();
                } catch (...) {
                    outcome.message = "状态备份发生未知错误";
                }
                {
                    std::lock_guard lock(state_backup_mutex_);
                    state_backup_result_ = std::move(outcome);
                }
                wake_ui();
            });
    }

    void apply_state_backup_outcome(
        const StateBackupOutcome &outcome) {
        state_backup_busy_.store(false);
        if (!outcome.ok) {
            state_backup_note_ = truncate_text(
                "状态备份失败: " + outcome.message, 120);
            status = "状态备份失败";
            request_frame();
            return;
        }
        const std::string source =
            session_store ? session_store->root().string() : "";
        const std::string name =
            std::filesystem::path(outcome.path).filename().string();
        if (session_store) {
            const std::string session_id =
                session_store->current_id();
            const auto backup_id = session_store->add_backup_record(
                "state", outcome.path, source, name,
                "selective state backup",
                session_id,
                outcome.turn_anchor_seq, "manual");
            if (backup_id) {
                link_turn_backup(*backup_id, session_id,
                                 outcome.turn_anchor_seq,
                                 outcome.turn_start_seq);
            }
            if (state_retention_enabled() && backup_jobs) {
                (void)backup_jobs->submit_state_retention();
            }
        }
        state_backup_note_ =
            "状态备份完成: " + outcome.path;
        status = "状态备份完成";
        request_frame();
    }

    void apply_path_picker_result(const PathPickerResult &result) {
        path_picker_busy_.store(false);
        if (result.path.empty()) {
            status = "已取消选择目录";
            request_frame();
            return;
        }
        switch (result.target) {
            case PathPickerTarget::workspace:
                (void)set_workspace_root_path(result.path);
                break;
            case PathPickerTarget::git_backup:
                (void)set_git_backup_path(result.path);
                break;
            case PathPickerTarget::recovery_export:
                start_recovery_export(result.path);
                break;
            case PathPickerTarget::state_backup:
                (void)set_state_backup_path(result.path);
                break;
        }
    }

    bool git_backup_enabled() const {
        return session_store &&
               session_store->app_setting("git_backup_enabled")
                       .value_or("0") == "1";
    }

    bool btrfs_snapshot_enabled() const {
        return session_store &&
               session_store
                       ->app_setting("btrfs_snapshot_enabled")
                       .value_or("0") == "1";
    }

    void toggle_btrfs_snapshot_enabled() {
        if (!session_store) {
            return;
        }
        const bool enabled = !btrfs_snapshot_enabled();
        (void)session_store->set_app_setting(
            "btrfs_snapshot_enabled", enabled ? "1" : "0");
        snapshot_note_ = enabled
                             ? "每轮结束自动创建 btrfs 快照已开启"
                             : "每轮结束自动创建 btrfs 快照已关闭";
        request_frame();
    }

    bool helper_auth_cache_enabled() const {
        return session_store &&
               session_store
                       ->app_setting(
                           "btrfs_helper_authorization_cache")
                       .value_or("0") == "1";
    }

    void toggle_helper_auth_cache() {
        if (!session_store) {
            return;
        }
        const bool enabled = !helper_auth_cache_enabled();
        (void)session_store->set_app_setting(
            "btrfs_helper_authorization_cache",
            enabled ? "1" : "0");
        if (!enabled) {
            if (auto stopped = jing::shutdown_backup_helper();
                !stopped) {
                helper_auth_note_ =
                    "缓存已关闭；服务关闭提示: " + stopped.error();
            } else {
                helper_auth_note_ = "备份授权缓存已关闭";
            }
        } else {
            helper_auth_note_ =
                "缓存已开启：下一次 btrfs 操作会请求一次授权，"
                "之后 30 分钟内免重复授权";
        }
        request_frame();
    }

    bool state_retention_enabled() const {
        return session_store &&
               session_store
                       ->app_setting("state_retention_enabled")
                       .value_or(std::string("1")) != "0";
    }

    void toggle_state_retention() {
        if (!session_store) {
            return;
        }
        const bool enabled = !state_retention_enabled();
        (void)session_store->set_app_setting(
            "state_retention_enabled", enabled ? "1" : "0");
        if (enabled && backup_jobs) {
            (void)backup_jobs->submit_state_retention();
        }
        state_backup_note_ =
            enabled
                ? "状态备份自动保留已开启，已排队清理旧备份"
                : "状态备份自动保留已关闭";
        request_frame();
    }

    bool git_history_retention_enabled() const {
        return session_store &&
               session_store
                       ->app_setting(
                           "git_history_retention_enabled")
                       .value_or(std::string("1")) != "0";
    }

    void toggle_git_history_retention() {
        if (!session_store) {
            return;
        }
        const bool enabled = !git_history_retention_enabled();
        (void)session_store->set_app_setting(
            "git_history_retention_enabled",
            enabled ? "1" : "0");
        backup_note_ =
            enabled
                ? "Git 历史轮换已开启：下一次 Git 备份或重启后执行"
                : "Git 历史轮换已关闭";
        request_frame();
    }

    std::string backup_source_path() const {
        if (session_store) {
            if (const auto saved =
                    session_store->app_setting("backup_source");
                saved && !saved->empty()) {
                return *saved;
            }
        }
        if (agent) {
            return agent->workspace_root().string();
        }
        return {};
    }

    void toggle_git_backup_enabled() {
        if (!session_store) {
            return;
        }
        const bool enabled = !git_backup_enabled();
        (void)session_store->set_app_setting(
            "git_backup_enabled", enabled ? "1" : "0");
        backup_note_ = enabled ? "自动 Git 备份已开启"
                               : "自动 Git 备份已关闭";
        request_frame();
    }

    void start_git_backup(bool announce = true,
                          bool automatic = false) {
        if (git_backup_busy_.load() || !session_store || busy_) {
            return;
        }
        const std::string source = backup_source_path();
        const std::string target =
            session_store->app_setting("git_backup_path")
                .value_or(std::string{});
        const std::string session_id = session_store->current_id();
        if (source.empty() || target.empty()) {
            backup_note_ = "请先设置 Git 备份目录";
            if (announce) {
                status = backup_note_;
            }
            request_frame();
            return;
        }
        if (jing::path_is_within(source, target)) {
            backup_note_ = "Git 备份目录不能位于备份范围内";
            if (announce) {
                status = backup_note_;
            }
            request_frame();
            return;
        }
        if (automatic) {
            std::string space_message;
            if (!backup_space_available(target, space_message)) {
                backup_note_ = space_message;
                request_frame();
                return;
            }
        }
        if (git_backup_thread_.joinable()) {
            git_backup_thread_.join();
        }
        git_backup_busy_.store(true);
        {
            std::lock_guard lock(git_backup_mutex_);
            git_backup_result_.reset();
        }
        backup_note_ = "正在创建 Git 备份…";
        if (announce) {
            status = backup_note_;
        }
        request_frame();
        const std::string message =
            "jing backup " +
            std::to_string(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now()
                    .time_since_epoch())
                    .count());
        const std::uint64_t turn_anchor_seq =
            session_store->newest_entry_id();
        const std::uint64_t turn_start_seq = turn_start_seq_;
        git_backup_thread_ = std::jthread(
            [this, source, target, message,
             session_id, turn_anchor_seq, turn_start_seq,
             automatic](std::stop_token) {
                GitBackupOutcome outcome;
                outcome.source = source;
                outcome.target = target;
                outcome.message = message;
                outcome.session_id = session_id;
                outcome.turn_anchor_seq = turn_anchor_seq;
                outcome.turn_start_seq = turn_start_seq;
                outcome.origin =
                    automatic ? "auto" : "manual";
                try {
                    const auto result = jing::create_git_backup(
                        source, target, message);
                    if (result) {
                        outcome.ok = true;
                        outcome.changed = result->changed;
                        outcome.commit = result->commit;
                    } else {
                        outcome.error = result.error();
                    }
                } catch (const std::exception &error) {
                    outcome.error = error.what();
                } catch (...) {
                    outcome.error = "Git 备份发生未知错误";
                }
                {
                    std::lock_guard lock(git_backup_mutex_);
                    git_backup_result_ = std::move(outcome);
                }
                wake_ui();
            });
    }

    void apply_git_backup_outcome(const GitBackupOutcome &outcome) {
        git_backup_busy_.store(false);
        if (!outcome.ok) {
            backup_note_ =
                truncate_text("Git 备份失败: " + outcome.error, 120);
            status = "Git 备份失败";
            request_frame();
            return;
        }
        const std::string short_commit = outcome.commit.substr(
            0, std::min<std::size_t>(outcome.commit.size(), 12));
        if (session_store) {
            const auto latest =
                session_store->latest_backup("git");
            std::optional<std::uint64_t> backup_id;
            if (!latest || latest->ref != outcome.commit) {
                backup_id = session_store->add_backup_record(
                    "git", outcome.target, outcome.source,
                    outcome.commit, outcome.message,
                    outcome.session_id,
                    outcome.turn_anchor_seq, outcome.origin);
            } else {
                backup_id = latest->id;
            }
            if (backup_id) {
                link_turn_backup(*backup_id, outcome.session_id,
                                 outcome.turn_anchor_seq,
                                 outcome.turn_start_seq);
            }
            if (backup_jobs) {
                (void)backup_jobs->submit_git_history_retention();
            }
        }
        backup_note_ =
            "Git 备份完成 · " + short_commit +
            (outcome.changed ? std::string{} : "（无变化）");
        status = "Git 备份完成";
        request_frame();
    }

    std::filesystem::path snapshot_root_path() const {
        if (!session_store) {
            return {};
        }
        return session_store->root() / "snapshots";
    }

    std::vector<std::string> snapshot_names() const {
        std::vector<std::string> names;
        if (!session_store) {
            return names;
        }
        std::error_code error;
        const auto root = snapshot_root_path();
        if (!std::filesystem::is_directory(root, error) || error) {
            return names;
        }
        for (std::filesystem::directory_iterator iterator(
                 root, error),
             end;
             !error && iterator != end; iterator.increment(error)) {
            const std::string name =
                iterator->path().filename().string();
            if (!name.starts_with("jing-")) {
                continue;
            }
            if (iterator->is_directory(error) && !error) {
                names.push_back(name);
            }
        }
        std::sort(names.begin(), names.end(),
                  std::greater<std::string>());
        return names;
    }

    void link_turn_backup(std::uint64_t backup_id,
                          std::string_view session_id,
                          std::uint64_t turn_anchor_seq,
                          std::uint64_t turn_start_seq = 0) {
        if (!session_store || backup_id == 0 ||
            session_id.empty()) {
            return;
        }
        const auto operations =
            session_store->operations_in_current_turn(
                session_id, turn_anchor_seq, turn_start_seq);
        if (!operations.empty()) {
            for (const auto &operation : operations) {
                (void)session_store->link_backup(
                    session_id, operation.call_id, backup_id,
                    "turn_backup");
            }
            return;
        }
        const auto operation = session_store->latest_operation(
            session_id, turn_anchor_seq);
        if (operation) {
            (void)session_store->link_backup(
                session_id, operation->call_id, backup_id,
                "turn_backup");
        }
    }

    bool snapshot_retention_enabled() const {
        if (!session_store) {
            return false;
        }
        return session_store
                   ->app_setting("btrfs_retention_enabled")
                   .value_or(std::string("1")) != "0";
    }

    std::vector<std::string>
    snapshot_prune_candidates() const {
        std::vector<jing::SnapshotRetentionEntry> entries;
        if (!session_store) {
            return {};
        }
        std::error_code error;
        const auto root = snapshot_root_path();
        if (!std::filesystem::is_directory(root, error) || error) {
            return {};
        }
        for (const std::string &name : snapshot_names()) {
            if (!name.starts_with("jing-auto-") &&
                !name.starts_with("jing-pre-restore-")) {
                continue;
            }
            struct stat status {};
            const auto path = root / name;
            if (::stat(path.c_str(), &status) != 0) {
                continue;
            }
            entries.push_back({name, status.st_mtime});
        }
        return jing::snapshot_retention_candidates(
            entries, std::time(nullptr));
    }

    bool helper_supports_snapshot_prune(
        const std::string &helper) const {
        auto result = jing::run_process({helper, "--help"});
        return result && result->exit_code == 0 &&
               result->output.find("snapshot-prune") !=
                   std::string::npos;
    }

    static std::uint64_t filesystem_free_bytes(
        std::filesystem::path path) {
        std::error_code error;
        while (!path.empty() &&
               !std::filesystem::exists(path, error)) {
            error.clear();
            const auto parent = path.parent_path();
            if (parent == path) {
                return 0;
            }
            path = parent;
        }
        if (path.empty() || error) {
            return 0;
        }
        struct statvfs status {};
        if (::statvfs(path.c_str(), &status) != 0) {
            return 0;
        }
        return static_cast<std::uint64_t>(status.f_bavail) *
               static_cast<std::uint64_t>(status.f_frsize);
    }

    bool backup_space_available(
        const std::filesystem::path &path,
        std::string &message) const {
        constexpr std::uint64_t minimum_free = 256ull * 1024ull * 1024ull;
        const std::uint64_t free = filesystem_free_bytes(path);
        if (free == 0 || free >= minimum_free) {
            return true;
        }
        const std::uint64_t free_mib = free / (1024ull * 1024ull);
        message = "备份目标剩余空间不足（" +
                  std::to_string(free_mib) +
                  " MiB，至少需要 256 MiB）；已跳过自动备份";
        return false;
    }

    std::size_t auto_snapshot_count() const {
        std::size_t count = 0;
        for (const std::string &name : snapshot_names()) {
            if (name.starts_with("jing-auto-")) {
                ++count;
            }
        }
        return count;
    }

    std::size_t auto_snapshot_cap() const {
        if (!session_store) {
            return 64;
        }
        const auto setting =
            session_store->app_setting("btrfs_auto_snapshot_cap");
        if (!setting) {
            return 64;
        }
        try {
            const auto value = std::stoull(*setting);
            return value == 0 ? 64 : static_cast<std::size_t>(value);
        } catch (...) {
            return 64;
        }
    }

    std::time_t latest_auto_snapshot_time() const {
        std::time_t latest = 0;
        std::error_code error;
        const auto root = snapshot_root_path();
        if (!std::filesystem::is_directory(root, error) || error) {
            return 0;
        }
        for (const std::string &name : snapshot_names()) {
            if (!name.starts_with("jing-auto-")) {
                continue;
            }
            struct stat status {};
            if (::stat((root / name).c_str(), &status) == 0) {
                latest = std::max(latest, status.st_mtime);
            }
        }
        return latest;
    }

    std::time_t auto_snapshot_min_interval() const {
        if (!session_store) {
            return 300;
        }
        const auto setting = session_store->app_setting(
            "btrfs_auto_min_interval_seconds");
        if (!setting) {
            return 300;
        }
        try {
            return static_cast<std::time_t>(
                std::stoll(*setting));
        } catch (...) {
            return 300;
        }
    }

    void start_snapshot_operation(SnapshotOperation operation,
                                  std::string snapshot_name = {},
                                  bool automatic = false) {
        if (snapshot_busy_.load() || !session_store || busy_) {
            return;
        }
        const std::string source = backup_source_path();
        if (source.empty()) {
            snapshot_note_ = "没有可用的快照源";
            request_frame();
            return;
        }
        if (operation == SnapshotOperation::create &&
            !jing::is_btrfs_subvolume_root(source)) {
            snapshot_note_ =
                "工作区尚不是 btrfs 子卷，请先初始化";
            request_frame();
            return;
        }
        auto helper = resolve_backup_helper();
        if (!helper) {
            snapshot_note_ = helper.error();
            request_frame();
            return;
        }
        const std::string pkexec = pkexec_program();
        if (pkexec.empty()) {
            snapshot_note_ = "未找到 pkexec";
            request_frame();
            return;
        }
        const auto helper_config =
            make_backup_agent_config(*session_store, source);
        const bool retention =
            snapshot_retention_enabled();
        const bool can_prune =
            operation == SnapshotOperation::create && retention &&
            helper_supports_snapshot_prune(*helper);
        if (operation == SnapshotOperation::create && automatic) {
            std::string space_message;
            if (!backup_space_available(source, space_message)) {
                snapshot_note_ = space_message;
                request_frame();
                return;
            }
            if (retention && !can_prune &&
                auto_snapshot_count() >= auto_snapshot_cap()) {
                snapshot_note_ =
                    "自动快照已达保留上限；请更新 root helper "
                    "以启用自动清理";
                request_frame();
                return;
            }
            const std::time_t interval =
                auto_snapshot_min_interval();
            if (interval > 0) {
                const std::time_t now = std::time(nullptr);
                const std::time_t latest =
                    latest_auto_snapshot_time();
                if (latest > 0 && now >= latest &&
                    now - latest < interval) {
                    snapshot_note_ =
                        "自动快照间隔未到，已跳过本次快照";
                    request_frame();
                    return;
                }
            }
        }
        std::vector<std::string> arguments;
        std::vector<std::string> prune_names;
        switch (operation) {
            case SnapshotOperation::initialize_subvolume:
                arguments.push_back("ensure-subvolume");
                arguments.push_back(source);
                break;
            case SnapshotOperation::create:
                if (can_prune) {
                    auto prune =
                        snapshot_prune_candidates();
                    if (!prune.empty()) {
                        prune_names = prune;
                        arguments.push_back("snapshot-prune");
                        arguments.push_back(source);
                        arguments.push_back(
                            snapshot_root_path().string());
                        arguments.push_back(
                            automatic ? "auto" : "manual");
                        arguments.insert(
                            arguments.end(), prune.begin(),
                            prune.end());
                        break;
                    }
                }
                arguments.push_back("snapshot");
                arguments.push_back(source);
                arguments.push_back(
                    snapshot_root_path().string());
                arguments.push_back(automatic ? "auto" : "manual");
                break;
            case SnapshotOperation::remove:
                if (snapshot_name.empty()) {
                    return;
                }
                arguments.push_back("delete");
                arguments.push_back(
                    snapshot_root_path().string());
                arguments.push_back(snapshot_name);
                break;
        }
        if (snapshot_thread_.joinable()) {
            snapshot_thread_.join();
        }
        snapshot_busy_.store(true);
        {
            std::lock_guard lock(snapshot_mutex_);
            snapshot_result_.reset();
        }
        snapshot_note_ = "等待 Polkit 授权…";
        if (helper_config.helper_service) {
            snapshot_note_ = "正在执行 btrfs 快照操作…";
        }
        request_frame();
        const std::uint64_t turn_anchor_seq =
            session_store->newest_entry_id();
        const std::uint64_t turn_start_seq = turn_start_seq_;
        snapshot_thread_ = std::jthread(
            [this, operation, arguments, source, helper_config,
             snapshot_name, turn_anchor_seq, turn_start_seq,
             automatic, prune_names](std::stop_token) {
                SnapshotOutcome outcome;
                outcome.operation = operation;
                outcome.source = source;
                outcome.snapshot = snapshot_name;
                outcome.turn_anchor_seq = turn_anchor_seq;
                outcome.turn_start_seq = turn_start_seq;
                outcome.origin =
                    automatic ? "auto" : "manual";
                try {
                    const auto result =
                        jing::run_backup_helper(helper_config,
                                                arguments);
                    if (!result) {
                        outcome.message = result.error();
                    } else {
                        const std::string output =
                            trim_copy(result->output);
                        if (result->exit_code == 0) {
                            outcome.ok = true;
                            if (operation ==
                                    SnapshotOperation::create &&
                                !output.empty()) {
                                std::string first_line = output;
                                if (const auto newline =
                                        first_line.find('\n');
                                    newline != std::string::npos) {
                                    first_line.resize(newline);
                                }
                                outcome.snapshot =
                                    trim_copy(first_line);
                            }
                            if (operation ==
                                    SnapshotOperation::create &&
                                !prune_names.empty()) {
                                std::vector<std::string> failed;
                                std::size_t line_begin = 0;
                                while (line_begin < output.size()) {
                                    std::size_t line_end =
                                        output.find('\n', line_begin);
                                    if (line_end ==
                                        std::string::npos) {
                                        line_end = output.size();
                                    }
                                    const std::string line =
                                        output.substr(
                                            line_begin,
                                            line_end - line_begin);
                                    line_begin = line_end + 1;
                                    if (line.starts_with(
                                            "prune-failed ")) {
                                        failed.push_back(line);
                                    }
                                }
                                for (const auto &name : prune_names) {
                                    bool was_failed = false;
                                    for (const auto &line : failed) {
                                        if (line.find(name) !=
                                            std::string::npos) {
                                            was_failed = true;
                                            break;
                                        }
                                    }
                                    if (!was_failed) {
                                        outcome.pruned.push_back(name);
                                    }
                                }
                            }
                        } else if (!output.empty()) {
                            outcome.message = output;
                        } else {
                            outcome.message =
                                "Polkit 授权取消或操作失败";
                        }
                    }
                } catch (const std::exception &error) {
                    outcome.message = error.what();
                } catch (...) {
                    outcome.message = "快照操作发生未知错误";
                }
                {
                    std::lock_guard lock(snapshot_mutex_);
                    snapshot_result_ = std::move(outcome);
                }
                wake_ui();
            });
    }

    void apply_snapshot_outcome(const SnapshotOutcome &outcome) {
        snapshot_busy_.store(false);
        if (!outcome.ok) {
            snapshot_note_ =
                truncate_text("快照操作失败: " + outcome.message, 120);
            status = "快照操作失败";
            request_frame();
            return;
        }
        switch (outcome.operation) {
            case SnapshotOperation::initialize_subvolume: {
                snapshot_note_ = "工作区已初始化为 btrfs 子卷";
                if (agent &&
                    agent->workspace_root().string() ==
                        outcome.source) {
                    std::error_code error;
                    std::filesystem::current_path(
                        outcome.source, error);
                    if (error) {
                        snapshot_note_ +=
                            "（但无法切换当前目录）";
                    }
                }
                status = "工作区 btrfs 子卷已初始化";
                break;
            }
            case SnapshotOperation::create: {
                const std::string name =
                    std::filesystem::path(outcome.snapshot)
                        .filename()
                        .string();
                snapshot_note_ =
                    "快照已创建: " +
                    (name.empty() ? outcome.snapshot : name);
                if (session_store && !outcome.snapshot.empty()) {
                    const std::string session_id =
                        session_store->current_id();
                    const auto backup_id =
                        session_store->add_backup_record(
                        "btrfs", outcome.snapshot, outcome.source,
                        name, "btrfs snapshot",
                        session_id,
                        outcome.turn_anchor_seq, outcome.origin);
            if (backup_id) {
                link_turn_backup(*backup_id, session_id,
                                 outcome.turn_anchor_seq,
                                 outcome.turn_start_seq);
            }
        }
                if (session_store) {
                    for (const std::string &pruned :
                         outcome.pruned) {
                        for (const auto &backup :
                             session_store->recent_backups(512)) {
                            if (backup.kind == "btrfs" &&
                                backup.ref == pruned &&
                                backup.deleted_at == 0) {
                                (void)session_store
                                    ->mark_backup_deleted(
                                        backup.id, "retention");
                                break;
                            }
                        }
                    }
                }
                status = "btrfs 快照已创建";
                break;
            }
            case SnapshotOperation::remove:
                if (session_store) {
                    for (const auto &backup :
                         session_store->recent_backups(512)) {
                        if (backup.kind == "btrfs" &&
                            backup.ref == outcome.snapshot &&
                            backup.deleted_at == 0) {
                            (void)session_store->mark_backup_deleted(
                                backup.id, "settings-delete");
                            break;
                        }
                    }
                }
                snapshot_note_ =
                    "快照已删除: " + outcome.snapshot;
                status = "btrfs 快照已删除";
                break;
        }
        snapshot_delete_pending_.clear();
        request_frame();
    }

    std::vector<jing::BackupInfo> recovery_backups() const {
        std::vector<jing::BackupInfo> result;
        if (!session_store) {
            return result;
        }
        for (auto &backup : session_store->recent_backups(64)) {
            std::error_code error;
            if (backup.kind == "git") {
                if (!std::filesystem::is_regular_file(
                        std::filesystem::path(backup.target) / "HEAD",
                        error) ||
                    error) {
                    continue;
                }
            } else if (backup.kind == "btrfs") {
                if (!std::filesystem::is_directory(backup.target,
                                                   error) ||
                    error) {
                    continue;
                }
            } else {
                continue;
            }
            result.push_back(std::move(backup));
        }
        return result;
    }

    void start_recovery_compare(const jing::BackupInfo &backup) {
        if (recovery_busy_.load()) {
            return;
        }
        if (recovery_thread_.joinable()) {
            recovery_thread_.join();
        }
        recovery_backup_ = backup;
        recovery_files_.clear();
        recovery_selected_.clear();
        recovery_scroll_ = 0;
        recovery_note_ = "正在读取备份差异…";
        recovery_busy_.store(true);
        request_frame();
        const std::string destination = backup_source_path();
        recovery_thread_ = std::jthread(
            [this, backup, destination](std::stop_token) {
                RecoveryOutcome outcome;
                outcome.task = RecoveryTask::compare;
                if (destination.empty()) {
                    outcome.message = "没有可用的恢复目标";
                } else if (backup.kind == "git") {
                    auto files = jing::git_changed_files(
                        backup.target, destination, backup.ref);
                    if (files) {
                        outcome.ok = true;
                        outcome.files_ready = true;
                        outcome.files = std::move(*files);
                    } else {
                        outcome.message = files.error();
                    }
                } else if (backup.kind == "btrfs") {
                    auto files = jing::snapshot_changed_files(
                        backup.target, destination);
                    if (files) {
                        outcome.ok = true;
                        outcome.files_ready = true;
                        outcome.files = std::move(*files);
                    } else {
                        outcome.message = files.error();
                    }
                } else {
                    outcome.message = "不支持的备份类型";
                }
                {
                    std::lock_guard lock(recovery_mutex_);
                    recovery_result_ = std::move(outcome);
                }
                wake_ui();
            });
    }

    void start_recovery_restore(bool all) {
        if (recovery_busy_.load() || !recovery_backup_ ||
            !session_store) {
            return;
        }
        if (busy_) {
            recovery_note_ =
                "当前任务运行中，完成后再恢复";
            request_frame();
            return;
        }
        if (git_backup_busy_.load() || snapshot_busy_.load() ||
            path_picker_busy_.load()) {
            recovery_note_ =
                "其他备份操作进行中，完成后再恢复";
            request_frame();
            return;
        }
        const jing::BackupInfo backup = *recovery_backup_;
        std::vector<std::string> paths;
        if (!all) {
            for (std::size_t index = 0;
                 index < recovery_files_.size() &&
                 index < recovery_selected_.size();
                 ++index) {
                if (recovery_selected_[index] != 0) {
                    paths.push_back(recovery_files_[index].path);
                }
            }
            if (paths.empty()) {
                recovery_note_ = "请先勾选要恢复的文件";
                request_frame();
                return;
            }
        }
        const std::string destination = backup_source_path();
        if (destination.empty()) {
            recovery_note_ = "没有可用的恢复目标";
            request_frame();
            return;
        }
        std::vector<std::string> pre_restore_helper;
        jing::BackupAgentConfig pre_restore_config;
        if (backup.kind == "btrfs") {
            if (!jing::is_btrfs_subvolume_root(destination)) {
                recovery_note_ =
                    "当前工作区不是 btrfs 子卷，无法创建恢复前快照";
                request_frame();
                return;
            }
            auto helper = resolve_backup_helper();
            if (!helper) {
                recovery_note_ = helper.error();
                request_frame();
                return;
            }
            const std::string pkexec = pkexec_program();
            if (pkexec.empty()) {
                recovery_note_ = "未找到 pkexec";
                request_frame();
                return;
            }
            pre_restore_config = make_backup_agent_config(
                *session_store, destination);
            pre_restore_helper = {
                "snapshot", destination,
                snapshot_root_path().string(), "pre-restore"};
        } else if (backup.kind != "git") {
            recovery_note_ = "不支持的备份类型";
            request_frame();
            return;
        }

        if (recovery_thread_.joinable()) {
            recovery_thread_.join();
        }
        const std::int64_t now =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now()
                    .time_since_epoch())
                .count();
        const std::string call_id =
            "restore-" + std::to_string(now) + "-" +
            std::to_string(++recovery_operation_counter_);
        std::string selected_paths;
        for (const std::string &path : paths) {
            if (!selected_paths.empty()) {
                selected_paths.push_back('\n');
            }
            selected_paths += path;
        }
        std::error_code cwd_error;
        const auto cwd =
            std::filesystem::current_path(cwd_error);
        if (!session_store->begin_operation(
                call_id, "restore",
                "restore " + backup.kind + " " + backup.ref +
                    (all ? " all" : " selected"),
                all ? std::string("all") : selected_paths,
                destination,
                cwd_error ? std::string{} : cwd.string(), 0)) {
            recovery_note_ = "无法记录恢复操作";
            request_frame();
            return;
        }
        const std::string pre_restore_message =
            "pre-restore " + std::to_string(now);
        recovery_busy_.store(true);
        recovery_note_ =
            "正在恢复（先创建恢复前安全备份）…";
        request_frame();
        recovery_thread_ = std::jthread(
            [this, backup, destination, paths, all,
             pre_restore_helper, pre_restore_config, call_id,
             pre_restore_message](std::stop_token) {
                RecoveryOutcome outcome;
                outcome.task = RecoveryTask::restore;
                outcome.operation_call_id = call_id;
                outcome.restore_backup_id = backup.id;
                bool pre_restore_ok = false;
                if (backup.kind == "git") {
                    std::error_code error;
                    if (!std::filesystem::is_regular_file(
                            std::filesystem::path(backup.target) /
                                "HEAD",
                            error) ||
                        error) {
                        outcome.message = "Git 备份库不存在";
                    } else {
                        const auto pre = jing::create_git_backup(
                            destination, backup.target,
                            pre_restore_message);
                        if (!pre) {
                            outcome.message = pre.error();
                        } else {
                            outcome.pre_restore_kind = "git";
                            outcome.pre_restore_source = destination;
                            outcome.pre_restore_target =
                                backup.target;
                            outcome.pre_restore_ref = pre->commit;
                            outcome.pre_restore_changed =
                                pre->changed;
                            pre_restore_ok = true;
                        }
                    }
                } else if (backup.kind == "btrfs") {
                    const auto pre =
                        jing::run_backup_helper(
                            pre_restore_config,
                            pre_restore_helper);
                    if (!pre) {
                        outcome.message = pre.error();
                    } else if (pre->exit_code != 0) {
                        const std::string output =
                            trim_copy(pre->output);
                        outcome.message =
                            output.empty()
                                ? "Polkit 授权取消或恢复前快照失败"
                                : output;
                    } else {
                        const std::string created =
                            trim_copy(pre->output);
                        if (created.empty()) {
                            outcome.message =
                                "恢复前快照未返回路径";
                        } else {
                            outcome.pre_restore_kind = "btrfs";
                            outcome.pre_restore_source = destination;
                            outcome.pre_restore_target = created;
                            outcome.pre_restore_ref =
                                std::filesystem::path(created)
                                    .filename()
                                    .string();
                            outcome.pre_restore_changed = true;
                            pre_restore_ok = true;
                        }
                    }
                }
                if (pre_restore_ok) {
                    std::expected<void, std::string> restored;
                    if (backup.kind == "git") {
                        restored = jing::restore_git_files(
                            backup.target, destination, backup.ref,
                            paths, all);
                    } else {
                        restored = jing::restore_snapshot_files(
                            backup.target, destination, paths, all);
                    }
                    if (!restored) {
                        outcome.message = restored.error();
                    } else {
                        outcome.ok = true;
                        outcome.message = all
                                              ? "已恢复全部备份文件"
                                              : "已恢复选中文件";
                        std::expected<
                            std::vector<jing::RecoveryFile>,
                            std::string>
                            files;
                        if (backup.kind == "git") {
                            files = jing::git_changed_files(
                                backup.target, destination,
                                backup.ref);
                        } else {
                            files = jing::snapshot_changed_files(
                                backup.target, destination);
                        }
                        if (files) {
                            outcome.files_ready = true;
                            outcome.files = std::move(*files);
                        }
                    }
                }
                {
                    std::lock_guard lock(recovery_mutex_);
                    recovery_result_ = std::move(outcome);
                }
                wake_ui();
            });
    }

    void start_recovery_export(const std::string &directory) {
        if (recovery_busy_.load() || !recovery_backup_ ||
            !session_store) {
            return;
        }
        if (directory.empty()) {
            recovery_note_ = "已取消选择导出目录";
            request_frame();
            return;
        }
        if (git_backup_busy_.load() || snapshot_busy_.load()) {
            recovery_note_ =
                "其他备份操作进行中，完成后再导出";
            request_frame();
            return;
        }
        if (recovery_thread_.joinable()) {
            recovery_thread_.join();
        }
        const jing::BackupInfo backup = *recovery_backup_;
        recovery_busy_.store(true);
        recovery_note_ = "正在导出离线恢复包…";
        request_frame();
        recovery_thread_ = std::jthread(
            [this, backup, directory](std::stop_token) {
                RecoveryOutcome outcome;
                outcome.task = RecoveryTask::export_offline;
                std::expected<jing::RecoveryExportResult, std::string>
                    exported =
                        std::unexpected(std::string("不支持的备份类型"));
                if (backup.kind == "git") {
                    exported = jing::export_git_bundle(
                        backup.target, backup.ref, directory);
                } else if (backup.kind == "btrfs") {
                    exported = jing::export_snapshot_copy(
                        backup.target, directory);
                }
                if (exported) {
                    outcome.ok = true;
                    outcome.exported_artifact =
                        exported->artifact;
                    outcome.restore_script =
                        exported->restore_script;
                } else {
                    outcome.message = exported.error();
                }
                {
                    std::lock_guard lock(recovery_mutex_);
                    recovery_result_ = std::move(outcome);
                }
                wake_ui();
            });
    }

    void apply_recovery_outcome(const RecoveryOutcome &outcome) {
        recovery_busy_.store(false);
        if (outcome.task == RecoveryTask::compare) {
            if (!outcome.ok) {
                recovery_files_.clear();
                recovery_selected_.clear();
                recovery_scroll_ = 0;
                recovery_note_ =
                    truncate_text("比较失败: " + outcome.message,
                                  120);
            } else {
                recovery_files_ = outcome.files;
                recovery_selected_.assign(
                    recovery_files_.size(), 0);
                recovery_scroll_ = 0;
                recovery_note_ =
                    recovery_files_.empty()
                        ? "当前工作区与备份一致"
                        : "共 " +
                              std::to_string(
                                  recovery_files_.size()) +
                              " 个差异；勾选后恢复";
            }
            request_frame();
            return;
        }
        if (outcome.task == RecoveryTask::export_offline) {
            if (outcome.ok) {
                recovery_note_ =
                    "离线恢复包已导出: " +
                    outcome.exported_artifact +
                    "；恢复脚本: " + outcome.restore_script;
                status = "离线恢复包已导出";
            } else {
                recovery_note_ = truncate_text(
                    "离线导出失败: " + outcome.message, 120);
                status = "离线导出失败";
            }
            request_frame();
            return;
        }

        if (session_store && !outcome.pre_restore_ref.empty()) {
            const bool record_pre_restore =
                outcome.pre_restore_kind == "btrfs" ||
                outcome.pre_restore_changed;
            if (record_pre_restore) {
                const auto pre_id = session_store->add_backup_record(
                    outcome.pre_restore_kind,
                    outcome.pre_restore_target,
                    outcome.pre_restore_source,
                    outcome.pre_restore_ref, "pre-restore",
                    session_store->current_id(),
                    session_store->newest_entry_id(),
                    "pre_restore");
                if (pre_id && !outcome.operation_call_id.empty()) {
                    (void)session_store->link_backup(
                        session_store->current_id(),
                        outcome.operation_call_id, *pre_id,
                        "pre_restore");
                }
            }
            if (outcome.ok && outcome.restore_backup_id != 0 &&
                !outcome.operation_call_id.empty()) {
                (void)session_store->link_backup(
                    session_store->current_id(),
                    outcome.operation_call_id,
                    outcome.restore_backup_id, "restored");
            }
        }
        if (outcome.files_ready) {
            recovery_files_ = outcome.files;
            recovery_selected_.assign(recovery_files_.size(), 0);
            recovery_scroll_ = 0;
        }
        if (!outcome.operation_call_id.empty() && session_store) {
            (void)session_store->finish_operation(
                outcome.operation_call_id, 0);
        }
        if (outcome.ok) {
            recovery_note_ =
                outcome.message + "；已创建恢复前安全备份";
            status = "恢复完成";
        } else {
            recovery_note_ =
                truncate_text("恢复失败: " + outcome.message, 120);
            status = "恢复失败";
        }
        request_frame();
    }

    void select_model_settings(std::string model, std::string effort) {
        if (busy_ || !agent || !session_store) {
            return;
        }
        if (is_kimi_model(model) && effort == "none") {
            effort = "low";
        }
        if (remote_session_mode()) {
            if (is_kimi_model(model)) {
                status = "远端会话暂不支持 Kimi 模型";
                model_menu_open_ = false;
                request_frame();
                return;
            }
            // 远端会话的 Agent 在服务端：设置发给服务端，等 response 或
            // state 回显再更新本地显示（不再发出去就不管）。
            model_menu_open_ = false;
            const long long request_id =
                remote_link_ && !remote_link_closed_
                    ? remote_link_->send_async(
                          {{"type", rpcmsg::kCmdSettingsSet},
                           {"model", model},
                           {"reasoning_effort", effort}})
                    : 0;
            if (request_id == 0) {
                status = "远端会话连接已断开，无法修改设置";
            } else {
                remote_settings_request_id_ = request_id;
                status = "正在切换模型设置…";
            }
            request_frame();
            return;
        }
        if (!session_store->set_model_settings(model, effort)) {
            status = "无法保存模型设置";
            request_frame();
            return;
        }
        agent->set_model(model);
        agent->set_reasoning_effort(effort);
        apply_model_provider(model);
        model_menu_open_ = false;
        status = "模型已切换为 " + model + " · 思考 " + effort;
        if (is_kimi_model(model) && kimi_api_key_.empty()) {
            status += " · 请在设置中填写 Kimi API key";
        }
        request_frame();
    }

    void select_permission_mode(jing::PermissionMode mode) {
        if (busy_ || !agent || !session_store) {
            return;
        }
        const std::string key(jing::permission_mode_key(mode));
        if (remote_session_mode()) {
            // 权限属于服务端 Agent：发给服务端，等 response/state 回显。
            permission_menu_open_ = false;
            const long long request_id =
                remote_link_ && !remote_link_closed_
                    ? remote_link_->send_async(
                          {{"type", rpcmsg::kCmdSettingsSet},
                           {"permission_mode", key}})
                    : 0;
            if (request_id == 0) {
                status = "远端会话连接已断开，无法修改权限";
            } else {
                remote_settings_request_id_ = request_id;
                status = "正在切换权限…";
            }
            request_frame();
            return;
        }
        if (!session_store->set_session_settings(
                agent->model(), agent->reasoning_effort(), key)) {
            status = "无法保存权限设置";
            request_frame();
            return;
        }
        agent->set_permission_mode(mode);
        permission_menu_open_ = false;
        status = "权限已切换为 " + permission_label(mode);
        request_frame();
    }

    std::string permission_label(jing::PermissionMode mode) const {
        const std::string_view key = jing::permission_mode_key(mode);
        for (std::size_t index = 0;
             index < kPermissionKeys.size(); ++index) {
            if (kPermissionKeys[index] == key) {
                return std::string(kPermissionLabels[index]);
            }
        }
        return std::string(key);
    }

    std::string reasoning_label(std::string_view effort) const {
        for (std::size_t index = 0;
             index < kReasoningEfforts.size(); ++index) {
            if (kReasoningEfforts[index] == effort) {
                return std::string(kReasoningLabels[index]);
            }
        }
        return std::string(effort);
    }

    void draw_input_editor(libliui::ui::Canvas &canvas,
                           const Theme &theme, const Rect &field) {
        (void)canvas.fill(field, 20.0f, ThemeColor::fill);
        if (input_focused_) {
            (void)canvas.stroke(field, 20.0f, 1.0f, ThemeColor::accent);
        }
        auto *layout = input_text_layout();
        if (!layout || !input_edit_) {
            return;
        }
        const std::string_view preedit = input_edit_->preedit();
        const std::size_t cursor = input_edit_->cursor();
        const auto text_style = canvas.text_style(
            TextRole::label, ThemeColor::text);
        if (!text_style) {
            return;
        }
        const auto font_metrics =
            canvas.base().text_metrics(*text_style);
        const float line_height =
            font_metrics && font_metrics->line_height > 0.0f
                ? font_metrics->line_height
                : 22.0f;
        const float ascent =
            font_metrics ? font_metrics->ascent : 0.0f;
        input_line_height_ = line_height;
        input_visible_lines_ = std::max<std::size_t>(
            1, static_cast<std::size_t>(
                   std::max(1.0f, field.height - 20.0f) /
                   line_height));
        const float inner_left = field.x + 14.0f;
        const float inner_width =
            std::max(1.0f, field.width - 28.0f);
        const float text_top = field.y + 10.0f;
        const auto layout_metrics =
            layout->measure(*input_edit_, TextRole::label, inner_width);
        const std::size_t line_count =
            layout_metrics ? layout_metrics->line_count : 0;
        const auto caret =
            layout->caret_rect(*input_edit_, TextRole::label, inner_width);
        std::size_t caret_line = 0;
        if (caret && line_count > 0) {
            caret_line = std::min(
                line_count - 1,
                static_cast<std::size_t>(
                    std::max(0.0f, caret->y) / line_height + 0.5f));
        }
        const std::size_t max_scroll =
            line_count > input_visible_lines_
                ? line_count - input_visible_lines_
                : 0;
        if (input_focused_) {
            if (caret_line < input_scroll_line_) {
                input_scroll_line_ = caret_line;
            } else if (caret_line >=
                       input_scroll_line_ + input_visible_lines_) {
                input_scroll_line_ =
                    caret_line - input_visible_lines_ + 1;
            }
        }
        input_scroll_line_ =
            std::min(input_scroll_line_, max_scroll);
        const float content_width =
            layout_metrics ? layout_metrics->width : 0.0f;
        const float max_scroll_x =
            std::max(0.0f, content_width - inner_width);
        if (input_focused_ && caret) {
            if (caret->x < input_scroll_x_) {
                input_scroll_x_ = caret->x;
            } else if (caret->x + 2.0f >
                       input_scroll_x_ + inner_width) {
                input_scroll_x_ =
                    caret->x + 2.0f - inner_width;
            }
        }
        input_scroll_x_ =
            std::clamp(input_scroll_x_, 0.0f, max_scroll_x);
        const float scroll_x = input_scroll_x_;
        const float scroll_y =
            static_cast<float>(input_scroll_line_) * line_height;
        (void)canvas.base().push_clip(
            Rect{field.x + 1.0f, field.y + 1.0f, field.width - 2.0f,
                 field.height - 2.0f});
        if (input_text().empty() && preedit.empty()) {
            const auto placeholder_style = canvas.text_style(
                TextRole::label, ThemeColor::faint);
            if (placeholder_style) {
                (void)canvas.base().draw_text(
                    inner_left, text_top + ascent, "说出你的愿望…",
                    *placeholder_style);
            }
        }
        if (input_focused_ && input_edit_->has_selection()) {
            const auto rects = layout->selection_rects(
                *input_edit_, TextRole::label, inner_width);
            if (rects) {
                const auto accent = theme.color(ThemeColor::accent);
                if (accent) {
                    libliui::core::Color selection = *accent;
                    selection.a = 0.25f;
                    for (const libliui::core::Rect &rect : *rects) {
                        (void)canvas.base().fill_rect(
                            Rect{inner_left - scroll_x + rect.x,
                                 text_top - scroll_y + rect.y,
                                 rect.width, rect.height},
                            selection, 0.0f);
                    }
                }
            }
        }
        std::string display(input_text());
        if (!preedit.empty()) {
            display.insert(cursor, preedit);
        }
        if (!display.empty()) {
            std::vector<libliui::core::TextRun> runs;
            const auto add_run = [&](std::size_t begin,
                                     std::size_t end,
                                     bool underline) {
                if (begin >= end) {
                    return;
                }
                libliui::core::TextRun run;
                run.text = std::string_view(display).substr(
                    begin, end - begin);
                run.style = *text_style;
                run.style.underline = underline;
                runs.push_back(run);
            };
            std::vector<std::pair<std::size_t, std::size_t>>
                hints;
            if (!preedit.empty()) {
                const std::size_t preedit_begin = cursor;
                const std::size_t preedit_size = preedit.size();
                for (const auto &hint :
                     input_edit_->preedit_hints()) {
                    const std::size_t start = preedit_begin +
                        std::min<std::size_t>(hint.start,
                                              preedit_size);
                    const std::size_t end = preedit_begin +
                        std::min<std::size_t>(hint.end,
                                              preedit_size);
                    if (start < end) {
                        hints.emplace_back(start, end);
                    }
                }
                const std::int32_t cursor_begin =
                    input_edit_->preedit_cursor();
                const std::int32_t cursor_end =
                    input_edit_->preedit_cursor_end();
                if (cursor_begin >= 0 &&
                    cursor_end > cursor_begin) {
                    const std::size_t start =
                        preedit_begin +
                        std::min<std::size_t>(
                            static_cast<std::size_t>(cursor_begin),
                            preedit_size);
                    const std::size_t end =
                        preedit_begin +
                        std::min<std::size_t>(
                            static_cast<std::size_t>(cursor_end),
                            preedit_size);
                    if (start < end) {
                        hints.emplace_back(start, end);
                    }
                }
            }
            std::sort(hints.begin(), hints.end());
            std::size_t position = 0;
            for (const auto &[start, end] : hints) {
                if (start > position) {
                    add_run(position, start, false);
                }
                add_run(std::max(position, start), end, true);
                position = std::max(position, end);
            }
            add_run(position, display.size(), false);
            const std::span<const libliui::core::TextRun> run_span(
                runs.data(), runs.size());
            (void)libliui::core::draw_text_runs(
                canvas.base(), inner_left - scroll_x,
                text_top - scroll_y,
                run_span, inner_width);
        }
        if (input_focused_ && caret) {
            const float caret_x =
                inner_left - scroll_x + caret->x;
            const float caret_y = text_top - scroll_y + caret->y;
            input_caret_rect_ =
                Rect{caret_x, caret_y, 2.0f,
                     std::max(1.0f, caret->height)};
            (void)canvas.fill(
                Rect{caret_x, caret_y + 2.0f, 2.0f,
                     std::max(1.0f, caret->height - 4.0f)},
                1.0f, ThemeColor::accent);
        }
        (void)canvas.base().pop_clip();
    }

    void draw_model_menu(libliui::ui::Canvas &canvas) {
        const std::vector<std::string> models = available_models();
        const std::size_t model_count = models.size();
        const Rect menu = model_menu_rect(model_count);
        (void)canvas.fill(menu, 12.0f, ThemeColor::elevated);
        (void)canvas.stroke(menu, 12.0f, 1.0f, ThemeColor::border);
        (void)canvas.draw_text(menu.x + 14.0f, menu.y + 25.0f, "模型",
                               TextRole::label, ThemeColor::text_dim);
        const std::string current_model =
            agent ? agent->model() : default_model;
        for (std::size_t index = 0; index < model_count;
             ++index) {
            const Rect row = model_menu_model_row_rect(
                static_cast<int>(index), model_count);
            const bool selected = current_model == models[index];
            if (selected) {
                (void)canvas.fill(row, 8.0f, ThemeColor::surface);
            }
            std::string label = models[index];
            if (model_supports_image_hint(models[index])) {
                if (label.size() > 26) {
                    label = label.substr(0, 25) + "…";
                }
                (void)canvas.draw_text(
                    row.x + row.width - 38.0f, row.y + 19.0f,
                    "视觉", TextRole::label, ThemeColor::text_dim);
            } else if (label.size() > 32) {
                label = label.substr(0, 31) + "…";
            }
            (void)canvas.draw_text(
                row.x + 10.0f, row.y + 20.0f,
                label, TextRole::body,
                selected ? ThemeColor::accent : ThemeColor::text);
        }
        (void)canvas.draw_text(
            menu.x + 14.0f,
            menu.y + model_menu_effort_label_baseline(model_count),
            "思考强度", TextRole::label, ThemeColor::text_dim);
        const std::string current_effort =
            agent ? agent->reasoning_effort()
                  : default_reasoning_effort;
        for (std::size_t index = 0; index < kReasoningEfforts.size();
             ++index) {
            const Rect row = model_menu_effort_row_rect(
                static_cast<int>(index), model_count);
            const bool selected =
                current_effort == kReasoningEfforts[index];
            if (selected) {
                (void)canvas.fill(row, 8.0f, ThemeColor::surface);
            }
            (void)canvas.draw_text(
                row.x + 10.0f, row.y + 20.0f,
                std::string(kReasoningLabels[index]) + " (" +
                    std::string(kReasoningEfforts[index]) + ")",
                TextRole::body,
                selected ? ThemeColor::accent : ThemeColor::text);
        }
    }

    void draw_permission_menu(libliui::ui::Canvas &canvas) {
        const Rect menu = permission_menu_rect();
        (void)canvas.fill(menu, 12.0f, ThemeColor::elevated);
        (void)canvas.stroke(menu, 12.0f, 1.0f, ThemeColor::border);
        (void)canvas.draw_text(menu.x + 14.0f, menu.y + 25.0f, "权限",
                               TextRole::label, ThemeColor::text_dim);
        const jing::PermissionMode current =
            agent ? agent->permission_mode()
                  : jing::PermissionMode::workspace_write;
        for (std::size_t index = 0; index < kPermissionKeys.size();
             ++index) {
            const Rect row =
                permission_menu_row_rect(static_cast<int>(index));
            const bool selected =
                kPermissionKeys[index] == jing::permission_mode_key(current);
            if (selected) {
                (void)canvas.fill(row, 8.0f, ThemeColor::surface);
            }
            (void)canvas.draw_text(
                row.x + 10.0f, row.y + 24.0f,
                std::string(kPermissionLabels[index]), TextRole::body,
                selected ? ThemeColor::accent : ThemeColor::text);
        }
    }

    void draw_account_panel(libliui::ui::Canvas &canvas) {
        const Rect panel = account_panel_rect();
        const auto size = canvas.base().size();
        if (size) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
        }
        (void)canvas.fill(panel, 20.0f, ThemeColor::elevated);
        (void)canvas.stroke(panel, 20.0f, 1.0f, ThemeColor::border);
        (void)canvas.draw_text(panel.x + 24.0f, panel.y + 42.0f,
                               "设置", TextRole::title,
                               ThemeColor::text);
        for (std::size_t index = 0;
             index < kSettingsTabLabels.size(); ++index) {
            const Rect tab = settings_tab_rect(
                static_cast<int>(index));
            const bool active =
                kSettingsTabKeys[index] == settings_tab_key(settings_tab_);
            (void)canvas.draw_text(
                tab.x + 10.0f, tab.y + 20.0f,
                kSettingsTabLabels[index],
                TextRole::label,
                active ? ThemeColor::accent : ThemeColor::text_dim);
            if (active) {
                (void)canvas.fill(
                    Rect{tab.x + 8.0f, tab.y + tab.height - 2.0f,
                         tab.width - 16.0f, 2.0f},
                    1.0f, ThemeColor::accent);
            }
        }
        switch (settings_tab_) {
            case SettingsTab::account: {
        const bool logged_in = account && account->logged_in();
        (void)canvas.draw_text(panel.x + 24.0f, panel.y + 122.0f,
                               "DeepSeek 账号", TextRole::label,
                               ThemeColor::text_dim);
        std::string status = logged_in ? "已连接" : "尚未连接";
        if (logged_in) {
            const std::string name = account->name();
            const std::string contact = account->contact();
            if (!name.empty()) {
                status += " · " + name;
            }
            if (!contact.empty()) {
                status += " · " + contact;
            }
        }
        const std::string current_auth_mode = session_store
            ? session_store->app_setting("deepseek_auth_mode").value_or("auto")
            : std::string("auto");
        status += " · 认证方式：" + auth_mode_label_for(current_auth_mode);
        if (account_busy_.load()) {
            status = "正在处理 DeepSeek 账号…";
        }
        (void)canvas.draw_text(panel.x + 24.0f, panel.y + 150.0f,
                               status, TextRole::body, ThemeColor::text);
        (void)canvas.draw_text(
            panel.x + 24.0f, panel.y + 182.0f,
            "登录使用 DeepSeek 公开账号登录；模型请求将优先使用账号凭据。",
            TextRole::caption, ThemeColor::text_dim);
        std::string error;
        {
            std::lock_guard lock(account_state_mutex_);
            error = account_error_;
        }
        if (error.empty() && account) {
            error = account->auth_invalid_reason();
        }
        if (!error.empty()) {
            (void)canvas.draw_text(panel.x + 24.0f, panel.y + 210.0f,
                                   truncate_text(error, 90),
                                   TextRole::caption,
                                   ThemeColor::danger);
        }
        libliui::ui::ButtonDesc action;
        action.label = logged_in ? "退出登录" : "连接 DeepSeek 账号";
        action.kind = logged_in
                          ? libliui::ui::ButtonKind::secondary
                          : libliui::ui::ButtonKind::primary;
        action.height = 40.0f;
        if (account_busy_.load()) {
            action.state = libliui::ui::ButtonState::disabled;
        }
        (void)libliui::ui::draw_button(canvas, account_action_rect(),
                                       action);
        (void)canvas.draw_text(panel.x + 24.0f, panel.y + 252.0f,
                               "Kimi API key", TextRole::label,
                               ThemeColor::text_dim);
        {
            const std::string shown =
                kimi_input_focused_ && kimi_edit_
                    ? std::string(kimi_edit_->text())
                    : (kimi_api_key_.empty() ? std::string{}
                                             : std::string("••••••••••••"));
            libliui::ui::TextFieldDesc desc;
            desc.value = shown;
            desc.placeholder = "粘贴或输入 Kimi API key";
            desc.state = kimi_input_focused_
                             ? libliui::ui::TextFieldState::focused
                             : libliui::ui::TextFieldState::none;
            desc.height = 34.0f;
            (void)libliui::ui::draw_text_field(
                canvas, kimi_key_field_rect(), desc);
            if (kimi_input_focused_ && kimi_edit_) {
                const std::size_t cursor =
                    std::min(kimi_edit_->cursor(), shown.size());
                const std::string_view before =
                    std::string_view(shown).substr(0, cursor);
                const auto width = canvas.measure_text(
                    before, TextRole::label, ThemeColor::text);
                const Rect field = kimi_key_field_rect();
                const float caret_x = std::min(
                    field.x + 12.0f + (width ? *width : 0.0f),
                    field.x + field.width - 4.0f);
                (void)canvas.fill(
                    Rect{caret_x, field.y + 8.0f, 2.0f,
                         field.height - 16.0f},
                    0.0f, ThemeColor::accent);
            }
        }
        libliui::ui::ButtonDesc save_kimi;
        save_kimi.label = "保存 Kimi API key";
        save_kimi.kind = libliui::ui::ButtonKind::secondary;
        save_kimi.height = 34.0f;
        (void)libliui::ui::draw_button(canvas, kimi_key_save_rect(),
                                       save_kimi);
        (void)canvas.draw_text(panel.x + 24.0f, panel.y + 378.0f,
                               "模型请求认证方式（即时生效）",
                               TextRole::caption, ThemeColor::text_dim);
        const char *short_labels[3] = {"自动", "仅账号", "仅 API Key"};
        const char *mode_keys[3] = {"auto", "account", "api_key"};
        for (int i = 0; i < 3; ++i) {
            libliui::ui::ButtonDesc mode_btn;
            mode_btn.label = short_labels[i];
            mode_btn.kind = current_auth_mode == mode_keys[i]
                ? libliui::ui::ButtonKind::primary
                : libliui::ui::ButtonKind::secondary;
            mode_btn.height = 36.0f;
            (void)libliui::ui::draw_button(
                canvas, auth_mode_button_rect(i), mode_btn);
        }
        const bool web_chat_on = session_store &&
            session_store->app_setting("web_chat_mode").value_or("off") == "on";
        (void)canvas.draw_text(panel.x + 24.0f, panel.y + 456.0f,
                               "联网问答模式（免搜索次费，仅 deepseek-flash 支持）",
                               TextRole::caption, ThemeColor::text_dim);
        libliui::ui::ButtonDesc wc_btn;
        wc_btn.label = web_chat_on ? "已开启 · 点击关闭" : "已关闭 · 点击开启";
        wc_btn.kind = web_chat_on ? libliui::ui::ButtonKind::primary
                                  : libliui::ui::ButtonKind::secondary;
        wc_btn.height = 36.0f;
        (void)libliui::ui::draw_button(canvas, web_chat_button_rect(), wc_btn);
                break;
            }
            case SettingsTab::workspace: {
                const std::string workspace =
                    agent ? agent->workspace_root().string()
                          : (session_store
                                 ? session_store
                                       ->app_setting("workspace_root")
                                       .value_or(
                                           default_workspace_root())
                                 : default_workspace_root());
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 122.0f,
                    "默认工作区", TextRole::label,
                    ThemeColor::text_dim);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 150.0f,
                    truncate_text(workspace, 72), TextRole::body,
                    ThemeColor::text);
                libliui::ui::ButtonDesc pick;
                pick.label = path_picker_busy_
                                 ? "正在选择目录…"
                                 : "选择工作区目录";
                pick.kind = libliui::ui::ButtonKind::secondary;
                pick.height = 38.0f;
                if (path_picker_busy_) {
                    pick.state = libliui::ui::ButtonState::disabled;
                }
                (void)libliui::ui::draw_button(
                    canvas, workspace_pick_rect(), pick);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 250.0f,
                    "默认 ~/jing；修改后会切换 Agent 的工作目录。",
                    TextRole::caption, ThemeColor::text_dim);
                break;
            }
            case SettingsTab::backup: {
                const std::string backup_source =
                    session_store
                        ? session_store
                              ->app_setting("backup_source")
                              .value_or(default_workspace_root())
                        : default_workspace_root();
                const std::string git_backup =
                    session_store
                        ? session_store
                              ->app_setting("git_backup_path")
                              .value_or(std::string{})
                        : std::string{};
                const bool helper_available =
                    static_cast<bool>(resolve_backup_helper());
                const std::string snapshot_source = backup_source_path();
                const bool is_subvolume =
                    !snapshot_source.empty() &&
                    jing::is_btrfs_subvolume_root(snapshot_source);
                const auto snapshots = snapshot_names();
                const std::string state_root =
                    session_store ? session_store->root().string()
                                  : std::string{};
                const std::string state_destination = state_backup_path();
                const float left = panel.x + 24.0f;
                const float right = panel.x + 320.0f;
                const auto section = [&](float x, float top,
                                         const char *text) {
                    (void)canvas.draw_text(x, panel.y + top, text,
                                           TextRole::label,
                                           ThemeColor::accent);
                };
                const auto caption = [&](float x, float top,
                                         const std::string &text,
                                         ThemeColor color =
                                             ThemeColor::text_dim) {
                    (void)canvas.draw_text(
                        x, panel.y + top, truncate_text(text, 34),
                        TextRole::caption, color);
                };
                const auto button = [&](const Rect &rect,
                                        const std::string &label,
                                        bool primary, bool disabled) {
                    libliui::ui::ButtonDesc desc;
                    desc.label = label;
                    desc.kind = primary
                                    ? libliui::ui::ButtonKind::primary
                                    : libliui::ui::ButtonKind::secondary;
                    desc.height = rect.height;
                    if (disabled) {
                        desc.state =
                            libliui::ui::ButtonState::disabled;
                    }
                    (void)libliui::ui::draw_button(canvas, rect, desc);
                };

                // 左列：Git 备份 + 状态备份
                section(left, 116.0f, "Git 备份");
                caption(left, 138.0f,
                        "目录 · " + (git_backup.empty()
                                         ? std::string("未设置")
                                         : git_backup));
                caption(left, 156.0f, "范围 · " + backup_source);
                button(backup_git_pick_rect(),
                       path_picker_busy_.load() ? "正在选择…"
                                                : "选择 Git 目录",
                       false, path_picker_busy_.load());
                button(backup_git_run_rect(),
                       git_backup_busy_.load() ? "正在备份…"
                                               : "立即 Git 备份",
                       true,
                       git_backup_busy_.load() || git_backup.empty() ||
                           busy_);
                button(backup_git_auto_rect(),
                       std::string("自动备份：") +
                           (git_backup_enabled() ? "开" : "关"),
                       false, git_backup_busy_.load());
                button(backup_git_history_rect(),
                       std::string("历史轮换：") +
                           (git_history_retention_enabled() ? "开"
                                                            : "关"),
                       false,
                       git_backup.empty() || git_backup_busy_.load() ||
                           busy_);
                std::string backup_note = backup_note_;
                if (backup_note.empty() && session_store) {
                    const auto latest =
                        session_store->latest_backup("git");
                    if (latest) {
                        backup_note =
                            "最近 " +
                            latest->ref.substr(
                                0, std::min<std::size_t>(
                                       latest->ref.size(), 10)) +
                            " · " +
                            entry_time_label(latest->created_at);
                    }
                }
                if (backup_note.empty()) {
                    backup_note = "Git 目录应与工作区分离。";
                }
                caption(left, 250.0f, backup_note);
                caption(left, 268.0f,
                        git_history_retention_enabled()
                            ? "历史按阈值轮换，手动/Agent 备份保留。"
                            : "历史轮换关闭，不会清理旧提交。");

                section(left, 300.0f, "状态备份");
                caption(left, 322.0f,
                        "目录 · " + (state_destination.empty()
                                         ? std::string("未设置")
                                         : state_destination));
                caption(left, 340.0f, "数据 · " + state_root);
                button(backup_state_pick_rect(),
                       path_picker_busy_.load() ? "正在选择…"
                                                : "选择状态目录",
                       false,
                       path_picker_busy_.load() ||
                           state_backup_busy_.load() ||
                           recovery_busy_.load());
                button(backup_state_run_rect(),
                       state_backup_busy_.load() ? "正在备份…"
                                                 : "立即备份状态",
                       true,
                       state_backup_busy_.load() || busy_ ||
                           state_destination.empty() ||
                           git_backup_busy_.load() ||
                           snapshot_busy_.load() ||
                           recovery_busy_.load() ||
                           path_picker_busy_.load());
                button(backup_state_retention_rect(),
                       std::string("自动保留：") +
                           (state_retention_enabled() ? "开" : "关"),
                       false,
                       state_backup_busy_.load() || busy_ ||
                           path_picker_busy_.load());
                std::string state_note = state_backup_note_;
                if (state_note.empty() && session_store) {
                    const auto latest =
                        session_store->latest_backup("state");
                    if (latest) {
                        state_note =
                            "最近 " +
                            std::filesystem::path(latest->target)
                                .filename()
                                .string() +
                            " · " +
                            entry_time_label(latest->created_at);
                    }
                }
                if (state_note.empty()) {
                    state_note = "状态备份需停止景后离线恢复。";
                }
                caption(left, 438.0f, state_note);

                // 右列：btrfs 快照
                section(right, 116.0f, "btrfs 快照");
                caption(right, 138.0f, "源 · " + snapshot_source);
                caption(right, 156.0f,
                        is_subvolume ? "子卷已就绪"
                                     : "不是 btrfs 子卷，需先初始化",
                        is_subvolume ? ThemeColor::accent
                                     : ThemeColor::danger);
                button(backup_snapshot_init_rect(),
                       is_subvolume ? "已是子卷" : "初始化子卷",
                       !is_subvolume,
                       is_subvolume || snapshot_busy_.load() || busy_ ||
                           !helper_available);
                button(backup_snapshot_create_rect(),
                       snapshot_busy_.load() ? "等待 Polkit…"
                                             : "创建快照",
                       true,
                       !is_subvolume || snapshot_busy_.load() ||
                           busy_ || !helper_available);
                button(backup_snapshot_auto_rect(),
                       std::string("自动快照：") +
                           (btrfs_snapshot_enabled() ? "开" : "关"),
                       false,
                       !is_subvolume || snapshot_busy_.load() ||
                           busy_ || !helper_available);
                button(backup_helper_cache_rect(),
                       std::string("授权缓存：") +
                           (helper_auth_cache_enabled() ? "开" : "关"),
                       false,
                       !helper_available || snapshot_busy_.load() ||
                           busy_);
                std::string helper_note = helper_auth_note_;
                if (helper_note.empty()) {
                    helper_note =
                        helper_auth_cache_enabled()
                            ? "授权缓存：30 分钟内免重复授权"
                            : "未缓存：每次经 Polkit 授权";
                }
                caption(right, 250.0f, helper_note);
                std::string snapshot_note = snapshot_note_;
                if (snapshot_note.empty() && !helper_available) {
                    const auto helper = resolve_backup_helper();
                    snapshot_note = helper
                                        ? std::string{}
                                        : std::string(helper.error());
                }
                if (!snapshot_note.empty()) {
                    caption(right, 268.0f, snapshot_note);
                }
                (void)canvas.draw_text(
                    right, panel.y + 288.0f,
                    "快照列表 · " + std::to_string(snapshots.size()),
                    TextRole::label, ThemeColor::text_dim);
                if (snapshots.empty()) {
                    caption(right, 318.0f, "尚无快照",
                            ThemeColor::text_dim);
                }
                const std::size_t visible =
                    std::min<std::size_t>(snapshots.size(), 3);
                for (std::size_t index = 0; index < visible; ++index) {
                    const Rect row = snapshot_row_rect(
                        static_cast<int>(index));
                    (void)canvas.draw_text(
                        row.x, row.y + 20.0f,
                        truncate_text(snapshots[index], 30),
                        TextRole::caption, ThemeColor::text);
                    const bool pending =
                        snapshot_delete_pending_ == snapshots[index];
                    button(snapshot_delete_rect(
                               static_cast<int>(index)),
                           pending ? "确认删除" : "删除", false,
                           snapshot_busy_.load() || busy_ ||
                               !helper_available);
                }
                break;
            }
            case SettingsTab::hosts: {
                const auto hosts = configured_hosts();
                const bool enabled = remote_connections_enabled();
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 122.0f, "执行主机",
                    TextRole::label, ThemeColor::text_dim);
                std::string current =
                    active_host_name_.empty()
                        ? std::string("本机")
                        : active_host_name_;
                if (remote_session_) {
                    if (!remote_local_daemon_) {
                        current += " · 远程会话";
                    }
                } else if (agent) {
                    const auto &host = agent->exec_host();
                    if (!host.hostname.empty()) {
                        current += " · " + host.hostname;
                    }
                    current += host.kind == "remote" ? " · 远端"
                                                     : " · 本机";
                }
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 146.0f,
                    truncate_text(current, 78), TextRole::caption,
                    ThemeColor::text_dim);
                // ButtonDesc::label is a string_view: keep the text in a
                // local string that outlives draw_button (a temporary
                // std::string here left a dangling view -> garbled text).
                const std::string toggle_label =
                    std::string("允许远程连接：") +
                    (enabled ? "开" : "关");
                libliui::ui::ButtonDesc toggle;
                toggle.label = toggle_label;
                toggle.kind = enabled
                                  ? libliui::ui::ButtonKind::primary
                                  : libliui::ui::ButtonKind::secondary;
                toggle.height = 32.0f;
                if (remote_session_) {
                    toggle.state = libliui::ui::ButtonState::disabled;
                }
                (void)libliui::ui::draw_button(
                    canvas, host_toggle_rect(), toggle);
                (void)canvas.draw_text(
                    panel.x + 230.0f, panel.y + 179.0f,
                    "关闭时不建立 ssh 转发或远程窗口",
                    TextRole::caption, ThemeColor::text_dim);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 210.0f,
                    remote_session_
                        ? "远程会话窗口只读本地主机列表"
                        : "新建远程连接 · 目标 IP 或 user@host",
                    TextRole::caption, ThemeColor::text_dim);
                {
                    std::string shown = host_input_text();
                    const std::string_view preedit =
                        host_edit_ ? host_edit_->preedit()
                                   : std::string_view{};
                    const std::size_t cursor =
                        host_edit_ ? host_edit_->cursor() : 0;
                    if (!preedit.empty()) {
                        shown.insert(std::min(cursor, shown.size()),
                                     preedit);
                    }
                    libliui::ui::TextFieldDesc desc;
                    desc.value = shown;
                    desc.placeholder =
                        "例如 192.168.1.3 或 wrz@192.168.1.3";
                    desc.state =
                        host_input_focused_
                            ? libliui::ui::TextFieldState::focused
                            : libliui::ui::TextFieldState::none;
                    desc.height = 34.0f;
                    const Rect field = host_input_rect();
                    (void)libliui::ui::draw_text_field(canvas, field,
                                                        desc);
                    if (host_input_focused_) {
                        const std::string_view before =
                            std::string_view(shown).substr(
                                0, std::min(cursor + preedit.size(),
                                            shown.size()));
                        const auto width = canvas.measure_text(
                            before, TextRole::label,
                            ThemeColor::text);
                        const float caret_x = std::min(
                            field.x + 12.0f +
                                (width ? *width : 0.0f),
                            field.x + field.width - 4.0f);
                        (void)canvas.fill(
                            Rect{caret_x, field.y + 8.0f, 2.0f,
                                 field.height - 16.0f},
                            0.0f, ThemeColor::accent);
                    }
                }
                libliui::ui::ButtonDesc add;
                add.label = host_probe_busy_.load() ? "正在探测…"
                                                    : "添加主机";
                add.kind = libliui::ui::ButtonKind::primary;
                add.height = 34.0f;
                if (host_probe_busy_.load() || !enabled ||
                    remote_session_) {
                    add.state = libliui::ui::ButtonState::disabled;
                }
                (void)libliui::ui::draw_button(
                    canvas, host_add_rect(), add);
                std::string note = host_probe_note_;
                if (note.empty()) {
                    note = enabled
                               ? "填入目标后回车或点“添加主机”；添加后在列表中点击主机打开远程窗口。"
                               : "允许远程连接已关闭：打开开关后才能新建/连接远程主机。";
                }
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 276.0f,
                    truncate_text(note, 78), TextRole::caption,
                    ThemeColor::text_dim);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 294.0f,
                    "主机列表 · " +
                        std::to_string(hosts.size() + 1),
                    TextRole::label, ThemeColor::text_dim);
                const std::size_t visible =
                    std::min<std::size_t>(hosts.size() + 1, 4);
                for (std::size_t index = 0; index < visible;
                     ++index) {
                    const std::string label =
                        index == 0
                            ? std::string("本机")
                            : hosts[index - 1].name +
                                  (hosts[index - 1].ssh.empty()
                                       ? std::string()
                                       : "  ·  " +
                                             hosts[index - 1].ssh);
                    const bool selected =
                        index == 0
                            ? active_host_name_.empty()
                            : hosts[index - 1].name ==
                                  active_host_name_;
                    libliui::ui::ButtonDesc row;
                    row.label = label;
                    row.kind =
                        selected ? libliui::ui::ButtonKind::primary
                                 : libliui::ui::ButtonKind::secondary;
                    row.height = 34.0f;
                    (void)libliui::ui::draw_button(
                        canvas,
                        host_row_rect(static_cast<int>(index)),
                        row);
                    if (index > 0 && !remote_session_) {
                        const bool pending =
                            host_delete_pending_ ==
                            hosts[index - 1].name;
                        libliui::ui::ButtonDesc remove;
                        remove.label = pending ? "确认删除" : "删除";
                        remove.kind =
                            pending
                                ? libliui::ui::ButtonKind::danger
                                : libliui::ui::ButtonKind::secondary;
                        remove.height = 34.0f;
                        (void)libliui::ui::draw_button(
                            canvas,
                            host_delete_rect(
                                static_cast<int>(index)),
                            remove);
                    }
                }
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 466.0f,
                    "本机窗口始终本机；远程窗口是独立进程，标题栏显示主机名。",
                    TextRole::caption, ThemeColor::text_dim);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 486.0f,
                    "远程窗口经 ssh 连到目标机运行（--remote-session）；每个主机一个实例锁。",
                    TextRole::caption, ThemeColor::text_dim);
                break;
            }
            case SettingsTab::recovery: {
                if (!recovery_backup_) {
                    const auto backups = recovery_backups();
                    (void)canvas.draw_text(
                        panel.x + 24.0f, panel.y + 122.0f,
                        "恢复 · 选择备份", TextRole::label,
                        ThemeColor::text_dim);
                    std::string hint =
                        backups.empty()
                            ? "尚无可用备份记录"
                            : "只读比较；恢复前自动创建安全备份，点击一行查看差异";
                    if (backups.size() > 8) {
                        hint += "（显示最近 8 个）";
                    }
                    (void)canvas.draw_text(
                        panel.x + 24.0f, panel.y + 146.0f,
                        truncate_text(hint, 92),
                        TextRole::caption, ThemeColor::text_dim);
                    const std::size_t visible =
                        std::min<std::size_t>(backups.size(), 8);
                    for (std::size_t index = 0; index < visible;
                         ++index) {
                        const Rect row =
                            recovery_backup_row_rect(
                                static_cast<int>(index));
                        const auto &backup = backups[index];
                        std::string label =
                            (backup.kind == "git"
                                 ? "Git"
                                 : backup.kind == "btrfs"
                                       ? "btrfs"
                                       : backup.kind) +
                            std::string(" · ") +
                            truncate_text(backup.ref, 16) +
                            " · " +
                            entry_time_label(backup.created_at);
                        if (!backup.source.empty()) {
                            label += " · " +
                                     std::filesystem::path(
                                         backup.source)
                                         .filename()
                                         .string();
                        }
                        (void)canvas.draw_text(
                            row.x + 4.0f, row.y + 20.0f,
                            truncate_text(label, 92),
                            TextRole::caption, ThemeColor::text);
                    }
                    if (backups.empty()) {
                        (void)canvas.draw_text(
                            panel.x + 24.0f, panel.y + 196.0f,
                            "创建 Git 备份或 btrfs 快照后会出现在这里",
                            TextRole::caption,
                            ThemeColor::text_dim);
                    }
                    break;
                }
                const auto &backup = *recovery_backup_;
                std::string header =
                    "恢复 · " +
                    (backup.kind == "git" ? "Git" : backup.kind) +
                    " " + truncate_text(backup.ref, 20);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 122.0f,
                    truncate_text(header, 88), TextRole::label,
                    ThemeColor::text_dim);
                std::string note = recovery_note_;
                if (note.empty()) {
                    note = "恢复目标: " + backup_source_path() +
                           "；恢复前自动创建安全备份";
                }
                if (recovery_files_.size() > 7) {
                    note += "（滚轮查看更多）";
                }
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 146.0f,
                    truncate_text(note, 92), TextRole::caption,
                    ThemeColor::text_dim);
                constexpr std::size_t visible_files = 7;
                const std::size_t max_scroll =
                    recovery_files_.size() > visible_files
                        ? recovery_files_.size() - visible_files
                        : 0;
                if (recovery_scroll_ > max_scroll) {
                    recovery_scroll_ = max_scroll;
                }
                for (std::size_t row_index = 0;
                     row_index < visible_files; ++row_index) {
                    const std::size_t file_index =
                        recovery_scroll_ + row_index;
                    if (file_index >= recovery_files_.size()) {
                        break;
                    }
                    const Rect row = recovery_file_row_rect(
                        static_cast<int>(row_index));
                    const jing::RecoveryFile &file =
                        recovery_files_[file_index];
                    const bool selected =
                        file_index < recovery_selected_.size() &&
                        recovery_selected_[file_index] != 0;
                    if (selected) {
                        (void)canvas.fill(row, 6.0f,
                                          ThemeColor::surface);
                    }
                    std::string label = file.path;
                    if (!file.exists_in_workspace) {
                        label += "（当前缺失）";
                    }
                    libliui::ui::CheckboxDesc checkbox;
                    checkbox.label = label;
                    checkbox.checked = selected;
                    checkbox.height = 30.0f;
                    if (recovery_busy_.load() || busy_) {
                        checkbox.state =
                            libliui::ui::CheckboxState::disabled;
                    }
                    (void)libliui::ui::draw_checkbox(
                        canvas, row, checkbox);
                }
                if (recovery_files_.empty() &&
                    !recovery_busy_.load()) {
                    (void)canvas.draw_text(
                        panel.x + 24.0f, panel.y + 200.0f,
                        "当前没有需要恢复的差异",
                        TextRole::caption, ThemeColor::text_dim);
                }
                std::size_t selected_count = 0;
                for (const char selected : recovery_selected_) {
                    if (selected != 0) {
                        ++selected_count;
                    }
                }
                libliui::ui::ButtonDesc restore_selected;
                const std::string restore_selected_label =
                    "恢复选中 (" +
                    std::to_string(selected_count) + ")";
                restore_selected.label = restore_selected_label;
                restore_selected.kind =
                    libliui::ui::ButtonKind::primary;
                restore_selected.height = 38.0f;
                if (selected_count == 0 || recovery_busy_.load() ||
                    busy_) {
                    restore_selected.state =
                        libliui::ui::ButtonState::disabled;
                }
                (void)libliui::ui::draw_button(
                    canvas, recovery_restore_selected_rect(),
                restore_selected);
                libliui::ui::ButtonDesc restore_all;
                restore_all.label = "恢复全部";
                restore_all.kind =
                    libliui::ui::ButtonKind::secondary;
                restore_all.height = 38.0f;
                if (recovery_files_.empty() ||
                    recovery_busy_.load() || busy_) {
                    restore_all.state =
                        libliui::ui::ButtonState::disabled;
                }
                (void)libliui::ui::draw_button(
                    canvas, recovery_restore_all_rect(),
                    restore_all);
                libliui::ui::ButtonDesc back;
                back.label = "返回列表";
                back.kind = libliui::ui::ButtonKind::secondary;
                back.height = 38.0f;
                if (recovery_busy_.load()) {
                    back.state =
                        libliui::ui::ButtonState::disabled;
                }
                (void)libliui::ui::draw_button(
                    canvas, recovery_back_rect(), back);
                libliui::ui::ButtonDesc export_offline;
                export_offline.label =
                    path_picker_busy_.load()
                        ? "选择导出目录…"
                        : "导出离线包";
                export_offline.kind =
                    libliui::ui::ButtonKind::secondary;
                export_offline.height = 38.0f;
                if (recovery_busy_.load() ||
                    path_picker_busy_.load() ||
                    git_backup_busy_.load() ||
                    snapshot_busy_.load()) {
                    export_offline.state =
                        libliui::ui::ButtonState::disabled;
                }
                (void)libliui::ui::draw_button(
                    canvas, recovery_export_rect(),
                    export_offline);
                break;
            }
        }
        libliui::ui::ButtonDesc close;
        close.label = "关闭";
        close.kind = libliui::ui::ButtonKind::secondary;
        close.height = 40.0f;
        (void)libliui::ui::draw_button(canvas, account_close_rect(),
                                       close);
    }

    int session_context_menu_count() const {
        // Every session can be archived and renamed; archived sessions also
        // offer delete (with confirmation).
        return session_context_menu_archived_ ? 3 : 2;
    }

    Rect session_context_menu_rect() const {
        constexpr float width = 132.0f;
        constexpr float row_height = 30.0f;
        const float height =
            row_height * static_cast<float>(session_context_menu_count()) +
            8.0f;
        const float x = std::clamp(
            session_context_menu_x_, 0.0f,
            std::max(0.0f, window_width - width));
        const float y = std::clamp(
            session_context_menu_y_, 0.0f,
            std::max(0.0f, window_height - height));
        return Rect{x, y, width, height};
    }

    Rect session_context_menu_item_rect(int index) const {
        const Rect menu = session_context_menu_rect();
        return Rect{menu.x + 6.0f, menu.y + 4.0f + 30.0f * index,
                    menu.width - 12.0f, 26.0f};
    }

    std::string session_context_menu_label(int index) const {
        if (index == 0) {
            return session_context_menu_archived_ ? "取消归档" : "归档";
        }
        if (index == 1) {
            return "重命名";
        }
        return "删除";
    }

    void draw_session_context_menu(libliui::ui::Canvas &canvas) {
        if (!session_context_menu_open_) {
            return;
        }
        const Rect menu = session_context_menu_rect();
        (void)canvas.fill(menu, 10.0f, ThemeColor::elevated);
        (void)canvas.stroke(menu, 10.0f, 1.0f, ThemeColor::line);
        for (int index = 0; index < session_context_menu_count();
             ++index) {
            const Rect row = session_context_menu_item_rect(index);
            (void)canvas.draw_text(
                row.x + 6.0f, row.y + 19.0f,
                session_context_menu_label(index), TextRole::body,
                session_context_menu_label(index) == "删除"
                    ? ThemeColor::danger
                    : ThemeColor::text);
        }
    }

    // Shows the one-shot confirmation dialog for deleting an archived
    // session tree. Backups and the cold archive are untouched.
    bool request_delete_archived_session(std::string_view id) {
        if (!session_store || id.empty()) {
            return false;
        }
        if (busy_) {
            status = "当前任务运行中，完成后再删除会话";
            request_frame();
            return false;
        }
        jing::SessionSummary found;
        bool found_session = false;
        const auto sessions = session_store->sessions_snapshot();
        for (const jing::SessionSummary &summary :
             *sessions) {
            if (summary.id == id) {
                found = summary;
                found_session = true;
                break;
            }
        }
        if (!found_session) {
            status = "会话不存在";
            request_frame();
            return false;
        }
        if (!found.archived) {
            status = "只能删除已归档会话";
            request_frame();
            return false;
        }
        DeleteSessionConfirmation pending;
        pending.id = found.id;
        pending.title = found.title.empty() ? std::string("新对话")
                                            : found.title;
        pending.tree_count =
            session_store->session_tree_ids(found.id).size();
        delete_session_pending_ = std::move(pending);
        session_context_menu_open_ = false;
        model_menu_open_ = false;
        permission_menu_open_ = false;
        set_input_focus(false);
        status = "确认删除已归档会话";
        request_frame();
        return true;
    }

    bool confirm_delete_archived_session() {
        if (!delete_session_pending_ || !session_store) {
            return false;
        }
        DeleteSessionConfirmation pending =
            std::move(*delete_session_pending_);
        delete_session_pending_.reset();
        if (busy_) {
            status = "当前任务运行中，完成后再删除会话";
            request_frame();
            return false;
        }
        const std::vector<std::string> tree =
            session_store->session_tree_ids(pending.id);
        const std::string current = session_store->current_id();
        const bool current_in_tree =
            std::find(tree.begin(), tree.end(), current) != tree.end();
        if (current_in_tree) {
            if (worker_.joinable()) {
                worker_.join();
            }
            std::string next;
            const auto sessions =
                session_store->sessions_snapshot();
            for (const jing::SessionSummary &summary :
                 *sessions) {
                if (!summary.archived &&
                    std::find(tree.begin(), tree.end(), summary.id) ==
                        tree.end()) {
                    next = summary.id;
                    break;
                }
            }
            bool switched = false;
            if (!next.empty()) {
                switched = session_store->switch_to(next);
            }
            if (!switched) {
                switched = session_store->create_new();
            }
            if (!switched) {
                status = "无法切换会话，已取消删除";
                request_frame();
                return false;
            }
            (void)agent->set_history(session_store->agent_history());
            apply_session_settings();
            clear_published_messages();
            input_clear_state();
            conversation_scroll_ = 0.0f;
            conversation_scroll_to_bottom_ = true;
            system_scroll_ = 0.0f;
        }
        std::size_t deleted = 0;
        if (!session_store->delete_session_tree(pending.id, &deleted)) {
            status = "删除已归档会话失败";
            request_frame();
            return false;
        }
        clear_published_messages();
        status = deleted > 1
                     ? "已删除归档会话及其 " +
                           std::to_string(deleted - 1) + " 个分支"
                     : std::string("已删除归档会话");
        world_dirty_ = true;
        request_frame();
        return true;
    }

    std::string selected_text_for_target(
        TextContextMenuTarget target) const {
        if (!session_store || !text_selection_.active) {
            return {};
        }
        bool matches = false;
        if (target == TextContextMenuTarget::trajectory) {
            matches = text_selection_.all_channels;
        } else if (target ==
                   TextContextMenuTarget::conversation) {
            matches = !text_selection_.all_channels &&
                      text_selection_.channel ==
                          Entry::Channel::conversation;
        } else if (target == TextContextMenuTarget::system) {
            matches = !text_selection_.all_channels &&
                      text_selection_.channel ==
                          Entry::Channel::system;
        }
        if (!matches) {
            return {};
        }
        const auto entries = session_store->entries_snapshot();
        return selected_text_for(text_selection_, *entries,
                                 &entry_render_context_);
    }

    libliui::ui::DocumentHitTester *document_hit_tester() {
        if (!hit_tester_) {
            if (theme_ == nullptr) {
                return nullptr;
            }
            auto tester = DocumentHitTester::create(*theme_);
            if (!tester) {
                return nullptr;
            }
            hit_tester_ = std::make_unique<DocumentHitTester>(
                std::move(*tester));
        }
        return hit_tester_.get();
    }

    bool text_position_at(Entry::Channel channel, float x, float y,
                          TextPoint &point, bool trajectory = false) {
        if (!session_store) {
            return false;
        }
        const Rect viewport =
            trajectory ||
                    channel == Entry::Channel::conversation
                ? conversation_viewport_rect()
                : system_rect();
        if (!contains(viewport, x, y)) {
            return false;
        }
        EntryViewCache &cache =
            trajectory ? trajectory_view_cache_
                       : (channel == Entry::Channel::conversation
                              ? conversation_view_cache_
                              : system_view_cache_);
        const float scroll =
            trajectory ? trajectory_scroll_
                       : (channel == Entry::Channel::conversation
                              ? conversation_scroll_
                              : system_scroll_);
        const auto entries = session_store->entries_snapshot();
        return cache.position_at(entries, x - viewport.x,
                                 y - viewport.y, scroll, viewport.height,
                                 point);
    }

    std::uint64_t branchable_entry_at(
        TextContextMenuTarget target, float x, float y) const {
        if (!session_store) {
            return 0;
        }
        const bool trajectory =
            target == TextContextMenuTarget::trajectory;
        if (!trajectory &&
            target != TextContextMenuTarget::conversation) {
            return 0;
        }
        const Rect viewport = conversation_viewport_rect();
        if (!contains(viewport, x, y)) {
            return 0;
        }
        const EntryViewCache &cache =
            trajectory ? trajectory_view_cache_
                       : conversation_view_cache_;
        const float scroll =
            trajectory ? trajectory_scroll_ : conversation_scroll_;
        const float local_y = y - viewport.y + scroll;
        const auto entries = session_store->entries_snapshot();
        for (std::size_t index = 0; index < cache.entry_count();
             ++index) {
            float offset = 0.0f;
            float height = 0.0f;
            if (!cache.entry_metrics(index, offset, height)) {
                continue;
            }
            if (local_y < offset || local_y >= offset + height) {
                continue;
            }
            if (index >= cache.indices.size()) {
                return 0;
            }
            const std::size_t entry_index = cache.indices[index];
            if (entry_index >= entries->size() ||
                (*entries)[entry_index].kind != Entry::Kind::user) {
                return 0;
            }
            return (*entries)[entry_index].id;
        }
        return 0;
    }

    // Clicking a collapsed process summary expands it (and its header
    // collapses it again); clicking an "展开全文/收起全文" artifact footer
    // toggles the full text. Returns true when the click was consumed.
    bool toggle_entry_at(const PointerEvent &event,
                         Entry::Channel channel) {
        if (!session_store) {
            return false;
        }
        const Rect viewport =
            channel == Entry::Channel::conversation
                ? conversation_viewport_rect()
                : system_rect();
        if (!contains(viewport, event.x, event.y)) {
            return false;
        }
        TextPoint point;
        if (!text_position_at(channel, event.x, event.y, point, false)) {
            return false;
        }
        const auto entries = session_store->entries_snapshot();
        if (!entries || point.entry >= entries->size()) {
            return false;
        }
        EntryViewCache &cache =
            channel == Entry::Channel::conversation
                ? conversation_view_cache_
                : system_view_cache_;
        const Entry &entry = (*entries)[point.entry];
        if (channel == Entry::Channel::conversation &&
            entry.kind == Entry::Kind::process) {
            const bool expanded =
                expanded_process_entries_.contains(entry.id);
            if (expanded && point.block != 0) {
                return false;
            }
            if (expanded) {
                expanded_process_entries_.erase(entry.id);
                status = "已收起思考过程";
            } else {
                expanded_process_entries_.insert(entry.id);
                status = "已展开思考过程";
            }
            cache.invalidate_documents();
            world_dirty_ = true;
            request_frame();
            return true;
        }
        if (channel == Entry::Channel::system &&
            tool_entry_collapsible(entry) && entry.id != 0 &&
            (!expanded_tool_entries_.contains(entry.id) ||
             point.block == 0)) {
            const bool expanded =
                expanded_tool_entries_.contains(entry.id);
            if (expanded) {
                expanded_tool_entries_.erase(entry.id);
                status = "已收起工具条目";
            } else {
                expanded_tool_entries_.insert(entry.id);
                status = "已展开工具条目";
            }
            cache.invalidate_documents();
            world_dirty_ = true;
            request_frame();
            return true;
        }
        if (entry.artifact_id.empty()) {
            return false;
        }
        DocumentBuilder probe;
        add_entry_blocks(probe, entry, channel, false, false, false,
                         &entry_render_context_, false);
        bool on_artifact_footer = false;
        if (!probe.empty() && point.block < probe.paragraph_count()) {
            const DocumentBuilder::Paragraph &paragraph =
                probe.paragraphs()[point.block];
            for (std::size_t run = 0; run < paragraph.run_count; ++run) {
                const std::string_view text =
                    probe.runs()[paragraph.run + run].text;
                if (text.find("展开全文") != std::string_view::npos ||
                    text.find("收起全文") != std::string_view::npos) {
                    on_artifact_footer = true;
                    break;
                }
            }
        }
        if (!on_artifact_footer) {
            return false;
        }
        if (expanded_artifact_entries_.contains(entry.id)) {
            expanded_artifact_entries_.erase(entry.id);
            status = "已收起附件全文";
        } else {
            if (artifact_text_cache_.find(entry.id) ==
                artifact_text_cache_.end()) {
                const auto read = session_store->read_artifact(
                    entry.artifact_id, 0, 4u * 1024u * 1024u);
                if (!read) {
                    if (remote_session_mode()) {
                        const long long request_id =
                            request_remote_artifact(
                                entry.artifact_id,
                                4u * 1024u * 1024u);
                        if (request_id != 0) {
                            remote_artifact_expand_request_ =
                                request_id;
                            remote_artifact_expand_entry_ = entry.id;
                            status = "正在从远端读取附件…";
                        } else if (remote_artifact_inflight_.contains(
                                       entry.artifact_id)) {
                            status = "正在从远端读取附件…";
                        } else {
                            status = "无法读取附件: 远端连接不可用";
                        }
                    } else {
                        status = "无法读取附件: " + read.error();
                    }
                    request_frame();
                    return true;
                }
                artifact_text_cache_[entry.id] = *read;
            }
            expanded_artifact_entries_.insert(entry.id);
            status = "已展开附件全文";
        }
        cache.invalidate_documents();
        world_dirty_ = true;
        request_frame();
        return true;
    }

    bool handle_text_selection_press(const PointerEvent &event) {
        const bool in_conversation =
            contains(conversation_viewport_rect(), event.x, event.y);
        const bool in_system =
            !in_conversation &&
            contains(system_rect(), event.x, event.y);
        if (!in_conversation && !in_system) {
            return false;
        }
        const Entry::Channel channel =
            in_conversation ? Entry::Channel::conversation
                            : Entry::Channel::system;
        const bool all_channels =
            in_conversation &&
            center_tab_ == CenterTab::trajectory;
        TextPoint point;
        text_selection_ = TextSelection{};
        text_selection_dragging_ = false;
        if (text_position_at(channel, event.x, event.y, point,
                             all_channels)) {
            text_selection_.active = true;
            text_selection_.all_channels = all_channels;
            text_selection_.channel = channel;
            text_selection_.anchor = point;
            text_selection_.cursor = point;
            text_selection_dragging_ = true;
            if (input_focused_) {
                set_input_focus(false);
            }
        }
        request_frame();
        return true;
    }

    bool handle_text_selection_drag(const PointerEvent &event) {
        if (!text_selection_dragging_) {
            return false;
        }
        if (event.type == PointerEventType::move) {
            TextPoint point;
            if (text_position_at(text_selection_.channel, event.x,
                                 event.y, point,
                                 text_selection_.all_channels)) {
                text_selection_.cursor = point;
            }
            request_frame();
            return true;
        }
        if (event.type == PointerEventType::release) {
            text_selection_dragging_ = false;
            request_frame();
            return true;
        }
        return false;
    }

    void clear_text_selection() {
        text_selection_ = TextSelection{};
        text_selection_dragging_ = false;
    }

    int text_context_edit_index() const {
        return text_context_menu_branch_entry_ != 0 ? 2 : -1;
    }

    int text_context_copy_entry_index() const {
        return 1 +
               (text_context_menu_branch_entry_ != 0 ? 2 : 0);
    }

    int text_context_export_index() const {
        return text_context_menu_entry_id_ != 0
                   ? text_context_copy_entry_index() + 1
                   : -1;
    }

    int text_context_menu_count() const {
        if (text_context_menu_target_ ==
            TextContextMenuTarget::input) {
            return 6;
        }
        if (text_context_menu_target_ ==
            TextContextMenuTarget::none) {
            return 0;
        }
        int count = 1;
        if (text_context_menu_branch_entry_ != 0) {
            count += 2; // branch + edit/resend
        }
        if (text_context_menu_entry_id_ != 0) {
            count += 2; // copy entry + export entry
        }
        return count;
    }

    std::string text_context_menu_label(int index) const {
        if (text_context_menu_target_ !=
            TextContextMenuTarget::input) {
            if (index == 1 &&
                text_context_menu_branch_entry_ != 0) {
                return "从此消息分支";
            }
            if (index == text_context_edit_index()) {
                return "编辑并重发";
            }
            if (text_context_menu_entry_id_ != 0 &&
                index == text_context_copy_entry_index()) {
                return "复制此条";
            }
            if (text_context_menu_entry_id_ != 0 &&
                index == text_context_export_index()) {
                return "导出此条";
            }
            return "复制";
        }
        static constexpr std::array<std::string_view, 6> labels{
            "撤销", "重做", "剪切", "复制", "粘贴", "全选"};
        if (index < 0 ||
            index >= static_cast<int>(labels.size())) {
            return {};
        }
        return std::string(labels[static_cast<std::size_t>(index)]);
    }

    bool text_context_menu_enabled(int index) const {
        if (text_context_menu_target_ !=
            TextContextMenuTarget::input) {
            if (index == 1 &&
                text_context_menu_branch_entry_ != 0) {
                return !busy_ && session_store &&
                       session_store->user_checkpoint(
                           text_context_menu_branch_entry_)
                           .has_value();
            }
            if (index == text_context_edit_index()) {
                return !busy_ && session_store &&
                       session_store->user_checkpoint(
                           text_context_menu_branch_entry_)
                           .has_value();
            }
            if (text_context_menu_entry_id_ != 0 &&
                (index == text_context_copy_entry_index() ||
                 index == text_context_export_index())) {
                return true;
            }
            return !selected_text_for_target(
                        text_context_menu_target_)
                .empty();
        }
        switch (index) {
            case 0:
                return input_edit_ && input_edit_->can_undo();
            case 1:
                return input_edit_ && input_edit_->can_redo();
            case 2:
            case 3:
                return input_has_selection();
            case 4:
                return window != nullptr;
            case 5:
                return !input_text().empty();
            default:
                return false;
        }
    }

    Rect text_context_menu_rect() const {
        const float width = 168.0f;
        const float height =
            8.0f +
            static_cast<float>(text_context_menu_count()) * 30.0f;
        const float x = std::clamp(
            text_context_menu_x_, 0.0f,
            std::max(0.0f, window_width - width));
        const float y = std::clamp(
            text_context_menu_y_, 0.0f,
            std::max(0.0f, window_height - height));
        return Rect{x, y, width, height};
    }

    Rect text_context_menu_item_rect(int index) const {
        const Rect menu = text_context_menu_rect();
        return Rect{menu.x + 4.0f,
                    menu.y + 4.0f + index * 30.0f,
                    menu.width - 8.0f, 28.0f};
    }

    void draw_text_context_menu(libliui::ui::Canvas &canvas) {
        if (text_context_menu_target_ ==
            TextContextMenuTarget::none) {
            return;
        }
        const Rect menu = text_context_menu_rect();
        (void)canvas.fill(menu, 10.0f, ThemeColor::elevated);
        (void)canvas.stroke(menu, 10.0f, 1.0f, ThemeColor::line);
        for (int index = 0;
             index < text_context_menu_count(); ++index) {
            const Rect row = text_context_menu_item_rect(index);
            (void)canvas.draw_text(
                row.x + 10.0f, row.y + 20.0f,
                text_context_menu_label(index), TextRole::body,
                text_context_menu_enabled(index)
                    ? ThemeColor::text
                    : ThemeColor::faint);
        }
    }

    void text_context_menu_action(int index) {
        if (text_context_menu_target_ ==
            TextContextMenuTarget::input) {
            switch (index) {
                case 0:
                    input_undo();
                    break;
                case 1:
                    input_redo();
                    break;
                case 2:
                case 3:
                    if (input_has_selection()) {
                        const auto [begin, end] = input_selection();
                        if (window != nullptr) {
                            (void)window->copy_text(
                                input_text().substr(
                                    begin, end - begin));
                        }
                        if (index == 2) {
                            (void)input_erase_selection();
                        }
                        status = index == 2 ? "已剪切" : "已复制";
                    }
                    break;
                case 4:
                    if (window != nullptr) {
                        (void)window->request_paste_text();
                    }
                    break;
                case 5:
                    input_select_all();
                    break;
                default:
                    break;
            }
        } else if (index == 1 &&
                   text_context_menu_branch_entry_ != 0) {
            std::string prefill;
            (void)fork_conversation_from_entry(
                text_context_menu_branch_entry_, prefill);
        } else if (index == text_context_edit_index()) {
            (void)begin_edit_resend(
                text_context_menu_branch_entry_);
        } else if (text_context_menu_entry_id_ != 0 &&
                   index == text_context_copy_entry_index()) {
            (void)copy_context_entry();
        } else if (text_context_menu_entry_id_ != 0 &&
                   index == text_context_export_index()) {
            (void)export_entry_by_id(text_context_menu_entry_id_);
        } else if (index == 0 && window != nullptr) {
            const std::string text =
                selected_text_for_target(
                    text_context_menu_target_);
            if (!text.empty()) {
                (void)window->copy_text(text);
                status = "已复制选区";
            }
        }
        request_frame();
    }

    // Copies the whole entry under the context-menu cursor (expanding an
    // artifact preview to its full text when the session store has it).
    bool copy_entry_by_id(std::uint64_t entry_id,
                          std::string_view copied_status = "已复制此条") {
        if (!session_store || window == nullptr || entry_id == 0) {
            return false;
        }
        const auto entries = session_store->entries_snapshot();
        if (!entries) {
            return false;
        }
        const Entry *found = nullptr;
        for (const Entry &entry : *entries) {
            if (entry.id == entry_id) {
                found = &entry;
                break;
            }
        }
        if (found == nullptr) {
            return false;
        }
        std::string text;
        if (!found->artifact_id.empty()) {
            const auto read = session_store->read_artifact(
                found->artifact_id, 0, 4u * 1024u * 1024u);
            if (read) {
                text = *read;
            }
        }
        if (text.empty()) {
            text = strip_artifact_preview(found->text, found->artifact_id);
        }
        if (text.empty()) {
            return false;
        }
        (void)window->copy_text(text);
        status = std::string(copied_status);
        return true;
    }

    bool copy_context_entry() {
        return copy_entry_by_id(text_context_menu_entry_id_);
    }

    // Resolves a clicked document link in the conversation or system view.
    // "jing-copy-code:<n>" copies the nth fenced code block of the entry,
    // "jing-copy-entry:<id>" copies the whole entry; links are hit-tested
    // with the same offscreen DocumentHitTester used for text selection.
    bool activate_document_link(float x, float y) {
        if (!session_store || window == nullptr) {
            return false;
        }
        Entry::Channel channel = Entry::Channel::conversation;
        Rect viewport = conversation_viewport_rect();
        EntryViewCache *cache = &conversation_view_cache_;
        float scroll = conversation_scroll_;
        if (!contains(viewport, x, y)) {
            channel = Entry::Channel::system;
            viewport = system_rect();
            cache = &system_view_cache_;
            scroll = system_scroll_;
            if (!contains(viewport, x, y)) {
                return false;
            }
        }
        TextPoint point;
        if (!text_position_at(channel, x, y, point, false)) {
            return false;
        }
        const auto entries = session_store->entries_snapshot();
        if (!entries || point.entry >= entries->size()) {
            return false;
        }
        const Entry &entry = (*entries)[point.entry];
        std::optional<std::size_t> slot;
        for (std::size_t index = 0; index < cache->indices.size();
             ++index) {
            if (cache->indices[index] == point.entry) {
                slot = index;
                break;
            }
        }
        if (!slot) {
            return false;
        }
        float offset = 0.0f;
        float height = 0.0f;
        if (!cache->entry_metrics(*slot, offset, height)) {
            return false;
        }
        libliui::ui::DocumentHitTester *tester = document_hit_tester();
        if (tester == nullptr) {
            return false;
        }
        const float content_width =
            std::max(1.0f, viewport.width - scrollbar_thickness);
        const EntryViewCache::CachedDocument &document =
            cache->document_for_slot(*slot, entry);
        const float local_x = x - viewport.x;
        const float local_y = y - viewport.y + scroll - offset;
        const auto link = tester->link_at(document.desc, content_width,
                                          local_x, local_y);
        if (!link) {
            return false;
        }
        if (!link->hit || link->link.empty()) {
            return false;
        }
        const std::string_view target = link->link;
        constexpr std::string_view code_prefix = "jing-copy-code:";
        constexpr std::string_view entry_prefix = "jing-copy-entry:";
        if (target.starts_with(code_prefix)) {
            std::size_t block_index = 0;
            const std::string_view digits = target.substr(code_prefix.size());
            bool valid = !digits.empty();
            for (const char c : digits) {
                if (c < '0' || c > '9') {
                    valid = false;
                    break;
                }
                block_index = block_index * 10 +
                              static_cast<std::size_t>(c - '0');
            }
            if (!valid) {
                return true;
            }
            std::string body = entry.text;
            if (!entry.artifact_id.empty()) {
                const auto cached = artifact_text_cache_.find(entry.id);
                if (expanded_artifact_entries_.contains(entry.id) &&
                    cached != artifact_text_cache_.end()) {
                    body = cached->second;
                } else {
                    body = strip_artifact_preview(entry.text,
                                                  entry.artifact_id);
                }
            }
            const std::string cleaned = display_clean_text(body);
            const std::vector<std::string> blocks =
                libliui::ui::markdown::code_blocks(cleaned);
            if (block_index < blocks.size() && !blocks[block_index].empty()) {
                (void)window->copy_text(blocks[block_index]);
                status = "已复制代码";
                request_frame();
            }
            return true;
        }
        if (target.starts_with(entry_prefix)) {
            std::uint64_t entry_id = 0;
            const std::string_view digits = target.substr(entry_prefix.size());
            bool valid = !digits.empty();
            for (const char c : digits) {
                if (c < '0' || c > '9') {
                    valid = false;
                    break;
                }
                entry_id = entry_id * 10 +
                           static_cast<std::uint64_t>(c - '0');
            }
            if (valid) {
                (void)copy_entry_by_id(entry_id);
                request_frame();
            }
            return true;
        }
        constexpr std::string_view shell_prefix = "jing-toggle-shell:";
        if (target.starts_with(shell_prefix)) {
            std::uint64_t entry_id = 0;
            const std::string_view digits =
                target.substr(shell_prefix.size());
            bool valid = !digits.empty();
            for (const char c : digits) {
                if (c < '0' || c > '9') {
                    valid = false;
                    break;
                }
                entry_id = entry_id * 10 +
                           static_cast<std::uint64_t>(c - '0');
            }
            if (valid && entry_id != 0) {
                if (expanded_shell_entries_.contains(entry_id)) {
                    expanded_shell_entries_.erase(entry_id);
                    status = "已收起完整输出";
                } else {
                    expanded_shell_entries_.insert(entry_id);
                    status = "已展开完整输出";
                }
                conversation_view_cache_.invalidate_documents();
                system_view_cache_.invalidate_documents();
                world_dirty_ = true;
                request_frame();
            }
            return true;
        }
        // http/https/mailto links open in the desktop's default handler on a
        // worker thread (xdg-open / gio open can take a moment to return).
        if (target.starts_with("http://") ||
            target.starts_with("https://") ||
            target.starts_with("mailto:")) {
            const std::string url(target);
            std::thread([url]() {
                (void)jing::open_external_url(url);
            }).detach();
            status = "正在打开链接…";
            request_frame();
            return true;
        }
        return false;
    }

    // Entry id at a point in the conversation/system/trajectory document,
    // or 0 when the point is not on a stored entry.
    std::uint64_t entry_id_at_point(TextContextMenuTarget target,
                                    float x, float y) {
        if (!session_store) {
            return 0;
        }
        const Entry::Channel channel =
            target == TextContextMenuTarget::system
                ? Entry::Channel::system
                : Entry::Channel::conversation;
        const bool all_channels =
            target == TextContextMenuTarget::trajectory;
        TextPoint point;
        if (!text_position_at(channel, x, y, point, all_channels)) {
            return 0;
        }
        const auto entries = session_store->entries_snapshot();
        if (!entries || point.entry >= entries->size()) {
            return 0;
        }
        return (*entries)[point.entry].id;
    }

    bool sidebar_session_at(float x, float y, std::string &id,
                            bool &archived) const {
        if (!session_store || search_active() ||
            !contains(sidebar_session_viewport(), x, y)) {
            return false;
        }
        const auto session_snapshot =
            session_store->sessions_snapshot();
        const auto &items =
            cached_sidebar_session_items(session_snapshot);
        float row_y = sidebar_session_viewport().y - sidebar_scroll_;
        for (const SidebarSessionItem &item : items) {
            if (y >= row_y && y < row_y + item.height) {
                if (item.header) {
                    return false;
                }
                const auto &sessions = *session_snapshot;
                if (item.session_index >= sessions.size()) {
                    return false;
                }
                id = sessions[item.session_index].id;
                archived = sessions[item.session_index].archived;
                return true;
            }
            row_y += item.height;
        }
        return false;
    }

    bool sidebar_search_result_at(float x, float y,
                                  std::size_t &index) const {
        if (!search_active() ||
            !contains(sidebar_session_viewport(), x, y)) {
            return false;
        }
        const Rect view = sidebar_session_viewport();
        for (std::size_t candidate = 0;
             candidate < search_hits_.size(); ++candidate) {
            const float top =
                view.y + static_cast<float>(candidate) *
                             search_result_height -
                sidebar_scroll_;
            if (y >= top && y < top + search_result_height) {
                index = candidate;
                return true;
            }
        }
        return false;
    }

    void handle_touch(const TouchEvent &event) {
        PointerEvent pointer;
        pointer.time = event.time;
        const auto dispatch = [&](const PointerEvent &value) {
            handle_pointer(value);
            request_frame();
        };
        if (event.type == libliui::core::TouchEventType::down) {
            if (touch_active_) {
                return;
            }
            touch_active_ = true;
            touch_id_ = event.id;
            touch_x_ = event.x;
            touch_y_ = event.y;
            pointer.type = PointerEventType::press;
            pointer.button = PointerButton::left;
            pointer.x = event.x;
            pointer.y = event.y;
            dispatch(pointer);
            return;
        }
        if (!touch_active_ || event.id != touch_id_) {
            return;
        }
        if (event.type == libliui::core::TouchEventType::move) {
            touch_x_ = event.x;
            touch_y_ = event.y;
            pointer.type = PointerEventType::move;
            pointer.x = event.x;
            pointer.y = event.y;
            dispatch(pointer);
            return;
        }
        if (event.type == libliui::core::TouchEventType::up) {
            touch_active_ = false;
            pointer.type = PointerEventType::release;
            pointer.button = PointerButton::left;
            pointer.x = event.x;
            pointer.y = event.y;
            dispatch(pointer);
            return;
        }
        if (event.type == libliui::core::TouchEventType::cancel) {
            touch_active_ = false;
            pointer.type = PointerEventType::release;
            pointer.button = PointerButton::left;
            pointer.x = touch_x_;
            pointer.y = touch_y_;
            pointer.cancelled = true;
            dispatch(pointer);
        }
    }

    void handle_pointer(const PointerEvent &event) {
        text_input_external_ = true;
        if (rename_session_dialog_open_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(rename_session_ok_rect(), event.x,
                             event.y)) {
                    (void)confirm_rename_session();
                } else if (contains(rename_session_cancel_rect(),
                                    event.x, event.y)) {
                    close_rename_session_dialog();
                }
            }
            return;
        }
        if (delete_session_pending_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(delete_session_confirm_ok_rect(), event.x,
                             event.y)) {
                    (void)confirm_delete_archived_session();
                } else if (contains(
                               delete_session_confirm_cancel_rect(),
                               event.x, event.y)) {
                    delete_session_pending_.reset();
                    status = "已取消删除";
                    request_frame();
                }
            }
            return;
        }
        if (archive_panel_open_ && !pending_question_ &&
            !approval_command_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(archive_close_rect(), event.x, event.y)) {
                    archive_panel_open_ = false;
                    request_frame();
                    return;
                }
                for (std::size_t index = 0;
                     index < archive_sessions_snapshot_.size() &&
                     index < archive_panel_rows;
                     ++index) {
                    if (contains(archive_open_rect(index),
                                 event.x, event.y)) {
                        const std::string id =
                            archive_sessions_snapshot_[index].id;
                        if (open_conversation(id)) {
                            archive_panel_open_ = false;
                            status = "已打开归档会话";
                        }
                        request_frame();
                        return;
                    }
                }
            }
            return;
        }
        if (operations_panel_open_ && !pending_question_ &&
            !approval_command_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(operations_close_rect(), event.x,
                             event.y)) {
                    operations_panel_open_ = false;
                    request_frame();
                    return;
                }
                for (std::size_t index = 0;
                     index < operations_snapshot_.size() &&
                     index < operations_panel_rows;
                     ++index) {
                    const jing::Operation &operation =
                        operations_snapshot_[index];
                    if (operation.tool == "shell" &&
                        jing::shell_command_read_only(operation.command) &&
                        contains(operations_replay_rect(index),
                                 event.x, event.y)) {
                        if (agent) {
                            const std::string replay =
                                agent->replay_read_only_command(
                                    operation.command);
                            status = "重放只读命令: " +
                                     ellipsize_utf8(replay, 100);
                        }
                        request_frame();
                        return;
                    }
                }
            }
            return;
        }
        if (memory_panel_open_ && !pending_question_ &&
            !approval_command_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(memory_close_rect(), event.x, event.y)) {
                    memory_panel_open_ = false;
                    request_frame();
                    return;
                }
                for (std::size_t index = 0;
                     index < memory_notes_snapshot_.size() &&
                     index < memory_notes_panel_rows;
                     ++index) {
                    if (contains(memory_note_delete_rect(index),
                                 event.x, event.y)) {
                        if (session_store &&
                            session_store->delete_memory_note(
                                memory_notes_snapshot_[index].id)) {
                            status = "已删除记忆笔记 #" +
                                     std::to_string(
                                         memory_notes_snapshot_[index].id);
                            refresh_memory_snapshot();
                        }
                        request_frame();
                        return;
                    }
                }
                for (std::size_t index = 0;
                     index < todo_snapshot_.size() &&
                     index < memory_todos_panel_rows;
                     ++index) {
                    if (contains(memory_todo_toggle_rect(index),
                                 event.x, event.y)) {
                        if (session_store &&
                            session_store->has_current()) {
                            std::vector<jing::SessionTodoItem> todos =
                                todo_snapshot_;
                            todos[index].status =
                                todos[index].status == "completed"
                                    ? "pending"
                                    : "completed";
                            if (session_store->set_session_todos(
                                    session_store->current_id(),
                                    todos)) {
                                refresh_memory_snapshot();
                                status = "已更新待办状态";
                            }
                        }
                        request_frame();
                        return;
                    }
                }
            }
            return;
        }
        if (jobs_panel_open_ && !pending_question_ && !approval_command_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                const std::size_t rows = jobs_row_count();
                const std::size_t shell_rows = jobs_snapshot_.size();
                if (contains(jobs_close_rect(rows), event.x, event.y)) {
                    jobs_panel_open_ = false;
                    request_frame();
                    return;
                }
                for (std::size_t index = 0;
                     index < rows && index < jobs_panel_max_rows;
                     ++index) {
                    if (index < shell_rows) {
                        if (!jobs_snapshot_[index].finished &&
                            contains(jobs_row_stop_rect(index, rows),
                                     event.x, event.y)) {
                            if (agent) {
                                (void)agent->request_stop_job(
                                    jobs_snapshot_[index].id);
                                status = "正在停止 " +
                                         jobs_snapshot_[index].id;
                            }
                            request_frame();
                            return;
                        }
                    } else {
                        const jing::JobInfo &job =
                            backup_jobs_snapshot_[index - shell_rows];
                        const bool active =
                            job.status == "queued" ||
                            job.status == "running";
                        if (active &&
                            contains(jobs_row_stop_rect(index, rows),
                                     event.x, event.y)) {
                            if (backup_jobs) {
                                (void)backup_jobs->cancel(job.id);
                                status = "正在取消 " + job.id;
                            }
                            request_frame();
                            return;
                        }
                    }
                }
            }
            return;
        }
        if (pending_question_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                const std::size_t option_count =
                    pending_question_->options.size();
                for (std::size_t index = 0; index < option_count;
                     ++index) {
                    if (contains(question_option_rect(
                                     *pending_question_, index),
                                 event.x, event.y)) {
                        resolve_question(false, index);
                        return;
                    }
                }
                if (pending_question_ &&
                    contains(question_skip_rect(*pending_question_),
                             event.x, event.y)) {
                    resolve_question(true, 0);
                    return;
                }
                if (pending_question_ &&
                    pending_question_->allow_free_text &&
                    question_edit_ &&
                    contains(question_submit_rect(*pending_question_),
                             event.x, event.y)) {
                    std::string text =
                        trim_copy(question_edit_->text());
                    if (!text.empty()) {
                        resolve_question(
                            false,
                            pending_question_->options.size(),
                            std::move(text));
                    }
                    return;
                }
            }
            return;
        }
        if (approval_command_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(approval_allow_rect(), event.x, event.y)) {
                    resolve_approval(true);
                } else if (contains(approval_allow_turn_rect(), event.x,
                                    event.y)) {
                    resolve_approval(true, true);
                } else if (contains(approval_remember_rect(), event.x,
                                    event.y)) {
                    resolve_approval(true, false, true);
                } else if (contains(approval_deny_rect(), event.x,
                                    event.y)) {
                    resolve_approval(false);
                }
            }
            return;
        }
        if (event.type == PointerEventType::press &&
            event.button == PointerButton::left &&
            activate_background_task_row(event.x, event.y)) {
            return;
        }
        if (goal_ && !account_panel_open_ && !model_menu_open_ &&
            !permission_menu_open_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(goal_toggle_rect(), event.x, event.y)) {
                    toggle_goal();
                    return;
                }
                if (contains(goal_clear_rect(), event.x, event.y)) {
                    clear_goal();
                    return;
                }
                if (contains(goal_strip_rect(), event.x, event.y)) {
                    return;
                }
            }
        }
        if (account_panel_open_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(account_close_rect(), event.x, event.y)) {
                    account_panel_open_ = false;
                    host_input_focused_ = false;
                    set_kimi_input_focus(false);
                    snapshot_delete_pending_.clear();
                } else if (contains(account_panel_rect(), event.x,
                                    event.y)) {
                    bool switched_tab = false;
                    for (int index = 0;
                         index < static_cast<int>(
                                     kSettingsTabKeys.size());
                         ++index) {
                        if (!contains(settings_tab_rect(index), event.x,
                                      event.y)) {
                            continue;
                        }
                        SettingsTab tab = SettingsTab::account;
                        if (settings_tab_from_key(
                                kSettingsTabKeys[
                                    static_cast<std::size_t>(index)],
                                tab)) {
                            settings_tab_ = tab;
                            switched_tab = true;
                        }
                        break;
                    }
                    if (switched_tab) {
                        snapshot_delete_pending_.clear();
                        host_input_focused_ = false;
                        set_kimi_input_focus(false);
                        host_delete_pending_.clear();
                    }
                    if (!switched_tab &&
                        settings_tab_ == SettingsTab::account &&
                        contains(auth_mode_button_rect(0), event.x, event.y)) {
                        (void)settings_action("jing.settings.auth_mode.auto");
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::account &&
                               contains(auth_mode_button_rect(1), event.x, event.y)) {
                        (void)settings_action("jing.settings.auth_mode.account");
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::account &&
                               contains(auth_mode_button_rect(2), event.x, event.y)) {
                        (void)settings_action("jing.settings.auth_mode.key");
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::account &&
                               contains(web_chat_button_rect(), event.x, event.y)) {
                        (void)settings_action("jing.settings.web_chat");
                    } else if (!switched_tab &&
                        settings_tab_ == SettingsTab::account &&
                        contains(kimi_key_field_rect(), event.x,
                                 event.y)) {
                        set_kimi_input_focus(true);
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::account &&
                               contains(kimi_key_save_rect(), event.x,
                                        event.y)) {
                        set_kimi_input_focus(false);
                        save_kimi_api_key();
                    } else if (!switched_tab &&
                        settings_tab_ == SettingsTab::account &&
                        contains(account_action_rect(), event.x,
                                 event.y) &&
                        !account_busy_.load() && account) {
                        set_kimi_input_focus(false);
                        if (account->logged_in()) {
                            start_account_logout();
                        } else {
                            start_account_login();
                        }
                    } else if (!switched_tab &&
                               settings_tab_ ==
                                   SettingsTab::workspace &&
                               contains(workspace_pick_rect(), event.x,
                                        event.y) &&
                               !path_picker_busy_.load()) {
                        start_directory_picker(
                            PathPickerTarget::workspace);
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::backup &&
                               !busy_) {
                        if (contains(backup_git_pick_rect(), event.x,
                                     event.y) &&
                            !path_picker_busy_.load()) {
                            start_directory_picker(
                                PathPickerTarget::git_backup);
                        } else if (contains(backup_git_run_rect(),
                                            event.x, event.y) &&
                                   !git_backup_busy_.load()) {
                            start_git_backup();
                        } else if (contains(backup_git_auto_rect(),
                                            event.x, event.y) &&
                                   !git_backup_busy_.load()) {
                            toggle_git_backup_enabled();
                        } else if (contains(
                                       backup_git_history_rect(),
                                       event.x, event.y) &&
                                   !git_backup_busy_.load()) {
                            toggle_git_history_retention();
                        } else if (contains(backup_state_pick_rect(),
                                            event.x, event.y) &&
                                   !path_picker_busy_.load()) {
                            start_directory_picker(
                                PathPickerTarget::state_backup);
                        } else if (contains(backup_state_run_rect(),
                                            event.x, event.y) &&
                                   !state_backup_busy_.load()) {
                            start_state_backup();
                        } else if (contains(
                                       backup_state_retention_rect(),
                                       event.x, event.y) &&
                                   !state_backup_busy_.load() &&
                                   !path_picker_busy_.load()) {
                            toggle_state_retention();
                        } else if (contains(
                                       backup_snapshot_init_rect(),
                                       event.x, event.y) &&
                                   !snapshot_busy_.load()) {
                            snapshot_delete_pending_.clear();
                            start_snapshot_operation(
                                SnapshotOperation::
                                    initialize_subvolume);
                        } else if (contains(
                                       backup_snapshot_create_rect(),
                                       event.x, event.y) &&
                                   !snapshot_busy_.load()) {
                            snapshot_delete_pending_.clear();
                            start_snapshot_operation(
                                SnapshotOperation::create);
                        } else if (contains(
                                       backup_snapshot_auto_rect(),
                                       event.x, event.y) &&
                                   !snapshot_busy_.load()) {
                            snapshot_delete_pending_.clear();
                            toggle_btrfs_snapshot_enabled();
                        } else if (contains(backup_helper_cache_rect(),
                                            event.x, event.y) &&
                                   !snapshot_busy_.load()) {
                            toggle_helper_auth_cache();
                        } else if (!snapshot_busy_.load()) {
                            const auto snapshots = snapshot_names();
                            for (int index = 0; index < 3; ++index) {
                                if (!contains(
                                        snapshot_delete_rect(index),
                                        event.x, event.y) ||
                                    index >= static_cast<int>(
                                                 snapshots.size())) {
                                    continue;
                                }
                                const std::string &name =
                                    snapshots[static_cast<std::size_t>(
                                        index)];
                                if (snapshot_delete_pending_ == name) {
                                    snapshot_delete_pending_.clear();
                                    start_snapshot_operation(
                                        SnapshotOperation::remove, name);
                                } else {
                                    snapshot_delete_pending_ = name;
                                    snapshot_note_ =
                                        "再次点击确认删除: " + name;
                                }
                                break;
                            }
                        }
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::hosts) {
                        const auto hosts = configured_hosts();
                        if (contains(host_toggle_rect(), event.x, event.y)) {
                            if (!remote_session_) {
                                toggle_remote_connections_enabled();
                            }
                        } else if (contains(host_input_rect(), event.x,
                                            event.y)) {
                            if (!remote_session_) {
                                host_input_focused_ = true;
                                set_input_focus(false);
                                request_frame();
                            }
                        } else if (contains(host_add_rect(), event.x,
                                            event.y)) {
                            if (!remote_session_ &&
                                !host_probe_busy_.load()) {
                                (void)start_add_remote_host();
                            }
                        } else {
                            const std::size_t visible =
                                std::min<std::size_t>(hosts.size() + 1, 4);
                            for (std::size_t index = 0; index < visible;
                                 ++index) {
                                if (index > 0 && !remote_session_ &&
                                    contains(host_delete_rect(
                                                 static_cast<int>(index)),
                                             event.x, event.y)) {
                                    (void)delete_remote_host(
                                        hosts[index - 1].name);
                                    break;
                                }
                                if (!contains(host_row_rect(
                                                  static_cast<int>(index)),
                                              event.x, event.y)) {
                                    continue;
                                }
                                (void)open_host_window(
                                    index == 0
                                        ? std::string{}
                                        : hosts[index - 1].name);
                                break;
                            }
                        }
                    } else if (!switched_tab &&
                               settings_tab_ ==
                                   SettingsTab::recovery &&
                               !recovery_busy_.load()) {
                        if (!recovery_backup_) {
                            const auto backups =
                                recovery_backups();
                            for (int index = 0; index < 8;
                                 ++index) {
                                if (!contains(
                                        recovery_backup_row_rect(
                                            index),
                                        event.x, event.y) ||
                                    index >= static_cast<int>(
                                                 backups.size())) {
                                    continue;
                                }
                                start_recovery_compare(
                                    backups[static_cast<std::size_t>(
                                        index)]);
                                break;
                            }
                        } else if (contains(
                                       recovery_back_rect(),
                                       event.x, event.y)) {
                            recovery_backup_.reset();
                            recovery_files_.clear();
                            recovery_selected_.clear();
                            recovery_scroll_ = 0;
                            recovery_note_.clear();
                        } else if (contains(
                                       recovery_restore_selected_rect(),
                                       event.x, event.y)) {
                            start_recovery_restore(false);
                        } else if (contains(
                                       recovery_restore_all_rect(),
                                       event.x, event.y)) {
                            start_recovery_restore(true);
                        } else if (contains(
                                       recovery_export_rect(),
                                       event.x, event.y) &&
                                   !path_picker_busy_.load()) {
                            start_directory_picker(
                                PathPickerTarget::recovery_export);
                        } else {
                            for (int row = 0; row < 7; ++row) {
                                if (!contains(
                                        recovery_file_row_rect(row),
                                        event.x, event.y)) {
                                    continue;
                                }
                                const std::size_t index =
                                    recovery_scroll_ +
                                    static_cast<std::size_t>(row);
                                if (index < recovery_files_.size() &&
                                    index <
                                        recovery_selected_.size()) {
                                    recovery_selected_[index] =
                                        recovery_selected_[index] == 0
                                            ? 1
                                            : 0;
                                }
                                break;
                            }
                        }
                    }
                } else if (!contains(account_panel_rect(), event.x,
                                     event.y)) {
                    account_panel_open_ = false;
                    host_input_focused_ = false;
                    set_kimi_input_focus(false);
                    snapshot_delete_pending_.clear();
                }
                request_frame();
            } else if (event.type == PointerEventType::scroll &&
                       settings_tab_ == SettingsTab::recovery &&
                       recovery_backup_ &&
                       !recovery_busy_.load()) {
                if (recovery_files_.size() > 7) {
                    const std::size_t max_scroll =
                        recovery_files_.size() - 7;
                    if (event.scroll_y > 0.0f &&
                        recovery_scroll_ < max_scroll) {
                        ++recovery_scroll_;
                    } else if (event.scroll_y < 0.0f &&
                               recovery_scroll_ > 0) {
                        --recovery_scroll_;
                    }
                }
                request_frame();
            }
            return;
        }
        if (permission_menu_open_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                bool selected = false;
                for (std::size_t index = 0;
                     index < kPermissionKeys.size(); ++index) {
                    if (contains(
                            permission_menu_row_rect(
                                static_cast<int>(index)),
                            event.x, event.y)) {
                        const auto mode =
                            jing::parse_permission_mode(
                                kPermissionKeys[index]);
                        if (mode) {
                            select_permission_mode(*mode);
                        }
                        selected = true;
                        break;
                    }
                }
                if (!selected) {
                    permission_menu_open_ = false;
                    request_frame();
                }
            }
            return;
        }
        if (model_menu_open_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                const std::string current_model =
                    agent ? agent->model() : default_model;
                const std::string current_effort =
                    agent ? agent->reasoning_effort()
                          : default_reasoning_effort;
                bool selected = false;
                const std::vector<std::string> models =
                    available_models();
                for (std::size_t index = 0;
                     index < models.size(); ++index) {
                    if (contains(
                            model_menu_model_row_rect(
                                static_cast<int>(index),
                                models.size()),
                            event.x, event.y)) {
                        select_model_settings(
                            models[index],
                            current_effort);
                        selected = true;
                        break;
                    }
                }
                if (!selected) {
                    for (std::size_t index = 0;
                         index < kReasoningEfforts.size(); ++index) {
                        if (contains(
                                model_menu_effort_row_rect(
                                    static_cast<int>(index),
                                    models.size()),
                                event.x, event.y)) {
                            select_model_settings(
                                current_model,
                                std::string(kReasoningEfforts[index]));
                            selected = true;
                            break;
                        }
                    }
                }
                if (!selected) {
                    model_menu_open_ = false;
                    request_frame();
                }
            }
            return;
        }
        if (text_context_menu_target_ !=
            TextContextMenuTarget::none) {
            if (event.type == PointerEventType::press) {
                if (event.button == PointerButton::left &&
                    contains(text_context_menu_rect(), event.x,
                             event.y)) {
                    for (int index = 0;
                         index < text_context_menu_count();
                         ++index) {
                        if (!contains(
                                text_context_menu_item_rect(index),
                                event.x, event.y)) {
                            continue;
                        }
                        const bool enabled =
                            text_context_menu_enabled(index);
                        if (enabled) {
                            text_context_menu_action(index);
                        }
                        text_context_menu_target_ =
                            TextContextMenuTarget::none;
                        request_frame();
                        return;
                    }
                }
                text_context_menu_target_ =
                    TextContextMenuTarget::none;
                request_frame();
                return;
            }
            if (event.type == PointerEventType::scroll) {
                text_context_menu_target_ =
                    TextContextMenuTarget::none;
                request_frame();
                return;
            }
        }
        if (session_context_menu_open_) {
            if (event.type == PointerEventType::press) {
                int hit = -1;
                if (event.button == PointerButton::left) {
                    for (int index = 0;
                         index < session_context_menu_count(); ++index) {
                        if (contains(
                                session_context_menu_item_rect(index),
                                event.x, event.y)) {
                            hit = index;
                            break;
                        }
                    }
                }
                if (hit >= 0) {
                    const std::string id = session_context_menu_id_;
                    const bool archived = session_context_menu_archived_;
                    session_context_menu_open_ = false;
                    if (hit == 0) {
                        (void)archive_conversation(id, !archived);
                    } else if (hit == 1) {
                        open_rename_session_dialog(id);
                    } else {
                        (void)request_delete_archived_session(id);
                    }
                    return;
                }
                session_context_menu_open_ = false;
                request_frame();
                return;
            }
            if (event.type == PointerEventType::scroll) {
                session_context_menu_open_ = false;
                request_frame();
                return;
            }
        }
        if (event.type == PointerEventType::press &&
            event.button == PointerButton::right) {
            if (search_focused_ &&
                !contains(sidebar_search_rect(), event.x, event.y)) {
                set_search_focus(false);
            }
            std::string id;
            bool archived = false;
            if (sidebar_session_at(event.x, event.y, id, archived)) {
                session_context_menu_open_ = true;
                session_context_menu_id_ = id;
                session_context_menu_archived_ = archived;
                session_context_menu_x_ = event.x;
                session_context_menu_y_ = event.y;
                text_context_menu_target_ =
                    TextContextMenuTarget::none;
                text_context_menu_branch_entry_ = 0;
                text_context_menu_entry_id_ = 0;
                model_menu_open_ = false;
                permission_menu_open_ = false;
            } else if (contains(input_field_rect(), event.x,
                                event.y)) {
                session_context_menu_open_ = false;
                if (!input_focused_) {
                    set_input_focus(true);
                }
                if (input_edit_) {
                    (void)input_edit_->clear_preedit();
                }
                text_context_menu_target_ =
                    TextContextMenuTarget::input;
                text_context_menu_branch_entry_ = 0;
                text_context_menu_entry_id_ = 0;
                text_context_menu_x_ = event.x;
                text_context_menu_y_ = event.y;
            } else if (contains(conversation_viewport_rect(),
                                event.x, event.y)) {
                session_context_menu_open_ = false;
                text_context_menu_target_ =
                    center_tab_ == CenterTab::trajectory
                        ? TextContextMenuTarget::trajectory
                        : TextContextMenuTarget::conversation;
                text_context_menu_branch_entry_ =
                    branchable_entry_at(text_context_menu_target_,
                                        event.x, event.y);
                text_context_menu_entry_id_ = entry_id_at_point(
                    text_context_menu_target_, event.x, event.y);
                text_context_menu_x_ = event.x;
                text_context_menu_y_ = event.y;
                if (input_focused_) {
                    set_input_focus(false);
                }
            } else if (contains(system_rect(), event.x, event.y)) {
                session_context_menu_open_ = false;
                text_context_menu_target_ =
                    TextContextMenuTarget::system;
                text_context_menu_branch_entry_ = 0;
                text_context_menu_entry_id_ = entry_id_at_point(
                    TextContextMenuTarget::system, event.x, event.y);
                text_context_menu_x_ = event.x;
                text_context_menu_y_ = event.y;
                if (input_focused_) {
                    set_input_focus(false);
                }
            } else {
                session_context_menu_open_ = false;
                text_context_menu_target_ =
                    TextContextMenuTarget::none;
                text_context_menu_branch_entry_ = 0;
                text_context_menu_entry_id_ = 0;
            }
            request_frame();
            return;
        }
        if (event.type == PointerEventType::press &&
            event.button == PointerButton::middle) {
            if (begin_content_pan(event.x, event.y)) {
                return;
            }
            return;
        }
        if (content_pan_target_ != ContentPanTarget::none) {
            if (event.type == PointerEventType::move) {
                update_content_pan(event.y);
                return;
            }
            if (event.type == PointerEventType::release ||
                event.type == PointerEventType::leave ||
                event.cancelled) {
                end_content_pan();
                request_frame();
                return;
            }
        }
        if (scroll_drag_target_ != ScrollDragTarget::none) {
            if (event.type == PointerEventType::move) {
                update_scroll_drag(event.y);
                return;
            }
            if (event.type == PointerEventType::release) {
                scroll_drag_target_ = ScrollDragTarget::none;
                request_frame();
                return;
            }
        }
        if (handle_text_selection_drag(event)) {
            return;
        }
        if (input_dragging_) {
            if (event.type == PointerEventType::move) {
                if (input_edit_) {
                    (void)input_edit_->set_selection(
                        input_edit_->anchor(),
                        input_offset_from_point(event.x, event.y));
                }
                request_frame();
                return;
            }
            if (event.type == PointerEventType::release) {
                input_dragging_ = false;
                request_frame();
                return;
            }
        }
        if (event.type == PointerEventType::scroll) {
            if (contains(sidebar_rect(), event.x, event.y)) {
                const float previous = sidebar_scroll_target_;
                sidebar_scroll_target_ = std::clamp(
                    sidebar_scroll_target_ + event.scroll_y, 0.0f,
                    sidebar_max_scroll());
                if (sidebar_scroll_target_ != previous) {
                    start_scroll_animation();
                }
            } else if (contains(conversation_viewport_rect(), event.x,
                                event.y)) {
                if (center_tab_ == CenterTab::trajectory) {
                    const float previous =
                        trajectory_scroll_target_;
                    trajectory_scroll_target_ = std::clamp(
                        trajectory_scroll_target_ + event.scroll_y,
                        0.0f, trajectory_max_scroll());
                    trajectory_scroll_to_bottom_ = false;
                    if (trajectory_scroll_target_ != previous) {
                        start_scroll_animation();
                    }
                } else {
                    const float previous =
                        conversation_scroll_target_;
                    conversation_scroll_target_ = std::clamp(
                        conversation_scroll_target_ + event.scroll_y,
                        0.0f, conversation_max_scroll());
                    conversation_scroll_to_bottom_ = false;
                    conversation_follow_live_ =
                        conversation_scroll_target_ >=
                        conversation_max_scroll() - 1.0f;
                    if (conversation_scroll_target_ != previous) {
                        start_scroll_animation();
                    }
                }
            } else if (contains(right_rect(), event.x, event.y)) {
                const float previous = system_scroll_target_;
                system_scroll_target_ = std::clamp(
                    system_scroll_target_ + event.scroll_y, 0.0f,
                    system_max_scroll());
                system_scroll_to_bottom_ = false;
                if (system_scroll_target_ != previous) {
                    start_scroll_animation();
                }
            } else if (contains(input_field_rect(), event.x,
                                event.y)) {
                if (event.scroll_y > 0.0f) {
                    input_scroll_line_ += 1;
                } else if (event.scroll_y < 0.0f &&
                           input_scroll_line_ > 0) {
                    input_scroll_line_ -= 1;
                }
            }
            request_frame();
            return;
        }
        if (event.type != PointerEventType::press ||
            event.button != PointerButton::left) {
            return;
        }
        if (contains(sidebar_search_field_rect(), event.x,
                     event.y)) {
            if (!search_focused_) {
                if (search_edit_) {
                    const std::size_t end =
                        search_edit_->text().size();
                    (void)search_edit_->set_selection(end, end);
                }
                set_search_focus(true);
            }
            request_frame();
            return;
        }
        if (contains(sidebar_search_scope_rect(), event.x,
                     event.y)) {
            search_current_only_ = !search_current_only_;
            search_refresh();
            return;
        }
        if (search_active()) {
            std::size_t hit_index = 0;
            if (sidebar_search_result_at(event.x, event.y,
                                         hit_index)) {
                (void)open_search_hit(hit_index);
                return;
            }
        }
        if (search_focused_ &&
            !contains(sidebar_search_rect(), event.x, event.y)) {
            set_search_focus(false);
        }
        if (begin_scroll_drag(event.x, event.y)) {
            return;
        }
        if (event.type == PointerEventType::press &&
            event.button == PointerButton::left &&
            center_tab_ != CenterTab::trajectory &&
            activate_document_link(event.x, event.y)) {
            return;
        }
        if (event.type == PointerEventType::press &&
            event.button == PointerButton::left &&
            center_tab_ != CenterTab::trajectory &&
            (toggle_entry_at(event, Entry::Channel::conversation) ||
             toggle_entry_at(event, Entry::Channel::system))) {
            return;
        }
        if (handle_text_selection_press(event)) {
            return;
        }
        clear_text_selection();
        if (contains(sidebar_archive_rect(), event.x, event.y)) {
            archive_panel_open_ = !archive_panel_open_;
            if (archive_panel_open_) {
                refresh_archive_snapshot();
                operations_panel_open_ = false;
                memory_panel_open_ = false;
                account_panel_open_ = false;
                jobs_panel_open_ = false;
                model_menu_open_ = false;
                permission_menu_open_ = false;
                session_context_menu_open_ = false;
            }
            request_frame();
            return;
        }
        if (contains(sidebar_operations_rect(), event.x, event.y)) {
            operations_panel_open_ = !operations_panel_open_;
            if (operations_panel_open_) {
                refresh_operations_snapshot();
                archive_panel_open_ = false;
                memory_panel_open_ = false;
                account_panel_open_ = false;
                jobs_panel_open_ = false;
                model_menu_open_ = false;
                permission_menu_open_ = false;
                session_context_menu_open_ = false;
            }
            request_frame();
            return;
        }
        if (contains(sidebar_memory_rect(), event.x, event.y)) {
            memory_panel_open_ = !memory_panel_open_;
            if (memory_panel_open_) {
                refresh_memory_snapshot();
                archive_panel_open_ = false;
                operations_panel_open_ = false;
                account_panel_open_ = false;
                jobs_panel_open_ = false;
                model_menu_open_ = false;
                permission_menu_open_ = false;
                session_context_menu_open_ = false;
            }
            request_frame();
            return;
        }
        if (contains(sidebar_settings_rect(), event.x, event.y)) {
            account_panel_open_ = true;
            memory_panel_open_ = false;
            operations_panel_open_ = false;
            archive_panel_open_ = false;
            model_menu_open_ = false;
            permission_menu_open_ = false;
            request_frame();
            return;
        }
        if (contains(sidebar_new_chat_rect(), event.x, event.y)) {
            (void)new_conversation();
            return;
        }
        if (contains(sidebar_fork_rect(), event.x, event.y)) {
            (void)fork_conversation();
            return;
        }
        if (contains(sidebar_export_rect(), event.x, event.y)) {
            (void)export_conversation();
            return;
        }
        if (contains(jobs_button_rect(), event.x, event.y)) {
            if (jobs_row_count() > 0 || jobs_panel_open_) {
                jobs_panel_open_ = !jobs_panel_open_;
                if (jobs_panel_open_) {
                    model_menu_open_ = false;
                    permission_menu_open_ = false;
                    session_context_menu_open_ = false;
                }
                request_frame();
            }
            return;
        }
        if (busy_ && agent &&
            contains(system_action_rect(), event.x, event.y)) {
            (void)cancel_current_turn();
            return;
        }
        if (contains(sidebar_session_viewport(), event.x, event.y) &&
            session_store) {
            std::string id;
            bool archived = false;
            if (sidebar_session_at(event.x, event.y, id, archived)) {
                (void)open_conversation(id);
            }
            return;
        }
        if (contains(send_button_rect(), event.x, event.y)) {
            send_wish();
            return;
        }
        if (contains(desktop_control_button_rect(), event.x, event.y)) {
            toggle_desktop_control();
            return;
        }
        if (contains(permission_settings_button_rect(), event.x,
                     event.y)) {
            if (!busy_) {
                permission_menu_open_ = !permission_menu_open_;
                model_menu_open_ = false;
                request_frame();
            }
            return;
        }
        if (contains(model_settings_button_rect(), event.x, event.y)) {
            if (!busy_) {
                model_menu_open_ = !model_menu_open_;
                permission_menu_open_ = false;
                request_frame();
            }
            return;
        }
        if (contains(input_field_rect(), event.x, event.y)) {
            if (!input_focused_) {
                set_input_focus(true);
            }
            const std::size_t offset =
                input_offset_from_point(event.x, event.y);
            if (event.click_count >= 3) {
                input_select_line_at(offset);
                input_dragging_ = false;
                request_frame();
                return;
            }
            if (event.click_count == 2 || event.double_click) {
                input_select_word_at(offset);
                input_dragging_ = false;
                request_frame();
                return;
            }
            const bool extend =
                (input_modifiers_ & key_mod_shift) != 0;
            if (input_edit_) {
                (void)input_edit_->set_selection(
                    extend ? input_edit_->anchor() : offset, offset);
            }
            input_dragging_ = true;
            request_frame();
            return;
        }
        if (contains(input_panel_rect(), event.x, event.y)) {
            if (!input_focused_) {
                set_input_focus(true);
            }
            if (input_edit_) {
                const std::size_t end = input_edit_->text().size();
                (void)input_edit_->set_selection(end, end);
            }
            input_dragging_ = false;
            request_frame();
            return;
        }
        set_input_focus(false);
    }

    void handle_key(const KeyEvent &event) {
        text_input_external_ = true;
        if (input_focused_) {
            input_modifiers_ = event.mods;
        }
        if (!event.pressed) {
            return;
        }
        if (rename_session_dialog_open_) {
            if (event.keysym == XKB_KEY_Escape) {
                close_rename_session_dialog();
                return;
            }
            if (event.keysym == XKB_KEY_Return ||
                event.keysym == XKB_KEY_KP_Enter) {
                if (!event.repeat) {
                    (void)confirm_rename_session();
                }
                return;
            }
            if (rename_edit_) {
                const bool ctrl = (event.mods & key_mod_ctrl) != 0;
                if (event.keysym == XKB_KEY_BackSpace) {
                    (void)rename_edit_->delete_backward(ctrl);
                    request_frame();
                    return;
                }
                if (event.keysym == XKB_KEY_Delete) {
                    (void)rename_edit_->delete_forward(ctrl);
                    request_frame();
                    return;
                }
                if (ctrl &&
                    (event.keysym == XKB_KEY_a ||
                     event.keysym == XKB_KEY_A)) {
                    (void)rename_edit_->select_all();
                    request_frame();
                    return;
                }
                const bool modifier =
                    (event.mods & (key_mod_ctrl | key_mod_alt |
                                   key_mod_super)) != 0;
                if (!modifier && !event.text.empty()) {
                    (void)rename_edit_->insert_text(event.text);
                    request_frame();
                }
            }
            return;
        }
        if (delete_session_pending_) {
            if (event.keysym == XKB_KEY_Escape) {
                delete_session_pending_.reset();
                status = "已取消删除";
                request_frame();
            } else if (!event.repeat &&
                       (event.keysym == XKB_KEY_Return ||
                        event.keysym == XKB_KEY_KP_Enter)) {
                (void)confirm_delete_archived_session();
            }
            return;
        }
        if (pending_question_) {
            if (event.keysym == XKB_KEY_Escape) {
                resolve_question(true, 0);
                return;
            }
            if (pending_question_->allow_free_text && question_edit_) {
                const auto result =
                    question_edit_->handle_key(event);
                if (result) {
                    if (result->action ==
                        libliui::ui::TextEditKeyAction::submit) {
                        std::string text =
                            trim_copy(question_edit_->text());
                        if (!text.empty()) {
                            resolve_question(
                                false,
                                pending_question_->options.size(),
                                std::move(text));
                        }
                    } else if (result->action ==
                               libliui::ui::TextEditKeyAction::cancel) {
                        resolve_question(true, 0);
                    } else if (result->action ==
                               libliui::ui::TextEditKeyAction::paste) {
                        if (window != nullptr) {
                            (void)window->request_paste_text();
                        }
                    } else if (result->action ==
                                   libliui::ui::TextEditKeyAction::copy ||
                               result->action ==
                                   libliui::ui::TextEditKeyAction::cut) {
                        if (question_edit_->has_selection() &&
                            window != nullptr) {
                            (void)window->copy_text(std::string(
                                question_edit_->selection()));
                            if (result->action ==
                                libliui::ui::TextEditKeyAction::cut) {
                                (void)question_edit_
                                    ->erase_selection();
                            }
                        }
                    }
                }
                request_frame();
                return;
            }
            if (event.keysym >= XKB_KEY_1 &&
                event.keysym <= XKB_KEY_9) {
                const std::size_t index = static_cast<std::size_t>(
                    event.keysym - XKB_KEY_1);
                if (index < pending_question_->options.size()) {
                    resolve_question(false, index);
                }
            }
            return;
        }
        if (approval_command_) {
            if (!event.repeat &&
                (event.keysym == XKB_KEY_Return ||
                 event.keysym == XKB_KEY_KP_Enter)) {
                resolve_approval(true);
            } else if (!event.repeat &&
                       (event.keysym == XKB_KEY_a ||
                        event.keysym == XKB_KEY_A)) {
                resolve_approval(true, true);
            } else if (event.keysym == XKB_KEY_Escape) {
                resolve_approval(false);
            }
            return;
        }
        if (archive_panel_open_ && event.keysym == XKB_KEY_Escape) {
            archive_panel_open_ = false;
            request_frame();
            return;
        }
        if (operations_panel_open_ && event.keysym == XKB_KEY_Escape) {
            operations_panel_open_ = false;
            request_frame();
            return;
        }
        if (memory_panel_open_ && event.keysym == XKB_KEY_Escape) {
            memory_panel_open_ = false;
            request_frame();
            return;
        }
        if (jobs_panel_open_ && event.keysym == XKB_KEY_Escape) {
            jobs_panel_open_ = false;
            request_frame();
            return;
        }
        if (account_panel_open_ && settings_tab_ == SettingsTab::account &&
            kimi_input_focused_) {
            if (event.keysym == XKB_KEY_Escape) {
                set_kimi_input_focus(false);
                request_frame();
                return;
            }
            if (event.keysym == XKB_KEY_Return ||
                event.keysym == XKB_KEY_KP_Enter) {
                if (!event.repeat) {
                    set_kimi_input_focus(false);
                    save_kimi_api_key();
                }
                return;
            }
            if (event.keysym == XKB_KEY_BackSpace) {
                if (kimi_edit_) {
                    (void)kimi_edit_->delete_backward();
                }
                request_frame();
                return;
            }
            if (event.keysym == XKB_KEY_Delete) {
                if (kimi_edit_) {
                    (void)kimi_edit_->delete_forward();
                }
                request_frame();
                return;
            }
            const bool ctrl =
                (event.mods & key_mod_ctrl) != 0;
            if (ctrl &&
                (event.keysym == XKB_KEY_v ||
                 event.keysym == XKB_KEY_V)) {
                if (window != nullptr) {
                    (void)window->request_paste_text();
                }
                return;
            }
            const bool modifier = (event.mods &
                                   (key_mod_ctrl | key_mod_alt |
                                    key_mod_super)) != 0;
            if (!modifier && !event.text.empty()) {
                if (kimi_edit_) {
                    (void)kimi_edit_->insert_text(event.text);
                }
                request_frame();
            }
            return;
        }
        if (account_panel_open_ && settings_tab_ == SettingsTab::hosts &&
            host_input_focused_) {
            if (event.keysym == XKB_KEY_Escape) {
                host_input_focused_ = false;
                request_frame();
                return;
            }
            if (event.keysym == XKB_KEY_Return ||
                event.keysym == XKB_KEY_KP_Enter) {
                if (!event.repeat) {
                    (void)start_add_remote_host();
                }
                return;
            }
            if (event.keysym == XKB_KEY_BackSpace) {
                if (host_edit_) {
                    (void)host_edit_->delete_backward();
                }
                request_frame();
                return;
            }
            if (event.keysym == XKB_KEY_Delete) {
                if (host_edit_) {
                    (void)host_edit_->delete_forward();
                }
                request_frame();
                return;
            }
            const bool modifier = (event.mods &
                                   (key_mod_ctrl | key_mod_alt |
                                    key_mod_super)) != 0;
            if (!modifier && !event.text.empty()) {
                if (host_edit_) {
                    (void)host_edit_->insert_text(event.text);
                }
                request_frame();
            }
            return;
        }
        if (account_panel_open_ && event.keysym == XKB_KEY_Escape) {
            account_panel_open_ = false;
            host_input_focused_ = false;
            request_frame();
            return;
        }
        if (model_menu_open_ && event.keysym == XKB_KEY_Escape) {
            model_menu_open_ = false;
            request_frame();
            return;
        }
        if (permission_menu_open_ && event.keysym == XKB_KEY_Escape) {
            permission_menu_open_ = false;
            request_frame();
            return;
        }
        if (session_context_menu_open_ &&
            event.keysym == XKB_KEY_Escape) {
            session_context_menu_open_ = false;
            request_frame();
            return;
        }
        if (text_context_menu_target_ !=
                TextContextMenuTarget::none &&
            event.keysym == XKB_KEY_Escape) {
            text_context_menu_target_ =
                TextContextMenuTarget::none;
            request_frame();
            return;
        }
        if (text_context_menu_target_ !=
            TextContextMenuTarget::none) {
            text_context_menu_target_ =
                TextContextMenuTarget::none;
            request_frame();
        }
        if (account_panel_open_ || model_menu_open_ ||
            permission_menu_open_) {
            return;
        }
        const bool search_ctrl = (event.mods & key_mod_ctrl) != 0;
        if (search_ctrl &&
            (event.keysym == XKB_KEY_f ||
             event.keysym == XKB_KEY_F)) {
            if (!search_focused_) {
                if (search_edit_) {
                    (void)search_edit_->select_all();
                }
                set_search_focus(true);
            }
            return;
        }
        if (search_focused_) {
            if (!search_edit_) {
                return;
            }
            if (!search_edit_->preedit().empty()) {
                return;
            }
            if (event.keysym == XKB_KEY_Escape) {
                set_search_focus(false);
                return;
            }
            if (event.keysym == XKB_KEY_Return ||
                event.keysym == XKB_KEY_KP_Enter) {
                if (!search_hits_.empty()) {
                    (void)open_search_hit(0);
                } else {
                    search_refresh();
                }
                return;
            }
            const bool shift =
                (event.mods & key_mod_shift) != 0;
            if (event.keysym == XKB_KEY_Left ||
                event.keysym == XKB_KEY_Right ||
                event.keysym == XKB_KEY_Home ||
                event.keysym == XKB_KEY_End) {
                const std::string_view query = search_text();
                std::size_t target = search_edit_->cursor();
                if (!shift && search_has_selection()) {
                    const auto [begin, end] = search_selection();
                    target = event.keysym == XKB_KEY_Left ||
                                     event.keysym == XKB_KEY_Home
                                 ? begin
                                 : end;
                } else if (event.keysym == XKB_KEY_Left) {
                    target = search_ctrl
                                 ? previous_word(query, target)
                                 : previous_codepoint(query, target);
                } else if (event.keysym == XKB_KEY_Right) {
                    target = search_ctrl
                                 ? next_word(query, target)
                                 : next_codepoint(query, target);
                } else if (event.keysym == XKB_KEY_Home) {
                    target = 0;
                } else {
                    target = query.size();
                }
                search_set_cursor(target, shift);
                request_frame();
                return;
            }
            if (search_ctrl && event.keysym == XKB_KEY_a) {
                (void)search_edit_->select_all();
                request_frame();
                return;
            }
            if (search_ctrl &&
                (event.keysym == XKB_KEY_c ||
                 event.keysym == XKB_KEY_x)) {
                if (search_has_selection()) {
                    if (window != nullptr) {
                        (void)window->copy_text(
                            search_edit_->selection());
                    }
                    if (event.keysym == XKB_KEY_x) {
                        (void)search_edit_->erase_selection();
                        search_refresh();
                    }
                }
                request_frame();
                return;
            }
            if (search_ctrl && event.keysym == XKB_KEY_v) {
                if (window != nullptr) {
                    (void)window->request_paste_text();
                }
                return;
            }
            if (event.keysym == XKB_KEY_BackSpace) {
                (void)search_edit_->delete_backward(search_ctrl);
                search_refresh();
                request_frame();
                return;
            }
            if (event.keysym == XKB_KEY_Delete) {
                (void)search_edit_->delete_forward(search_ctrl);
                search_refresh();
                request_frame();
                return;
            }
            const bool alt = (event.mods & key_mod_alt) != 0;
            const bool super = (event.mods & key_mod_super) != 0;
            if (!search_ctrl && !alt && !super &&
                !event.text.empty()) {
                (void)search_edit_->insert_key_text(event.text);
                search_refresh();
                request_frame();
                return;
            }
            return;
        }
        if (input_focused_ && input_edit_ &&
            !input_edit_->preedit().empty()) {
            return;
        }
        if (input_focused_) {
            const bool ctrl =
                (event.mods & key_mod_ctrl) != 0;
            const bool shift =
                (event.mods & key_mod_shift) != 0;
            if (event.keysym == XKB_KEY_Up ||
                event.keysym == XKB_KEY_Down) {
                input_move_vertical(
                    event.keysym == XKB_KEY_Up ? -1 : 1, shift);
                request_frame();
                return;
            }
            if (event.keysym == XKB_KEY_Left ||
                event.keysym == XKB_KEY_Right ||
                event.keysym == XKB_KEY_Home ||
                event.keysym == XKB_KEY_End) {
                std::size_t target =
                    input_edit_ ? input_edit_->cursor() : 0;
                if (!shift && input_has_selection()) {
                    const auto [begin, end] = input_selection();
                    target = event.keysym == XKB_KEY_Left ||
                                     event.keysym == XKB_KEY_Home
                                 ? begin
                                 : end;
                } else if (event.keysym == XKB_KEY_Left) {
                    target = ctrl ? previous_word(input_text(),
                                                  input_edit_->cursor())
                                  : previous_codepoint(
                                        input_text(),
                                        input_edit_->cursor());
                } else if (event.keysym == XKB_KEY_Right) {
                    target = ctrl ? next_word(input_text(),
                                              input_edit_->cursor())
                                  : next_codepoint(
                                        input_text(),
                                        input_edit_->cursor());
                } else if (event.keysym == XKB_KEY_Home) {
                    if (ctrl) {
                        target = 0;
                    } else {
                        const auto bounds = input_line_bounds(
                            input_edit_->cursor());
                        target = bounds.first;
                    }
                } else {
                    if (ctrl) {
                        target = input_text().size();
                    } else {
                        const auto bounds = input_line_bounds(
                            input_edit_->cursor());
                        target = bounds.second;
                    }
                }
                input_set_cursor(target, shift);
                request_frame();
                return;
            }
            if (ctrl &&
                (event.keysym == XKB_KEY_z ||
                 event.keysym == XKB_KEY_Z)) {
                if (shift) {
                    input_redo();
                } else {
                    input_undo();
                }
                request_frame();
                return;
            }
            if (ctrl &&
                (event.keysym == XKB_KEY_y ||
                 event.keysym == XKB_KEY_Y)) {
                input_redo();
                request_frame();
                return;
            }
            if (event.keysym == XKB_KEY_BackSpace) {
                if (ctrl) {
                    input_delete_word_backward();
                } else {
                    input_delete_backward();
                }
                request_frame();
                return;
            }
            if (event.keysym == XKB_KEY_Delete) {
                if (ctrl) {
                    input_delete_word_forward();
                } else {
                    input_delete_forward();
                }
                request_frame();
                return;
            }
            if (ctrl && event.keysym == XKB_KEY_a) {
                input_select_all();
                request_frame();
                return;
            }
            if (ctrl && event.keysym == XKB_KEY_c) {
                if (input_has_selection() && window != nullptr) {
                    const auto [begin, end] = input_selection();
                    (void)window->copy_text(
                        input_text().substr(
                            begin, end - begin));
                }
                return;
            }
            if (ctrl && event.keysym == XKB_KEY_x) {
                if (input_has_selection()) {
                    const auto [begin, end] = input_selection();
                    if (window != nullptr) {
                        (void)window->copy_text(
                            input_text().substr(
                                begin, end - begin));
                    }
                    (void)input_erase_selection();
                    request_frame();
                }
                return;
            }
            if (ctrl && event.keysym == XKB_KEY_v) {
                if (window != nullptr) {
                    (void)window->request_paste_text();
                }
                return;
            }
            if (ctrl &&
                (event.keysym == XKB_KEY_b ||
                 event.keysym == XKB_KEY_B)) {
                (void)libliui::ui::markdown_edit::toggle_emphasis(
                    *input_edit_,
                    libliui::ui::markdown_edit::Emphasis::bold);
                request_frame();
                return;
            }
            if (ctrl &&
                (event.keysym == XKB_KEY_i ||
                 event.keysym == XKB_KEY_I)) {
                (void)libliui::ui::markdown_edit::toggle_emphasis(
                    *input_edit_,
                    libliui::ui::markdown_edit::Emphasis::italic);
                request_frame();
                return;
            }
            const bool alt = (event.mods & key_mod_alt) != 0;
            const bool super = (event.mods & key_mod_super) != 0;
            if (!ctrl && !alt && !super && !event.text.empty()) {
                input_insert_key_text(event.text);
                request_frame();
                return;
            }
        }
        if (event.keysym == XKB_KEY_Return ||
            event.keysym == XKB_KEY_KP_Enter) {
            if (input_focused_ && !event.repeat) {
                if ((event.mods & key_mod_shift) != 0) {
                    bool handled = false;
                    if (input_edit_) {
                        const auto result =
                            libliui::ui::markdown_edit::handle_enter(
                                *input_edit_);
                        handled = result && *result;
                    }
                    if (!handled) {
                        input_insert_key_text("\n");
                    }
                    request_frame();
                } else {
                    send_wish();
                }
            }
            return;
        }
        if (event.keysym == XKB_KEY_Escape && input_focused_) {
            set_input_focus(false);
        }
        if (event.keysym == XKB_KEY_Page_Up) {
            (void)load_older_conversation();
        }
    }

    void handle_text(const TextInputEvent &event) {
        text_input_external_ = false;
        if (rename_session_dialog_open_) {
            if (rename_edit_) {
                (void)rename_edit_->apply_text_input(event);
            }
            request_frame();
            return;
        }
        if (pending_question_ && pending_question_->allow_free_text &&
            question_edit_) {
            (void)question_edit_->apply_text_input(event);
            request_frame();
            return;
        }
        if (account_panel_open_ && settings_tab_ == SettingsTab::account &&
            kimi_input_focused_) {
            if (kimi_edit_) {
                (void)kimi_edit_->apply_text_input(event);
            }
            request_frame();
            return;
        }
        if (search_focused_) {
            if (account_panel_open_ || model_menu_open_ ||
                permission_menu_open_) {
                return;
            }
            if (search_edit_) {
                (void)search_edit_->apply_text_input(event);
            }
            search_refresh();
            request_frame();
            return;
        }
        if (account_panel_open_ && settings_tab_ == SettingsTab::hosts &&
            host_input_focused_) {
            if (remote_session_) {
                return;
            }
            if (host_edit_) {
                (void)host_edit_->apply_text_input(event);
            }
            request_frame();
            return;
        }
        if (!input_focused_) {
            return;
        }
        if (account_panel_open_ || model_menu_open_ ||
            permission_menu_open_) {
            return;
        }
        if (input_edit_) {
            (void)input_edit_->apply_text_input(event);
        }
        request_frame();
    }

    void handle_paste(std::string_view text) {
        text_input_external_ = true;
        if (rename_session_dialog_open_) {
            if (rename_edit_) {
                std::string filtered;
                for (const char c : text) {
                    if (c != '\n' && c != '\r' && c != '\t') {
                        filtered += c;
                    }
                }
                if (!filtered.empty()) {
                    (void)rename_edit_->insert_text(filtered);
                }
            }
            request_frame();
            return;
        }
        if (pending_question_ && pending_question_->allow_free_text &&
            question_edit_) {
            std::string filtered;
            for (const char c : text) {
                if (c != '\n' && c != '\r' && c != '\t') {
                    filtered += c;
                }
            }
            if (!filtered.empty()) {
                (void)question_edit_->insert_text(filtered);
            }
            request_frame();
            return;
        }
        if (account_panel_open_ &&
            settings_tab_ == SettingsTab::hosts &&
            host_input_focused_) {
            if (!remote_session_ && host_edit_) {
                std::string filtered;
                for (const char c : text) {
                    if (c != '\n' && c != '\r' && c != '\t' &&
                        c != ' ') {
                        filtered += c;
                    }
                }
                if (!filtered.empty()) {
                    (void)host_edit_->insert_text(filtered);
                }
                request_frame();
            }
            return;
        }
        if (account_panel_open_ && settings_tab_ == SettingsTab::account &&
            kimi_input_focused_) {
            if (kimi_edit_) {
                std::string filtered;
                for (const char c : text) {
                    if (c != '\n' && c != '\r' && c != '\t' &&
                        c != ' ') {
                        filtered.push_back(c);
                    }
                }
                if (!filtered.empty()) {
                    (void)kimi_edit_->insert_text(filtered);
                }
                request_frame();
            }
            return;
        }
        if (search_focused_) {
            if (account_panel_open_ || model_menu_open_ ||
                permission_menu_open_) {
                return;
            }
            search_insert_text(text);
            request_frame();
            return;
        }
        if (!input_focused_) {
            return;
        }
        if (account_panel_open_ || model_menu_open_ ||
            permission_menu_open_) {
            return;
        }
        input_insert_text(text);
        request_frame();
    }

    void draw(Canvas &base, const Theme &theme) {
        const auto size = base.size();
        if (!size) {
            return;
        }
        window_width = size->width;
        window_height = size->height;
        search_highlight_query_ =
            trim_copy(search_text());
        entry_render_context_.image_store = session_store.get();
        current_session_id_cache_ =
            session_store ? session_store->current_id() : std::string();
        if (cache_theme_ != &theme) {
            cache_theme_ = &theme;
            reset_appearance_caches();
        }
        theme_ = &theme;
        refresh_goal();
        refresh_jobs_snapshot();
        if (memory_panel_open_) {
            refresh_memory_snapshot();
        }
        if (operations_panel_open_) {
            refresh_operations_snapshot();
        }
        if (archive_panel_open_) {
            refresh_archive_snapshot();
        }
        static const auto empty_entries_snapshot =
            std::make_shared<const std::vector<Entry>>();
        const std::vector<jing::SessionSummary> empty_sessions;
        const auto entries_snapshot =
            session_store ? session_store->entries_snapshot()
                          : empty_entries_snapshot;
        const auto sessions_snapshot =
            session_store ? session_store->sessions_snapshot() : nullptr;
        const std::vector<jing::SessionSummary> &sessions =
            sessions_snapshot ? *sessions_snapshot : empty_sessions;
        const std::vector<Entry> &entries = *entries_snapshot;
        auto *document_tester = document_hit_tester();
        libliui::ui::Canvas canvas(base, theme);
        (void)canvas.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                          ThemeColor::bg);
        const Rect sidebar = sidebar_rect();
        const Rect center = center_rect();
        const Rect right = right_rect();
        (void)canvas.fill(center, 0.0f, ThemeColor::surface);
        (void)canvas.fill(right, 0.0f, ThemeColor::surface);
        (void)canvas.fill(
            Rect{sidebar.x + sidebar.width - 1.0f, 0.0f, 1.0f,
                 window_height},
            0.0f, ThemeColor::line);
        (void)canvas.fill(
            Rect{right.x - 1.0f, 0.0f, 1.0f, window_height}, 0.0f,
            ThemeColor::line);
        (void)canvas.fill(
            Rect{center.x, center.y + 72.0f, center.width, 1.0f}, 0.0f,
            ThemeColor::line);
        (void)canvas.fill(
            Rect{sidebar.x + 14.0f, sidebar.y + 72.0f,
                 sidebar.width - 28.0f, 1.0f},
            0.0f, ThemeColor::line);
        (void)canvas.fill(
            Rect{right.x + 14.0f, right.y + 72.0f, right.width - 28.0f,
                 1.0f},
            0.0f, ThemeColor::line);

        (void)canvas.draw_text(sidebar.x + 18.0f, sidebar.y + 42.0f,
                               "景", TextRole::display, ThemeColor::text);
        (void)canvas.draw_text(sidebar.x + 18.0f, sidebar.y + 60.0f,
                               "实现愿望的窗口", TextRole::caption,
                               ThemeColor::text_dim);
        libliui::ui::ButtonDesc new_chat;
        new_chat.label = "＋ 新对话";
        new_chat.kind = libliui::ui::ButtonKind::primary;
        new_chat.state = busy_ ? libliui::ui::ButtonState::disabled
                               : libliui::ui::ButtonState::none;
        new_chat.height = 38.0f;
        (void)libliui::ui::draw_button(canvas, sidebar_new_chat_rect(),
                                       new_chat);
        const std::string sidebar_heading =
            search_active() ? std::string("搜索") : std::string("会话");
        (void)canvas.draw_text(sidebar.x + 18.0f, sidebar.y + 146.0f,
                               sidebar_heading, TextRole::label,
                               ThemeColor::text_dim);
        {
            libliui::ui::ButtonDesc export_button;
            export_button.label = "导出";
            export_button.kind = libliui::ui::ButtonKind::secondary;
            export_button.height = 26.0f;
            export_button.state =
                (busy_ || !session_store)
                    ? libliui::ui::ButtonState::disabled
                    : libliui::ui::ButtonState::none;
            (void)libliui::ui::draw_button(
                canvas, sidebar_export_rect(), export_button);
        }
        {
            libliui::ui::ButtonDesc fork_button;
            fork_button.label = "分支";
            fork_button.kind = libliui::ui::ButtonKind::secondary;
            fork_button.height = 26.0f;
            fork_button.state =
                (busy_ || !session_store || entries.empty())
                    ? libliui::ui::ButtonState::disabled
                    : libliui::ui::ButtonState::none;
            (void)libliui::ui::draw_button(
                canvas, sidebar_fork_rect(), fork_button);
        }
        {
            const std::string_view query = search_text();
            std::string shown(query);
            const std::string_view preedit =
                search_edit_ ? search_edit_->preedit()
                             : std::string_view{};
            const std::size_t cursor =
                search_edit_ ? search_edit_->cursor() : 0;
            if (!preedit.empty()) {
                const std::size_t at =
                    std::min(cursor, shown.size());
                shown.insert(at, preedit);
            }
            libliui::ui::TextFieldDesc search_desc;
            search_desc.value = shown;
            search_desc.placeholder = "搜索会话…";
            search_desc.state =
                search_focused_
                    ? libliui::ui::TextFieldState::focused
                    : libliui::ui::TextFieldState::none;
            search_desc.height = 34.0f;
            const Rect field = sidebar_search_field_rect();
            (void)libliui::ui::draw_text_field(canvas, field,
                                                search_desc);
            if (search_focused_) {
                float pad = 10.0f;
                if (const auto metric =
                        theme.metric(
                            libliui::ui::ThemeMetric::field_pad_x)) {
                    pad = *metric;
                }
                const std::size_t caret_bytes = std::min(
                    cursor + preedit.size(), shown.size());
                const auto width = canvas.measure_text(
                    shown.substr(0, caret_bytes), TextRole::label,
                    ThemeColor::text);
                const float caret_x = std::min(
                    field.x + pad + (width ? *width : 0.0f),
                    field.x + field.width - 4.0f);
                search_caret_rect_ =
                    Rect{caret_x, field.y + 8.0f, 2.0f,
                         field.height - 16.0f};
                (void)canvas.fill(
                    Rect{caret_x, field.y + 8.0f, 2.0f,
                         field.height - 16.0f},
                    0.0f, ThemeColor::accent);
            }
            const Rect scope = sidebar_search_scope_rect();
            (void)canvas.fill(
                scope, 8.0f,
                search_current_only_ ? ThemeColor::accent
                                     : ThemeColor::fill);
            (void)canvas.stroke(scope, 8.0f, 1.0f,
                                ThemeColor::line);
            (void)canvas.draw_text(
                scope.x + 8.0f, scope.y + 19.0f,
                search_current_only_ ? "当前" : "全部",
                TextRole::caption,
                search_current_only_ ? ThemeColor::on_accent
                                     : ThemeColor::text_dim);
        }

        const Rect session_view = sidebar_session_viewport();
        const bool searching = search_active();
        const std::vector<SidebarSessionItem> empty_session_items;
        const auto &session_items =
            searching ? empty_session_items
                      : cached_sidebar_session_items(sessions_snapshot);
        float session_content = 0.0f;
        if (searching) {
            session_content =
                static_cast<float>(search_hits_.size()) *
                search_result_height;
        } else {
            for (const SidebarSessionItem &item : session_items) {
                session_content += item.height;
            }
        }
        const float max_sidebar_scroll =
            std::max(0.0f, session_content - session_view.height + 8.0f);
        sidebar_scroll_ =
            std::clamp(sidebar_scroll_, 0.0f, max_sidebar_scroll);
        sidebar_scroll_target_ =
            std::clamp(sidebar_scroll_target_, 0.0f,
                       max_sidebar_scroll);
        (void)canvas.base().push_clip(session_view);
        if (searching) {
            if (search_hits_.empty()) {
                libliui::ui::LabelDesc empty;
                empty.text = "没有匹配结果";
                empty.role = TextRole::caption;
                empty.color = ThemeColor::text_dim;
                (void)libliui::ui::draw_label(
                    canvas,
                    {session_view.x + 10.0f, session_view.y + 8.0f,
                     session_view.width - 20.0f, 22.0f},
                    empty);
            } else {
                for (std::size_t index = 0;
                     index < search_hits_.size(); ++index) {
                    const float top =
                        session_view.y - sidebar_scroll_ +
                        static_cast<float>(index) *
                            search_result_height;
                    if (top + search_result_height <
                            session_view.y ||
                        top > session_view.y + session_view.height) {
                        continue;
                    }
                    const jing::SessionSearchHit &hit =
                        search_hits_[index];
                    const Rect row{session_view.x, top,
                                   session_view.width,
                                   search_result_height};
                    const bool current =
                        session_store &&
                        hit.session_id == session_store->current_id();
                    if (current) {
                        (void)canvas.fill(row, 8.0f, ThemeColor::fill);
                    }
                    const std::string session_title =
                        session_title_for(hit.session_id);
                    const std::string event_title =
                        hit.title.empty()
                            ? (hit.channel == "system" ? "控制流"
                                                       : "聊天")
                            : hit.title;
                    (void)canvas.draw_text(
                        row.x + 8.0f, row.y + 17.0f,
                        ellipsize_utf8(
                            session_title + " · " + event_title, 18),
                        TextRole::label,
                        current ? ThemeColor::accent
                                : ThemeColor::text);
                    const std::string time =
                        entry_time_label(hit.timestamp);
                    const std::string meta =
                        (time.empty() ? std::string{}
                                      : time + " · ") +
                        (hit.channel == "system" ? "控制流" : "聊天");
                    (void)canvas.draw_text(
                        row.x + 8.0f, row.y + 36.0f,
                        ellipsize_utf8(meta, 22), TextRole::caption,
                        ThemeColor::text_dim);
                    (void)canvas.draw_text(
                        row.x + 8.0f, row.y + 54.0f,
                        ellipsize_utf8(hit.snippet, 30),
                        TextRole::caption, ThemeColor::text_dim);
                }
            }
        } else {
        float item_y = session_view.y - sidebar_scroll_;
        for (const SidebarSessionItem &item : session_items) {
            const float item_height = item.height;
            if (item_y + item_height < session_view.y ||
                item_y > session_view.y + session_view.height) {
                item_y += item_height;
                continue;
            }
            if (item.header) {
                libliui::ui::LabelDesc header;
                header.text = item.label;
                header.role = TextRole::caption;
                header.color = ThemeColor::text_dim;
                (void)libliui::ui::draw_label(
                    canvas,
                    {session_view.x + 10.0f, item_y + 4.0f,
                     session_view.width - 20.0f, 22.0f},
                    header);
                item_y += item_height;
                continue;
            }
            const std::size_t index = item.session_index;
            const Rect row{session_view.x, item_y, session_view.width,
                           56.0f};
            item_y += item_height;
            const jing::SessionSummary &summary = sessions[index];
            const bool selected =
                session_store && summary.id == session_store->current_id();
            if (selected) {
                (void)canvas.fill(row, 8.0f, ThemeColor::fill);
            }
            const Rect icon{row.x + 10.0f, row.y + 13.0f, 30.0f, 30.0f};
            (void)canvas.fill(icon, 15.0f, selected
                                                 ? ThemeColor::accent
                                                 : ThemeColor::fill);
            const std::string glyph_text = first_glyph(summary.title);
            libliui::ui::LabelDesc glyph;
            glyph.text = glyph_text;
            glyph.role = TextRole::label;
            glyph.color = selected ? ThemeColor::on_accent
                                   : ThemeColor::text_dim;
            glyph.align = libliui::ui::LabelAlign::center;
            (void)libliui::ui::draw_label(
                canvas, {icon.x, icon.y + 4.0f, icon.width, 22.0f},
                glyph);
            const float depth_indent =
                static_cast<float>(std::min(item.depth, 4)) * 12.0f;
            const std::string branch_title =
                summary.title.empty() ? "新对话" : summary.title;
            const std::string summary_title =
                ellipsize_utf8(branch_title, 9);
            libliui::ui::LabelDesc title;
            title.text = summary_title;
            title.role = TextRole::label;
            title.color = ThemeColor::text;
            (void)libliui::ui::draw_label(
                canvas,
                {row.x + 50.0f + depth_indent, row.y + 7.0f,
                 row.width - 60.0f - depth_indent, 22.0f},
                title);
            const std::string meta =
                (summary.parent_id.empty() ? std::string{}
                                           : "分支 · ") +
                std::to_string(summary.entry_count) + " 条 · " +
                session_time_label(summary.updated_at);
            libliui::ui::LabelDesc detail;
            detail.text = meta;
            detail.role = TextRole::caption;
            detail.color = ThemeColor::text_dim;
            (void)libliui::ui::draw_label(
                canvas,
                {row.x + 50.0f + depth_indent, row.y + 30.0f,
                 row.width - 60.0f - depth_indent, 18.0f},
                detail);
        }
        }
        (void)canvas.base().pop_clip();
        libliui::ui::ButtonDesc archive_button;
        archive_button.label = "冷归档";
        archive_button.kind = libliui::ui::ButtonKind::secondary;
        archive_button.height = 34.0f;
        (void)libliui::ui::draw_button(canvas, sidebar_archive_rect(),
                                       archive_button);
        libliui::ui::ButtonDesc operations_button;
        operations_button.label = "操作账本";
        operations_button.kind = libliui::ui::ButtonKind::secondary;
        operations_button.height = 34.0f;
        (void)libliui::ui::draw_button(canvas, sidebar_operations_rect(),
                                       operations_button);
        libliui::ui::ButtonDesc memory_button;
        memory_button.label = "记忆与待办";
        memory_button.kind = libliui::ui::ButtonKind::secondary;
        memory_button.height = 34.0f;
        (void)libliui::ui::draw_button(canvas, sidebar_memory_rect(),
                                       memory_button);
        libliui::ui::ButtonDesc settings_button;
        settings_button.label = "设置";
        settings_button.kind = libliui::ui::ButtonKind::secondary;
        settings_button.height = 34.0f;
        (void)libliui::ui::draw_button(canvas, sidebar_settings_rect(),
                                       settings_button);

        const std::string title =
            session_store ? session_store->current_title() : "新对话";
        libliui::ui::LabelDesc title_desc;
        title_desc.text = title;
        title_desc.role = TextRole::title;
        title_desc.color = ThemeColor::text;
        (void)libliui::ui::draw_label(
            canvas,
            {center.x + 20.0f, center.y + 22.0f, center.width - 280.0f,
             32.0f},
            title_desc);
        if (!status.empty()) {
            libliui::ui::LabelDesc status_desc;
            status_desc.text = status;
            status_desc.role = TextRole::caption;
            status_desc.color = ThemeColor::text_dim;
            status_desc.align = libliui::ui::LabelAlign::right;
            (void)libliui::ui::draw_label(
                canvas,
                {center.x + center.width - 250.0f, center.y + 26.0f,
                 230.0f, 24.0f},
                status_desc);
        }
        refresh_live_conversation_entries();
        const std::string current_session =
            session_store ? session_store->current_id() : std::string{};
        if (goal_) {
            const jing::Goal &goal = *goal_;
            const Rect strip = goal_strip_rect();
            (void)canvas.fill(strip, 12.0f, ThemeColor::elevated);
            (void)canvas.stroke(strip, 12.0f, 1.0f,
                                ThemeColor::border);
            std::string status_text;
            if (goal.status == "active") {
                status_text = "进行中";
            } else if (goal.status == "paused") {
                status_text = "已暂停";
            } else if (goal.status == "completed") {
                status_text = "已完成";
            } else if (goal.status == "blocked") {
                status_text = "已阻塞";
            } else {
                status_text = goal.status;
            }
            const ThemeColor goal_color =
                goal.status == "blocked"
                    ? ThemeColor::danger
                    : (goal.status == "active"
                           ? ThemeColor::accent
                           : ThemeColor::text_dim);
            (void)canvas.draw_text(
                strip.x + 12.0f, strip.y + 20.0f,
                "目标 · " + status_text + " · 第 " +
                    std::to_string(goal.round) + "/" +
                    std::to_string(goal.max_rounds) + " 轮",
                TextRole::label, goal_color);
            (void)canvas.draw_text(
                strip.x + 12.0f, strip.y + 40.0f,
                ellipsize_utf8(goal.objective, 40),
                TextRole::body, ThemeColor::text_dim);
            if (goal.status != "completed") {
                libliui::ui::ButtonDesc toggle;
                toggle.label =
                    goal.status == "active" ? "暂停" : "继续";
                toggle.kind = libliui::ui::ButtonKind::secondary;
                toggle.height = 26.0f;
                (void)libliui::ui::draw_button(
                    canvas, goal_toggle_rect(), toggle);
            }
            libliui::ui::ButtonDesc clear;
            clear.label = "清除";
            clear.kind = libliui::ui::ButtonKind::secondary;
            clear.height = 26.0f;
            (void)libliui::ui::draw_button(
                canvas, goal_clear_rect(), clear);
        }
        const float conversation_height_before =
            conversation_view_cache_.last_content_height;
        const float system_height_before =
            system_view_cache_.last_content_height;
        draw_entries_view(canvas, entries_snapshot, conversation_view_cache_,
                          document_tester,
                          Entry::Channel::conversation,
                          conversation_viewport_rect(),
                          "说出你的愿望，景会在这里推理并回答。",
                          conversation_scroll_,
                          conversation_scroll_to_bottom_,
                          current_session, &text_selection_,
                          &conversation_scroll_target_, false, false,
                          &live_conversation_entries_,
                          live_entries_generation_,
                          &App::draw_entry_image_overlay, this);
        draw_background_tasks_strip(canvas);

        const Rect panel = input_panel_rect();
        (void)canvas.fill(panel, 16.0f, ThemeColor::elevated);
        (void)canvas.stroke(panel, 16.0f, 1.0f, ThemeColor::line);
        draw_input_editor(canvas, theme, input_field_rect());
        libliui::ui::ButtonDesc model_button;
        const std::string model_name =
            agent ? agent->model() : default_model;
        const std::string effort_name =
            agent ? agent->reasoning_effort()
                  : default_reasoning_effort;
        const std::string model_button_label =
            model_name + " · " + reasoning_label(effort_name);
        const std::string permission_button_label = permission_label(
            agent ? agent->permission_mode()
                  : jing::PermissionMode::workspace_write);
        libliui::ui::ButtonDesc permission_button;
        permission_button.label = permission_button_label;
        permission_button.kind = libliui::ui::ButtonKind::secondary;
        permission_button.state =
            busy_ ? libliui::ui::ButtonState::disabled
                  : libliui::ui::ButtonState::none;
        permission_button.height = composer_toolbar_height;
        (void)libliui::ui::draw_button(
            canvas, permission_settings_button_rect(), permission_button);
        libliui::ui::ButtonDesc desktop_button;
        desktop_button.label = "屏幕和键鼠控制";
        desktop_button.kind = libliui::ui::ButtonKind::secondary;
        desktop_button.state =
            desktop_control_opening()
                ? libliui::ui::ButtonState::disabled
                : libliui::ui::ButtonState::none;
        desktop_button.height = composer_toolbar_height;
        (void)libliui::ui::draw_button(
            canvas, desktop_control_button_rect(), desktop_button);
        if (desktop_control_ready()) {
            const Rect rect = desktop_control_button_rect();
            constexpr float dot_size = 8.0f;
            (void)canvas.base().fill_rect(
                Rect{rect.x + rect.width - 18.0f,
                     rect.y + (rect.height - dot_size) * 0.5f,
                     dot_size, dot_size},
                libliui::core::Color{0.16f, 0.72f, 0.34f, 1.0f},
                dot_size * 0.5f);
        }
        model_button.label = model_button_label;
        model_button.kind = libliui::ui::ButtonKind::secondary;
        model_button.state = busy_ ? libliui::ui::ButtonState::disabled
                                   : libliui::ui::ButtonState::none;
        model_button.height = composer_toolbar_height;
        (void)libliui::ui::draw_button(canvas, model_settings_button_rect(),
                                       model_button);
        libliui::ui::ButtonDesc send;
        send.label = busy_ ? "追加" : "发送";
        send.kind = libliui::ui::ButtonKind::primary;
        send.state = (!has_non_space(input_text()))
                         ? libliui::ui::ButtonState::disabled
                         : libliui::ui::ButtonState::none;
        send.height = composer_toolbar_height;
        (void)libliui::ui::draw_button(canvas, send_button_rect(), send);
        const jing::PermissionMode footer_mode =
            agent ? agent->permission_mode()
                  : jing::PermissionMode::workspace_write;
        const std::string approval_hint =
            footer_mode == jing::PermissionMode::full_access
                ? "完全权限 · 不再弹审批"
                : (footer_mode == jing::PermissionMode::read_only
                       ? "可查看 · 只读"
                       : "工作区内修改 · shell 仍需审批");
        const std::string footer =
            (session_store && session_store->has_older_entries()
                 ? "PageUp 加载更早 · "
                 : std::string{}) +
            (busy_ ? "Enter 追加 · " : "Enter 发送 · ") +
            "Shift+Enter 换行 · /compact 压缩 · " +
            approval_hint;
        (void)canvas.draw_text(panel.x + 4.0f,
                               panel.y + panel.height + 18.0f, footer,
                               TextRole::caption, ThemeColor::text_dim);
        if (context_usage_valid_ && context_window_tokens_ > 0) {
            const double ratio =
                static_cast<double>(context_tokens_) /
                static_cast<double>(context_window_tokens_);
            const int percent = static_cast<int>(
                std::lround(std::clamp(ratio, 0.0, 1.0) * 100.0));
            const std::string usage =
                "上下文 " + std::to_string(percent) + "% · " +
                compact_token_count(context_tokens_) + " / " +
                compact_token_count(context_window_tokens_);
            libliui::ui::LabelDesc usage_desc;
            usage_desc.text = usage;
            usage_desc.role = TextRole::caption;
            usage_desc.color = percent >= 90
                                   ? ThemeColor::danger
                                   : ThemeColor::text_dim;
            const auto measured =
                libliui::ui::measure_label(canvas, usage_desc);
            if (measured &&
                measured->width < panel.width - 24.0f) {
                (void)canvas.draw_text(
                    panel.x + panel.width - measured->width - 4.0f,
                    panel.y + panel.height + 18.0f, usage,
                    TextRole::caption, usage_desc.color);
            }
        }

        (void)canvas.draw_text(right.x + 18.0f, right.y + 42.0f, "系统",
                               TextRole::title, ThemeColor::text);
        (void)canvas.draw_text(right.x + 18.0f, right.y + 62.0f,
                               "控制 · shell I/O", TextRole::caption,
                               ThemeColor::text_dim);
        {
            std::size_t running_jobs = 0;
            for (const auto &job : jobs_snapshot_) {
                if (!job.finished) {
                    ++running_jobs;
                }
            }
            for (const auto &job : backup_jobs_snapshot_) {
                if (job.status == "queued" ||
                    job.status == "running") {
                    ++running_jobs;
                }
            }
            // Same string_view lifetime rule as above: without a named
            // local string the label pointed at a destroyed temporary and
            // rendered as tofu boxes.
            const std::string jobs_label =
                running_jobs > 0
                    ? "作业 " + std::to_string(running_jobs)
                    : std::string("作业");
            libliui::ui::ButtonDesc jobs_button;
            jobs_button.label = jobs_label;
            jobs_button.kind = libliui::ui::ButtonKind::secondary;
            jobs_button.state =
                (jobs_row_count() == 0 && !jobs_panel_open_)
                    ? libliui::ui::ButtonState::disabled
                    : (jobs_panel_open_
                           ? libliui::ui::ButtonState::focused
                           : libliui::ui::ButtonState::none);
            jobs_button.height = 30.0f;
            (void)libliui::ui::draw_button(canvas, jobs_button_rect(),
                                           jobs_button);
        }
        if (busy_ && agent) {
            libliui::ui::ButtonDesc stop;
            stop.label = "停止";
            stop.kind = libliui::ui::ButtonKind::secondary;
            stop.height = 30.0f;
            (void)libliui::ui::draw_button(canvas, system_action_rect(),
                                           stop);
        } else {
            libliui::ui::LabelDesc live;
            live.text = "实时";
            live.role = TextRole::caption;
            live.color = ThemeColor::accent;
            live.align = libliui::ui::LabelAlign::right;
            (void)libliui::ui::draw_label(
                canvas,
                {right.x + right.width - 80.0f, right.y + 24.0f, 60.0f,
                 20.0f},
                live);
        }
        draw_entries_view(canvas, entries_snapshot, system_view_cache_,
                          document_tester,
                          Entry::Channel::system,
                          system_rect(),
                          "系统调用、shell 命令和输入输出会显示在这里。",
                          system_scroll_, system_scroll_to_bottom_,
                          current_session, &text_selection_,
                          &system_scroll_target_, false, false, nullptr,
                          0, &App::draw_entry_image_overlay, this);
        if (conversation_view_cache_.last_content_height !=
                conversation_height_before ||
            system_view_cache_.last_content_height !=
                system_height_before) {
            // The layout height changed during this frame (background
            // measure or fold/expand toggle finished); republish the World
            // scroll metrics even though no input event set world_dirty_.
            world_dirty_ = true;
        }
        resolve_search_jump(canvas, entries_snapshot);

        if (delete_session_pending_) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = delete_session_dialog_rect();
            (void)canvas.fill(dialog, 20.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 20.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 42.0f,
                                   "删除已归档会话", TextRole::title,
                                   ThemeColor::text);
            const std::string title_line =
                "会话：" +
                ellipsize_utf8(delete_session_pending_->title, 30);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 78.0f,
                                   title_line, TextRole::body,
                                   ThemeColor::text);
            std::string detail =
                delete_session_pending_->tree_count > 1
                    ? "将删除该会话及其 " +
                          std::to_string(
                              delete_session_pending_->tree_count - 1) +
                          " 个分支会话的全部事件与设置。"
                    : std::string("将删除该会话的全部事件与设置。");
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 104.0f,
                                   detail, TextRole::body,
                                   ThemeColor::text_dim);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + 130.0f,
                "本机备份、状态备份与冷归档存档保持不动。",
                TextRole::caption, ThemeColor::text_dim);
            libliui::ui::ButtonDesc confirm;
            confirm.label = "删除";
            confirm.kind = libliui::ui::ButtonKind::primary;
            confirm.height = 38.0f;
            (void)libliui::ui::draw_button(
                canvas, delete_session_confirm_ok_rect(), confirm);
            libliui::ui::ButtonDesc cancel;
            cancel.label = "取消";
            cancel.kind = libliui::ui::ButtonKind::secondary;
            cancel.height = 38.0f;
            (void)libliui::ui::draw_button(
                canvas, delete_session_confirm_cancel_rect(), cancel);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + dialog.height - 16.0f,
                "Enter 确认删除 · Esc 取消", TextRole::caption,
                ThemeColor::text_dim);
        }
        if (rename_session_dialog_open_) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = rename_session_dialog_rect();
            (void)canvas.fill(dialog, 16.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 16.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(dialog.x + 20.0f,
                                   dialog.y + 34.0f, "重命名会话",
                                   TextRole::title, ThemeColor::text);
            const Rect field = rename_session_field_rect();
            std::string shown =
                rename_edit_ ? std::string(rename_edit_->text())
                             : std::string();
            const std::string_view preedit =
                rename_edit_ ? rename_edit_->preedit()
                             : std::string_view{};
            const std::size_t cursor =
                rename_edit_ ? rename_edit_->cursor() : 0;
            if (!preedit.empty()) {
                shown.insert(std::min(cursor, shown.size()), preedit);
            }
            libliui::ui::TextFieldDesc field_desc;
            field_desc.value = shown;
            field_desc.placeholder = "会话名称";
            field_desc.state =
                libliui::ui::TextFieldState::focused;
            field_desc.height = 38.0f;
            (void)libliui::ui::draw_text_field(canvas, field,
                                               field_desc);
            const std::size_t caret_bytes = std::min(
                cursor + preedit.size(), shown.size());
            const auto width = canvas.measure_text(
                shown.substr(0, caret_bytes), TextRole::label,
                ThemeColor::text);
            const float caret_x = std::min(
                field.x + 12.0f + (width ? *width : 0.0f),
                field.x + field.width - 4.0f);
            rename_caret_rect_ =
                Rect{caret_x, field.y + 9.0f, 2.0f,
                     field.height - 18.0f};
            (void)canvas.fill(rename_caret_rect_, 0.0f,
                              ThemeColor::accent);
            libliui::ui::ButtonDesc cancel;
            cancel.label = "取消";
            cancel.kind = libliui::ui::ButtonKind::secondary;
            cancel.height = 34.0f;
            (void)libliui::ui::draw_button(
                canvas, rename_session_cancel_rect(), cancel);
            libliui::ui::ButtonDesc ok;
            ok.label = "保存";
            ok.kind = libliui::ui::ButtonKind::primary;
            ok.height = 34.0f;
            (void)libliui::ui::draw_button(
                canvas, rename_session_ok_rect(), ok);
            (void)canvas.draw_text(
                dialog.x + 20.0f, dialog.y + dialog.height - 16.0f,
                "Enter 保存 · Esc 取消", TextRole::caption,
                ThemeColor::text_dim);
        }
        if (approval_command_) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = approval_panel_rect();
            (void)canvas.fill(dialog, 20.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 20.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 44.0f,
                                   "需要你的确认", TextRole::title,
                                   ThemeColor::text);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + 74.0f,
                "景想要在当前机器上执行下面的系统操作：",
                TextRole::body, ThemeColor::text_dim);
            const std::string command_preview =
                approval_command_preview(*approval_command_);
            DocumentBuilder command_builder;
            command_builder.add(command_preview, TextRole::body,
                                ThemeColor::text);
            std::vector<libliui::ui::DocumentBlock> command_blocks;
            const libliui::ui::DocumentDesc command_document =
                command_builder.make(command_blocks);
            (void)libliui::ui::draw_document(
                canvas,
                Rect{dialog.x + 24.0f, dialog.y + 92.0f,
                     dialog.width - 48.0f, 106.0f},
                command_document);
            libliui::ui::ButtonDesc remember;
            remember.label = "本会话记住";
            remember.kind = libliui::ui::ButtonKind::secondary;
            remember.height = 40.0f;
            (void)libliui::ui::draw_button(
                canvas, approval_remember_rect(), remember);
            libliui::ui::ButtonDesc allow_turn;
            allow_turn.label = "本回合全部允许";
            allow_turn.kind = libliui::ui::ButtonKind::secondary;
            allow_turn.height = 40.0f;
            (void)libliui::ui::draw_button(
                canvas, approval_allow_turn_rect(), allow_turn);
            libliui::ui::ButtonDesc allow;
            allow.label = "允许执行";
            allow.kind = libliui::ui::ButtonKind::primary;
            allow.height = 40.0f;
            (void)libliui::ui::draw_button(
                canvas, approval_allow_rect(), allow);
            libliui::ui::ButtonDesc deny;
            deny.label = "拒绝";
            deny.kind = libliui::ui::ButtonKind::secondary;
            deny.height = 40.0f;
            (void)libliui::ui::draw_button(
                canvas, approval_deny_rect(), deny);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + dialog.height - 18.0f,
                "Enter 允许执行 · A 本回合全部允许 · Esc 拒绝",
                TextRole::caption, ThemeColor::text_dim);
        }
        if (pending_question_) {
            const jing::UserQuestion &question = *pending_question_;
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = question_panel_rect(question);
            (void)canvas.fill(dialog, 20.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 20.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + 40.0f,
                question.header.empty() ? "需要你的选择"
                                        : question.header,
                TextRole::title, ThemeColor::text);
            DocumentBuilder question_builder;
            add_display_text(question_builder, question.question,
                             TextRole::body, ThemeColor::text_dim,
                             0.0f, false);
            std::vector<libliui::ui::DocumentBlock> question_blocks;
            const libliui::ui::DocumentDesc question_document =
                question_builder.make(question_blocks);
            (void)libliui::ui::draw_document(
                canvas,
                Rect{dialog.x + 24.0f, dialog.y + 58.0f,
                     dialog.width - 48.0f, 68.0f},
                question_document);
            for (std::size_t index = 0;
                 index < question.options.size(); ++index) {
                const Rect row = question_option_rect(question, index);
                libliui::ui::ButtonDesc option;
                const std::string option_label =
                    std::to_string(index + 1) + ". " +
                    question.options[index].label;
                option.label = option_label;
                option.kind =
                    libliui::ui::ButtonKind::secondary;
                option.height = row.height;
                (void)libliui::ui::draw_button(canvas, row, option);
                if (!question.options[index].description.empty()) {
                    (void)canvas.draw_text(
                        row.x + 2.0f, row.y + 52.0f,
                        ellipsize_utf8(
                            question.options[index].description, 52),
                        TextRole::caption, ThemeColor::text_dim);
                }
            }
            if (question.allow_free_text) {
                const Rect field = question_text_rect(question);
                std::string shown =
                    question_edit_
                        ? std::string(question_edit_->text())
                        : std::string();
                const std::string_view preedit =
                    question_edit_ ? question_edit_->preedit()
                                   : std::string_view{};
                const std::size_t cursor =
                    question_edit_ ? question_edit_->cursor() : 0;
                if (!preedit.empty()) {
                    shown.insert(std::min(cursor, shown.size()),
                                 preedit);
                }
                libliui::ui::TextFieldDesc field_desc;
                field_desc.value = shown;
                field_desc.placeholder = "其他回答（可选）";
                field_desc.state =
                    libliui::ui::TextFieldState::focused;
                field_desc.height = 38.0f;
                (void)libliui::ui::draw_text_field(canvas, field,
                                                   field_desc);
                libliui::ui::ButtonDesc submit;
                submit.label = "使用此回答";
                submit.kind = libliui::ui::ButtonKind::secondary;
                submit.state =
                    !question_edit_ ||
                            trim_copy(question_edit_->text()).empty()
                        ? libliui::ui::ButtonState::disabled
                        : libliui::ui::ButtonState::none;
                submit.height = 38.0f;
                (void)libliui::ui::draw_button(
                    canvas, question_submit_rect(question), submit);
            }
            libliui::ui::ButtonDesc skip;
            skip.label = "跳过";
            skip.kind = libliui::ui::ButtonKind::secondary;
            skip.height = 36.0f;
            (void)libliui::ui::draw_button(
                canvas, question_skip_rect(question), skip);
            (void)canvas.draw_text(
                dialog.x + dialog.width - 320.0f,
                dialog.y + dialog.height - 28.0f,
                question.allow_free_text
                    ? "数字键选择 · 输入后 Enter 提交 · Esc 跳过"
                    : "数字键选择 · Esc 跳过",
                TextRole::caption, ThemeColor::text_dim);
        }
        if (jobs_panel_open_ && !pending_question_ && !approval_command_) {
            const std::size_t rows = jobs_row_count();
            const std::size_t shell_rows = jobs_snapshot_.size();
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = jobs_panel_rect(rows);
            (void)canvas.fill(dialog, 20.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 20.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 40.0f,
                                   "任务中心", TextRole::title,
                                   ThemeColor::text);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + 68.0f,
                rows == 0 ? std::string("当前没有任务")
                          : "共 " + std::to_string(rows) +
                                " 个任务 · shell 与备份/恢复任务",
                TextRole::caption, ThemeColor::text_dim);
            const std::int64_t now_ms = main_now_unix_ms();
            for (std::size_t index = 0;
                 index < rows && index < jobs_panel_max_rows; ++index) {
                const float row_y =
                    dialog.y + 108.0f + 58.0f * static_cast<float>(index);
                if (index < shell_rows) {
                    const jing::Agent::ShellJobInfo &job =
                        jobs_snapshot_[index];
                    std::string state_text =
                        job.finished
                            ? std::string("已结束")
                            : std::string("运行中 · ") +
                                  std::to_string(
                                      std::max<std::int64_t>(
                                          0, (now_ms -
                                                  job.started_unix_ms) /
                                                 1000)) +
                                  "s";
                    if (job.finished && job.has_exit_code) {
                        state_text +=
                            " · exit " + std::to_string(job.exit_code);
                    }
                    if (job.stop_requested && !job.finished) {
                        state_text += " · 正在停止";
                    }
                    std::string headline = job.id + " · " + state_text;
                    if (job.tty) {
                        headline += " · tty";
                    }
                    if (job.pid > 0) {
                        headline += " · pid " + std::to_string(job.pid);
                    }
                    (void)canvas.draw_text(
                        dialog.x + 24.0f, row_y + 20.0f, headline,
                        TextRole::body, ThemeColor::text);
                    (void)canvas.draw_text(
                        dialog.x + 24.0f, row_y + 42.0f,
                        ellipsize_utf8(job.command, 58),
                        TextRole::caption, ThemeColor::text_dim);
                    if (!job.finished) {
                        libliui::ui::ButtonDesc stop;
                        stop.label = "停止";
                        stop.kind = libliui::ui::ButtonKind::secondary;
                        stop.height = 34.0f;
                        (void)libliui::ui::draw_button(
                            canvas, jobs_row_stop_rect(index, rows), stop);
                    }
                } else {
                    const jing::JobInfo &job =
                        backup_jobs_snapshot_[index - shell_rows];
                    const bool active = job.status == "queued" ||
                                        job.status == "running";
                    std::string state_text = job.status;
                    if (!job.progress.empty()) {
                        state_text += " · " +
                                      ellipsize_utf8(job.progress, 24);
                    }
                    if (!job.error.empty()) {
                        state_text += " · " +
                                      ellipsize_utf8(job.error, 24);
                    }
                    const std::string headline =
                        job.kind + " · " + job.id + " · " + state_text;
                    (void)canvas.draw_text(
                        dialog.x + 24.0f, row_y + 20.0f, headline,
                        TextRole::body, ThemeColor::text);
                    (void)canvas.draw_text(
                        dialog.x + 24.0f, row_y + 42.0f,
                        ellipsize_utf8(job.request, 58),
                        TextRole::caption, ThemeColor::text_dim);
                    if (active) {
                        libliui::ui::ButtonDesc cancel;
                        cancel.label = "取消";
                        cancel.kind = libliui::ui::ButtonKind::secondary;
                        cancel.height = 34.0f;
                        (void)libliui::ui::draw_button(
                            canvas, jobs_row_stop_rect(index, rows),
                            cancel);
                    }
                }
            }
            if (rows > jobs_panel_max_rows) {
                (void)canvas.draw_text(
                    dialog.x + 24.0f,
                    dialog.y + 108.0f +
                        58.0f * static_cast<float>(jobs_panel_max_rows) +
                        14.0f,
                    "…还有 " +
                        std::to_string(rows - jobs_panel_max_rows) +
                        " 个任务未显示",
                    TextRole::caption, ThemeColor::text_dim);
            }
            libliui::ui::ButtonDesc close;
            close.label = "关闭";
            close.kind = libliui::ui::ButtonKind::secondary;
            close.height = 34.0f;
            (void)libliui::ui::draw_button(canvas, jobs_close_rect(rows),
                                           close);
            (void)canvas.draw_text(
                dialog.x + dialog.width - 220.0f,
                dialog.y + dialog.height - 26.0f,
                "Esc 关闭 · 点击“停止/取消”结束任务", TextRole::caption,
                ThemeColor::text_dim);
        }
        if (archive_panel_open_ && !pending_question_ &&
            !approval_command_ && !account_panel_open_) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = archive_panel_rect();
            (void)canvas.fill(dialog, 20.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 20.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 40.0f,
                                   "冷归档", TextRole::title,
                                   ThemeColor::text);
            const std::string stats =
                "归档会话 " +
                std::to_string(archive_stats_.archived_sessions) +
                " · 归档事件 " +
                std::to_string(archive_stats_.archived_events) +
                " · 归档操作 " +
                std::to_string(archive_stats_.archived_operations) +
                " · 热库 " +
                std::to_string(archive_stats_.database_total_bytes /
                               (1024u * 1024u)) +
                " MiB";
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 68.0f,
                                   stats, TextRole::caption,
                                   ThemeColor::text_dim);
            if (archive_sessions_snapshot_.empty()) {
                (void)canvas.draw_text(
                    dialog.x + 24.0f, dialog.y + 132.0f,
                    "当前没有归档会话", TextRole::caption,
                    ThemeColor::text_dim);
            }
            for (std::size_t index = 0;
                 index < archive_sessions_snapshot_.size() &&
                 index < archive_panel_rows;
                 ++index) {
                const jing::SessionSummary &session =
                    archive_sessions_snapshot_[index];
                const float row_y =
                    dialog.y + 132.0f + 44.0f * static_cast<float>(index);
                (void)canvas.draw_text(
                    dialog.x + 24.0f, row_y + 18.0f,
                    ellipsize_utf8(session.title, 70) + " · " +
                        session.id,
                    TextRole::caption, ThemeColor::text);
                libliui::ui::ButtonDesc open;
                open.label = "打开";
                open.kind = libliui::ui::ButtonKind::secondary;
                open.height = 30.0f;
                (void)libliui::ui::draw_button(
                    canvas, archive_open_rect(index), open);
            }
            libliui::ui::ButtonDesc close;
            close.label = "关闭";
            close.kind = libliui::ui::ButtonKind::secondary;
            close.height = 34.0f;
            (void)libliui::ui::draw_button(canvas, archive_close_rect(),
                                           close);
            (void)canvas.draw_text(
                dialog.x + dialog.width - 300.0f,
                dialog.y + dialog.height - 26.0f,
                "打开归档会话会将其事件移回热库", TextRole::caption,
                ThemeColor::text_dim);
        }
        if (operations_panel_open_ && !pending_question_ &&
            !approval_command_ && !account_panel_open_) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = operations_panel_rect();
            (void)canvas.fill(dialog, 20.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 20.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 40.0f,
                                   "操作账本", TextRole::title,
                                   ThemeColor::text);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + 68.0f,
                "最近 20 条工具调用 · 仅只读 shell 命令可在面板内重放",
                TextRole::caption, ThemeColor::text_dim);
            if (operations_snapshot_.empty()) {
                (void)canvas.draw_text(
                    dialog.x + 24.0f, dialog.y + 116.0f,
                    "当前没有操作记录", TextRole::caption,
                    ThemeColor::text_dim);
            }
            for (std::size_t index = 0;
                 index < operations_snapshot_.size() &&
                 index < operations_panel_rows;
                 ++index) {
                const jing::Operation &operation =
                    operations_snapshot_[index];
                const float row_y =
                    dialog.y + 110.0f + 44.0f * static_cast<float>(index);
                const std::string headline =
                    operation.tool + " · " +
                    ellipsize_utf8(operation.command, 72);
                (void)canvas.draw_text(
                    dialog.x + 24.0f, row_y + 18.0f, headline,
                    TextRole::caption, ThemeColor::text);
                const std::string detail =
                    ellipsize_utf8(operation.workspace_root, 34) +
                    " · " + ellipsize_utf8(operation.cwd, 34);
                (void)canvas.draw_text(
                    dialog.x + 24.0f, row_y + 36.0f, detail,
                    TextRole::caption, ThemeColor::text_dim);
                if (operation.tool == "shell" &&
                    jing::shell_command_read_only(operation.command)) {
                    libliui::ui::ButtonDesc replay;
                    replay.label = "重放";
                    replay.kind = libliui::ui::ButtonKind::secondary;
                    replay.height = 30.0f;
                    (void)libliui::ui::draw_button(
                        canvas, operations_replay_rect(index), replay);
                }
            }
            libliui::ui::ButtonDesc close;
            close.label = "关闭";
            close.kind = libliui::ui::ButtonKind::secondary;
            close.height = 34.0f;
            (void)libliui::ui::draw_button(canvas, operations_close_rect(),
                                           close);
            (void)canvas.draw_text(
                dialog.x + dialog.width - 280.0f,
                dialog.y + dialog.height - 26.0f,
                "Esc 关闭 · 非只读命令不显示重放", TextRole::caption,
                ThemeColor::text_dim);
        }
        if (memory_panel_open_ && !pending_question_ &&
            !approval_command_ && !account_panel_open_) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = memory_panel_rect();
            (void)canvas.fill(dialog, 20.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 20.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 40.0f,
                                   "记忆与待办", TextRole::title,
                                   ThemeColor::text);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + 68.0f,
                "跨会话记忆笔记与本会话待办 · 可删除笔记或切换待办状态",
                TextRole::caption, ThemeColor::text_dim);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 94.0f,
                                   "长期记忆笔记", TextRole::body,
                                   ThemeColor::text);
            if (memory_notes_snapshot_.empty()) {
                (void)canvas.draw_text(
                    dialog.x + 24.0f, dialog.y + 122.0f,
                    "当前没有记忆笔记", TextRole::caption,
                    ThemeColor::text_dim);
            }
            for (std::size_t index = 0;
                 index < memory_notes_snapshot_.size() &&
                 index < memory_notes_panel_rows;
                 ++index) {
                const jing::MemoryNote &note =
                    memory_notes_snapshot_[index];
                const float row_y =
                    dialog.y + 112.0f + 44.0f * static_cast<float>(index);
                (void)canvas.draw_text(
                    dialog.x + 24.0f, row_y + 18.0f,
                    "#" + std::to_string(note.id) + " · " +
                        ellipsize_utf8(note.text, 64),
                    TextRole::caption, ThemeColor::text);
                libliui::ui::ButtonDesc remove;
                remove.label = "删除";
                remove.kind = libliui::ui::ButtonKind::secondary;
                remove.height = 30.0f;
                (void)libliui::ui::draw_button(
                    canvas, memory_note_delete_rect(index), remove);
            }
            const float todo_top =
                dialog.y + 112.0f +
                44.0f * static_cast<float>(memory_notes_panel_rows) +
                58.0f;
            (void)canvas.draw_text(dialog.x + 24.0f, todo_top - 12.0f,
                                   "当前会话待办", TextRole::body,
                                   ThemeColor::text);
            if (todo_snapshot_.empty()) {
                (void)canvas.draw_text(
                    dialog.x + 24.0f, todo_top + 16.0f,
                    "当前会话没有待办", TextRole::caption,
                    ThemeColor::text_dim);
            }
            for (std::size_t index = 0;
                 index < todo_snapshot_.size() &&
                 index < memory_todos_panel_rows;
                 ++index) {
                const jing::SessionTodoItem &todo =
                    todo_snapshot_[index];
                const float row_y =
                    todo_top + 12.0f +
                    44.0f * static_cast<float>(index);
                (void)canvas.draw_text(
                    dialog.x + 24.0f, row_y + 18.0f,
                    "[" + todo.status + "] " +
                        ellipsize_utf8(todo.content, 64),
                    TextRole::caption, ThemeColor::text);
                libliui::ui::ButtonDesc toggle;
                toggle.label = todo.status == "completed" ? "恢复" : "完成";
                toggle.kind = libliui::ui::ButtonKind::secondary;
                toggle.height = 30.0f;
                (void)libliui::ui::draw_button(
                    canvas, memory_todo_toggle_rect(index), toggle);
            }
            libliui::ui::ButtonDesc close;
            close.label = "关闭";
            close.kind = libliui::ui::ButtonKind::secondary;
            close.height = 34.0f;
            (void)libliui::ui::draw_button(canvas, memory_close_rect(),
                                           close);
            (void)canvas.draw_text(
                dialog.x + dialog.width - 260.0f,
                dialog.y + dialog.height - 26.0f,
                "Esc 关闭 · 删除只影响记忆笔记", TextRole::caption,
                ThemeColor::text_dim);
        }
        if (permission_menu_open_ && !account_panel_open_ &&
            !pending_question_) {
            draw_permission_menu(canvas);
        }
        if (model_menu_open_ && !account_panel_open_ &&
            !permission_menu_open_ && !pending_question_) {
            draw_model_menu(canvas);
        }
        if (session_context_menu_open_ && !approval_command_ &&
            !account_panel_open_ && !pending_question_) {
            draw_session_context_menu(canvas);
        }
        if (text_context_menu_target_ !=
                TextContextMenuTarget::none &&
            !approval_command_ && !account_panel_open_ &&
            !pending_question_) {
            draw_text_context_menu(canvas);
        }
        if (account_panel_open_) {
            draw_account_panel(canvas);
        }
        sync_text_input_state();
        sync_world();
        const bool layout_pending =
            center_tab_ == CenterTab::trajectory
                ? trajectory_view_cache_.has_pending()
                : conversation_view_cache_.has_pending() ||
                      system_view_cache_.has_pending();
        if (layout_pending) {
            request_frame();
        }
    }

    // Installed by main(): builds a fresh Agent bound to a SessionTag
    // (session id + foreground flag). Used for the visible session and for
    // agents that keep running in the background after a session switch.
    // Records which execution host this window serves ("" = local);
    // shown in the settings "主机" tab and used by open_host_window.
    void configure_host(std::string active_host) {
        active_host_name_ = std::move(active_host);
    }

    bool remote_session_mode() const { return remote_session_; }

    void configure_remote_session(std::string host,
                                  std::shared_ptr<RemoteSessionLink> link,
                                  bool local_daemon = false) {
        remote_session_ = true;
        remote_local_daemon_ = local_daemon;
        remote_host_ = std::move(host);
        remote_link_ = std::move(link);
        if (remote_link_) {
            remote_link_->set_event_callback(
                [this](nlohmann::json value) {
                    enqueue_remote_event(std::move(value));
                });
        }
        if (auto probe = jing::SessionStore::open(session_root())) {
            remote_hosts_cache_ = parse_remote_hosts(
                probe->app_setting("remote_hosts").value_or(""));
            remote_enabled_cache_ =
                probe->app_setting("remote_connections_enabled")
                    .value_or("") == "1";
        }
    }

    void enqueue_remote_event(nlohmann::json value) {
        {
            std::lock_guard lock(remote_events_mutex_);
            remote_events_.push_back(std::move(value));
        }
        wake_ui();
    }

    // Server settings (model/reasoning_effort/permission_mode) are the only
    // source of truth for a remote session: mirror them into the local agent
    // (display, buttons) and the mirror store.
    void apply_remote_agent_settings(const nlohmann::json &value) {
        if (value.contains("permission_mode") &&
            value["permission_mode"].is_string()) {
            const auto mode = jing::parse_permission_mode(
                value["permission_mode"].get<std::string>());
            if (mode) {
                if (agent && agent->permission_mode() != *mode) {
                    agent->set_permission_mode(*mode);
                }
                if (session_store) {
                    const std::string key(jing::permission_mode_key(*mode));
                    if (session_store->permission_mode_setting() != key) {
                        (void)session_store->set_permission_mode(key);
                    }
                }
            }
        }
        if (agent && value.contains("model") &&
            value["model"].is_string()) {
            const std::string model = value["model"].get<std::string>();
            if (!model.empty() && agent->model() != model) {
                agent->set_model(model);
                apply_model_provider(model);
            }
        }
        if (agent && value.contains("reasoning_effort") &&
            value["reasoning_effort"].is_string()) {
            const std::string effort =
                value["reasoning_effort"].get<std::string>();
            if (!effort.empty() && agent->reasoning_effort() != effort) {
                agent->set_reasoning_effort(effort);
            }
        }
        if (session_store && value.contains("model") &&
            value["model"].is_string() &&
            value.contains("reasoning_effort") &&
            value["reasoning_effort"].is_string()) {
            const std::string model = value["model"].get<std::string>();
            const std::string effort =
                value["reasoning_effort"].get<std::string>();
            if (!model.empty() && !effort.empty() &&
                (session_store->model_setting() != model ||
                 session_store->reasoning_effort_setting() != effort)) {
                (void)session_store->set_model_settings(model, effort);
            }
        }
    }

    void send_remote_command(const nlohmann::json &command) {
        if (remote_link_closed_) {
            status = "远端会话连接已断开";
            request_frame();
            return;
        }
        if (remote_link_ && !remote_link_->send(command)) {
            remote_link_closed_ = true;
            status = "远端会话连接已断开";
            request_frame();
        }
    }

    // Switches the window to the session the server says is current (from
    // a streamed `session` payload), loading its entries on demand.
    bool apply_remote_session_switch(const std::string &next_current) {
        if (!session_store || next_current.empty() ||
            next_current == session_store->current_id()) {
            return false;
        }
        if (session_store->read_entries(next_current, 0, 1).empty()) {
            if (!mirror_remote_entries(next_current)) {
                return false;
            }
        }
        if (!session_store->switch_to(next_current)) {
            return false;
        }
        model_menu_open_ = false;
        permission_menu_open_ = false;
        clear_published_messages();
        input_clear_state();
        approval_command_.reset();
        conversation_scroll_ = 0.0f;
        conversation_scroll_to_bottom_ = true;
        system_scroll_ = 0.0f;
        sidebar_scroll_ = 0.0f;
        trajectory_scroll_ = 0.0f;
        trajectory_scroll_to_bottom_ = false;
        settle_scroll_animation();
        conversation_follow_live_ = false;
        context_usage_valid_ = false;
        context_tokens_ = 0;
        context_window_tokens_ = 0;
        status = "远端会话已切换";
        return true;
    }

    long long request_remote_artifact(const std::string &artifact_id,
                                      std::uint64_t max_bytes) {
        if (artifact_id.empty() || !remote_session_mode() ||
            !remote_link_ || remote_link_closed_) {
            return 0;
        }
        if (remote_artifact_inflight_.contains(artifact_id)) {
            return 0;
        }
        if (max_bytes == 0 || max_bytes > 16u * 1024u * 1024u) {
            max_bytes = 16u * 1024u * 1024u;
        }
        const long long request_id = remote_link_->send_async(
            rpcmsg::encode_artifact_read(artifact_id, 0, max_bytes));
        if (request_id != 0) {
            remote_artifact_inflight_.insert(artifact_id);
            remote_artifact_requests_[request_id] = artifact_id;
        }
        return request_id;
    }

    // Pulls a session's entries from the server into the mirror store (used
    // when the user opens a conversation the mirror has not loaded yet).
    bool mirror_remote_entries(const std::string &session_id) {
        if (!remote_link_ || remote_link_closed_ || !session_store ||
            session_id.empty()) {
            return false;
        }
        const std::string current = session_store->current_id();
        std::uint64_t after_seq = 0;
        for (;;) {
            nlohmann::json request = rpcmsg::encode_session_entries(
                session_id, after_seq, 5000);
            auto reply = remote_link_->request(request, 15000);
            if (!reply || !reply->value("ok", false)) {
                return false;
            }
            const auto &data = (*reply)["data"];
            if (!data.contains("entries") ||
                !data["entries"].is_array()) {
                return false;
            }
            std::uint64_t last_seq = after_seq;
            for (const auto &item : data["entries"]) {
                const std::string channel =
                    json_string_field(item, "channel", "conversation");
                const std::string kind =
                    json_string_field(item, "kind", "assistant");
                const std::string title =
                    json_string_field(item, "title");
                const std::string text =
                    json_string_field(item, "text");
                const std::string artifact_id =
                    json_string_field(item, "artifact_id");
                const std::int64_t timestamp =
                    json_int_field(item, "timestamp");
                const std::uint64_t item_seq =
                    static_cast<std::uint64_t>(
                        json_int_field(item, "seq"));
                last_seq = std::max(last_seq, item_seq);
                if (session_id == current) {
                    const std::uint64_t appended =
                        session_store->append(
                            entry_channel_from_key(channel),
                            entry_kind_from_key(kind), title, text,
                            timestamp);
                    if (!artifact_id.empty() && appended != 0) {
                        (void)session_store->set_entry_artifact(
                            session_id, appended, artifact_id);
                    }
                } else {
                    (void)session_store->append_to(
                        session_id, entry_channel_from_key(channel),
                        entry_kind_from_key(kind), title, text,
                        timestamp);
                    if (!artifact_id.empty() && item_seq != 0) {
                        (void)session_store->set_entry_artifact(
                            session_id, item_seq, artifact_id);
                    }
                }
            }
            // has_more comes from session_read_json(); old servers lack
            // it, so a full page is the fallback signal.
            const bool has_more =
                data.contains("has_more")
                    ? data["has_more"].get<bool>()
                    : data["entries"].size() >= 5000;
            if (!has_more || last_seq <= after_seq) {
                break;
            }
            after_seq = last_seq;
        }
        return true;
    }

    void configure_agent_factory(
        std::function<std::unique_ptr<jing::Agent>(
            std::shared_ptr<SessionTag>)> factory) {
        agent_factory = std::move(factory);
    }

    bool has_agent_factory() const { return agent_factory != nullptr; }

private:
    std::uint64_t append_entry(Entry::Channel channel, Entry::Kind kind,
                               std::string title, std::string text) {
        std::uint64_t entry_id = 0;
        if (session_store) {
            entry_id = session_store->append(channel, kind,
                                             std::move(title),
                                             std::move(text));
        }
        trajectory_scroll_to_bottom_ = true;
        world_dirty_ = true;
        return entry_id;
    }

    void record_operation_start(const jing::AgentEvent &event,
                                std::uint64_t entry_seq) {
        if (!session_store || event.call_id.empty() ||
            entry_seq == 0) {
            return;
        }
        std::string workspace;
        if (agent) {
            workspace = agent->workspace_root().string();
        } else if (const auto saved =
                       session_store->app_setting("workspace_root")) {
            workspace = *saved;
        }
        std::error_code cwd_error;
        const auto cwd =
            std::filesystem::current_path(cwd_error);
        (void)session_store->begin_operation(
            event.call_id, event.title,
            operation_command_from_arguments(event.text), event.text,
            workspace, cwd_error ? std::string{} : cwd.string(),
            entry_seq,
            agent ? agent->exec_host() : jing::ExecHostInfo{});
    }

    void record_operation_end(const jing::AgentEvent &event,
                              std::uint64_t result_seq) {
        if (!session_store || event.call_id.empty() ||
            result_seq == 0) {
            return;
        }
        (void)session_store->finish_operation(
            event.call_id, result_seq,
            operation_pid_from_text(event.text));
    }

    std::string turn_process_title() const {
        std::string title = "思考过程";
        if (!turn_process_labels_.empty()) {
            title += " · ";
            for (std::size_t index = 0;
                 index < turn_process_labels_.size(); ++index) {
                if (index != 0) {
                    title += "、";
                }
                title += turn_process_labels_[index];
            }
        }
        return title;
    }

    // The live snapshot (streaming thinking text + streaming answer) is what
    // the conversation view measures and draws. Rebuilding it on every chunk
    // re-measures the whole streaming text each time; instead refresh it at
    // most every live_refresh_interval_ms, immediately when the text shrinks
    // (flush/clear), grows by live_refresh_growth_bytes, or on the first text
    // of a turn. A deferred refresh schedules one wake-up through the timer
    // pump so the tail of a burst still lands on screen.
    static constexpr std::int64_t live_refresh_interval_ms = 100;
    static constexpr std::size_t live_refresh_growth_bytes = 4096;

    // True when the live snapshot differs from what the view last saw.
    bool live_snapshot_changed() const {
        if (!busy_) {
            return !live_conversation_entries_.empty() ||
                   live_refresh_ready_;
        }
        const std::size_t bytes =
            turn_process_log_.size() + live_assistant_.size();
        if (live_refresh_ready_ && bytes == live_refresh_bytes_ &&
            live_assistant_generation_ == live_refresh_generation_) {
            return false;
        }
        return true;
    }

    // True when a changed live snapshot must be rebuilt right now rather
    // than waiting for the refresh interval to elapse.
    bool live_refresh_due_now() const {
        const std::size_t bytes =
            turn_process_log_.size() + live_assistant_.size();
        const auto now = std::chrono::steady_clock::now();
        return live_refresh_bytes_ == 0 || bytes < live_refresh_bytes_ ||
               bytes >= live_refresh_bytes_ + live_refresh_growth_bytes ||
               !live_refresh_ready_ ||
               now - live_refresh_at_ >=
                   std::chrono::milliseconds(live_refresh_interval_ms);
    }

    void refresh_live_conversation_entries() {
        if (!busy_) {
            if (!live_conversation_entries_.empty() ||
                live_refresh_ready_) {
                live_conversation_entries_.clear();
                live_refresh_ready_ = false;
                live_refresh_bytes_ = 0;
                ++live_entries_generation_;
            }
            live_refresh_due_unix_ms_.store(0,
                                            std::memory_order_relaxed);
            return;
        }
        if (!live_snapshot_changed()) {
            return;
        }
        const std::size_t bytes =
            turn_process_log_.size() + live_assistant_.size();
        const auto now = std::chrono::steady_clock::now();
        if (!live_refresh_due_now()) {
            if (live_refresh_due_unix_ms_.load(
                    std::memory_order_relaxed) == 0) {
                live_refresh_due_unix_ms_.store(
                    main_now_unix_ms() + live_refresh_interval_ms,
                    std::memory_order_relaxed);
            }
            return;
        }
        live_conversation_entries_.clear();
        const std::string process_text =
            process_text_for_entry(turn_process_log_);
        if (!process_text.empty()) {
            Entry entry;
            entry.kind = Entry::Kind::process;
            entry.channel = Entry::Channel::conversation;
            entry.title = turn_process_title();
            entry.text = process_text;
            live_conversation_entries_.push_back(std::move(entry));
        }
        if (!live_assistant_.empty()) {
            Entry entry;
            entry.kind = Entry::Kind::assistant;
            entry.channel = Entry::Channel::conversation;
            entry.title = "景";
            entry.text = live_assistant_;
            live_conversation_entries_.push_back(std::move(entry));
        }
        live_refresh_ready_ = true;
        live_refresh_bytes_ = bytes;
        live_refresh_generation_ = live_assistant_generation_;
        live_refresh_at_ = now;
        ++live_entries_generation_;
        live_refresh_due_unix_ms_.store(0,
                                        std::memory_order_relaxed);
    }

    // Clears the live stream text and the snapshot derived from it together
    // so the view sees exactly one generation change.
    void clear_live_stream_state() {
        live_assistant_.clear();
        live_conversation_entries_.clear();
        ++live_assistant_generation_;
        ++live_entries_generation_;
        live_refresh_ready_ = false;
        live_refresh_bytes_ = 0;
    }

    void flush_turn_process() {
        if (turn_process_log_.empty()) {
            turn_process_labels_.clear();
            return;
        }
        std::string title = turn_process_title();
        std::string text =
            process_text_for_entry(turn_process_log_);
        if (text.empty()) {
            turn_process_log_.clear();
            turn_process_labels_.clear();
            return;
        }
        turn_process_log_.clear();
        turn_process_labels_.clear();
        append_entry(Entry::Channel::conversation,
                     Entry::Kind::process, std::move(title),
                     std::move(text));
        if (conversation_follow_live_) {
            conversation_scroll_to_bottom_ = true;
        }
    }

    void persist_agent_history() {
        if (session_store && agent && session_store->has_current()) {
            const nlohmann::json local_history = agent->history();
            if (session_store->set_agent_history(local_history) &&
                session_store->save_agent_history()) {
                // ARCH-6：若持久化 CAS 检测到其他写入者并发追加并做了合并，
                // 把合并后的完整历史同步回 Agent 内存，避免下轮又用过期内存覆盖。
                const nlohmann::json effective = session_store->agent_history();
                if (effective.is_array() && effective != local_history) {
                    (void)agent->set_history(effective);
                }
            }
        }
    }

    void clear_published_messages() {
        clear_text_selection();
        if (world_ != nullptr) {
            for (const std::string &id : published_message_ids_) {
                (void)libliui_agency_world_remove_node(world_, id.c_str());
            }
        }
        published_message_ids_.clear();
        published_entry_count_ = 0;
        world_dirty_ = true;
    }

    static libliui_result copy_result(const nlohmann::json &result,
                                      char **out_result_json) {
        const std::string text = result.dump();
        char *out =
            static_cast<char *>(std::malloc(text.size() + 1));
        if (out == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(out, text.c_str(), text.size() + 1);
        *out_result_json = out;
        return LIBLIUI_RESULT_OK;
    }

    static libliui_result LIBLIUI_CALL command_result(
        void *userdata, const char *name, const char *args_json,
        char **out_result_json) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || name == nullptr ||
            out_result_json == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        *out_result_json = nullptr;
        try {
            nlohmann::json result = nlohmann::json::object();
            if (std::strcmp(name, "wish.submit") == 0) {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("text") ||
                    !args["text"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string text =
                    args["text"].get<std::string>();
                if (!has_non_space(text)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (!app->submit_wish(text)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["submitted"] = true;
                result["text"] = text;
            } else if (std::strcmp(name, "wish.cancel") == 0) {
                if (!app->cancel_current_turn()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["aborting"] = true;
            } else if (std::strcmp(name, "approval.allow") == 0 ||
                       std::strcmp(name, "approval.deny") == 0 ||
                       std::strcmp(name, "approval.allow_turn") == 0 ||
                       std::strcmp(name, "approval.remember") == 0) {
                if (!app->approval_command_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const bool allow =
                    std::strcmp(name, "approval.deny") != 0;
                const bool for_turn =
                    std::strcmp(name, "approval.allow_turn") == 0;
                const bool remember =
                    std::strcmp(name, "approval.remember") == 0;
                app->resolve_approval(allow, for_turn, remember);
                app->sync_world();
                result["resolved"] = true;
                result["allowed"] = allow;
                result["for_turn"] = for_turn;
                result["remember"] = remember;
            } else if (std::strcmp(name, "permission.set") == 0) {
                if (app->busy_ || !app->agent || !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("mode") ||
                    !args["mode"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const auto mode = jing::parse_permission_mode(
                    args["mode"].get<std::string>());
                if (!mode) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->select_permission_mode(*mode);
                if (app->agent->permission_mode() != *mode) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["mode"] =
                    std::string(jing::permission_mode_key(*mode));
            } else if (std::strcmp(name, "model.set") == 0) {
                if (app->busy_ || !app->agent || !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("model") ||
                    !args["model"].is_string() ||
                    !args.contains("effort") ||
                    !args["effort"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string model =
                    args["model"].get<std::string>();
                const std::string effort =
                    args["effort"].get<std::string>();
                const bool known_model = jing::is_valid_model_id(model);
                const bool known_effort = std::any_of(
                    kReasoningEfforts.begin(),
                    kReasoningEfforts.end(),
                    [&](std::string_view item) {
                        return item == effort;
                    });
                if (!known_model || !known_effort) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->select_model_settings(model, effort);
                if (app->agent->model() != model ||
                    app->agent->reasoning_effort() != effort) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["model"] = model;
                result["effort"] = effort;
            } else if (std::strcmp(name, "session.new") == 0) {
                if (!app->new_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["id"] = app->session_store->current_id();
                result["title"] = app->session_store->current_title();
            } else if (std::strcmp(name, "session.list") == 0) {
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                nlohmann::json sessions = nlohmann::json::array();
                const auto session_snapshot =
                    app->session_store->sessions_snapshot();
                for (const jing::SessionSummary &summary :
                     *session_snapshot) {
                    nlohmann::json item = nlohmann::json::object();
                    item["id"] = summary.id;
                    item["title"] = summary.title;
                    item["created_at"] = summary.created_at;
                    item["updated_at"] = summary.updated_at;
                    item["entry_count"] = summary.entry_count;
                    item["parent_id"] = summary.parent_id;
                    item["archived"] = summary.archived;
                    sessions.push_back(std::move(item));
                }
                result["sessions"] = std::move(sessions);
                result["current"] = app->session_store->current_id();
            } else if (std::strcmp(name, "session.fork") == 0) {
                if (!app->fork_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["id"] = app->session_store->current_id();
                result["title"] = app->session_store->current_title();
            } else if (std::strcmp(name, "session.fork_from") == 0) {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("entry_seq") ||
                    !args["entry_seq"].is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::int64_t entry_seq =
                    args["entry_seq"].get<std::int64_t>();
                if (entry_seq <= 0) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::string prefill;
                if (!app->fork_conversation_from_entry(
                        static_cast<std::uint64_t>(entry_seq),
                        prefill)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["id"] = app->session_store->current_id();
                result["title"] = app->session_store->current_title();
                result["prefill"] = prefill;
            } else if (std::strcmp(name, "session.export") == 0) {
                std::string jsonl_path;
                std::string html_path;
                if (!app->export_conversation(&jsonl_path,
                                              &html_path)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["jsonl"] = jsonl_path;
                result["html"] = html_path;
            } else if (std::strcmp(name, "session.open") == 0) {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("id") ||
                    !args["id"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (!app->open_conversation(
                        args["id"].get<std::string>())) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["id"] = app->session_store->current_id();
                result["title"] = app->session_store->current_title();
            } else if (std::strcmp(name, "session.search") == 0) {
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::string query;
                if (args.contains("query")) {
                    if (!args["query"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    query = args["query"].get<std::string>();
                }
                std::optional<std::string_view> scope;
                if (args.contains("session_id")) {
                    if (!args["session_id"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const std::string &value =
                        args["session_id"].get_ref<const std::string &>();
                    if (!value.empty()) {
                        scope = value;
                    }
                }
                std::int64_t since_ms = 0;
                std::int64_t until_ms = 0;
                const auto read_world_time =
                    [&](const char *name_key, bool end_of_range,
                        std::int64_t &out) -> bool {
                    if (!args.contains(name_key)) {
                        return true;
                    }
                    const nlohmann::json &value = args[name_key];
                    if (value.is_number_integer()) {
                        const auto number = value.get<std::int64_t>();
                        if (number < 0) {
                            return false;
                        }
                        out = number;
                        return true;
                    }
                    if (!value.is_string()) {
                        return false;
                    }
                    const auto parsed_time = jing::parse_session_time(
                        value.get<std::string>(), end_of_range);
                    if (!parsed_time) {
                        return false;
                    }
                    out = *parsed_time;
                    return true;
                };
                if (!read_world_time("since", false, since_ms) ||
                    !read_world_time("until", true, until_ms) ||
                    (since_ms > 0 && until_ms > 0 &&
                     since_ms > until_ms)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (query.empty() && since_ms == 0 && until_ms == 0) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::size_t limit = 20;
                if (args.contains("limit")) {
                    if (!args["limit"].is_number_integer()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const auto value = args["limit"].get<std::int64_t>();
                    if (value < 1 || value > 100) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    limit = static_cast<std::size_t>(value);
                }
                result = nlohmann::json::parse(
                    jing::session_search_json(*app->session_store, query,
                                              scope, limit, since_ms,
                                              until_ms));
            } else if (std::strcmp(name, "session.read") == 0) {
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("session_id") ||
                    !args["session_id"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::uint64_t after_seq = 0;
                if (args.contains("after_seq")) {
                    if (!args["after_seq"].is_number_integer() ||
                        args["after_seq"].get<std::int64_t>() < 0) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    after_seq = args["after_seq"].get<std::uint64_t>();
                }
                std::size_t limit = 50;
                if (args.contains("limit")) {
                    if (!args["limit"].is_number_integer()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const auto value = args["limit"].get<std::int64_t>();
                    if (value < 1 || value > 200) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    limit = static_cast<std::size_t>(value);
                }
                result = nlohmann::json::parse(
                    jing::session_read_json(
                        *app->session_store,
                        args["session_id"].get<std::string>(), after_seq,
                        limit));
            } else if (std::strcmp(name, "artifact.read") == 0) {
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() ||
                    !args.contains("artifact_id") ||
                    !args["artifact_id"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::uint64_t offset = 0;
                if (args.contains("offset")) {
                    if (!args["offset"].is_number_integer() ||
                        args["offset"].get<std::int64_t>() < 0) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    offset = args["offset"].get<std::uint64_t>();
                }
                std::uint64_t max_bytes = 1048576;
                if (args.contains("max_bytes")) {
                    if (!args["max_bytes"].is_number_integer() ||
                        args["max_bytes"].get<std::int64_t>() < 0) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    max_bytes = args["max_bytes"].get<std::uint64_t>();
                    if (max_bytes > 16u * 1024u * 1024u) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                result = nlohmann::json::parse(
                    jing::artifact_read_json(
                        *app->session_store,
                        args["artifact_id"].get<std::string>(), offset,
                        max_bytes));
            } else if (std::strcmp(name, "desktop.windows") == 0) {
                char *json = nullptr;
                const libliui_result value =
                    libliui_desktop_windows_json(&json);
                if (value != LIBLIUI_RESULT_OK || json == nullptr) {
                    libliui_desktop_string_free(json);
                    return value == LIBLIUI_RESULT_OK
                               ? LIBLIUI_RESULT_INTERNAL
                               : value;
                }
                result = nlohmann::json::parse(json);
                libliui_desktop_string_free(json);
            } else if (std::strcmp(name,
                                   "desktop.activate_window") == 0) {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() ||
                    !args.contains("window_id") ||
                    !args["window_id"].is_string() ||
                    args["window_id"].get<std::string>().empty()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                char *json = nullptr;
                const libliui_result value =
                    libliui_desktop_activate_window_json(
                        args["window_id"].get<std::string>().c_str(),
                        &json);
                if (value != LIBLIUI_RESULT_OK || json == nullptr) {
                    libliui_desktop_string_free(json);
                    return value == LIBLIUI_RESULT_OK
                               ? LIBLIUI_RESULT_INTERNAL
                               : value;
                }
                result = nlohmann::json::parse(json);
                libliui_desktop_string_free(json);
            } else {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            app->sync_world();
            return copy_result(result, out_result_json);
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }

    static libliui_result LIBLIUI_CALL world_action(
        void *userdata, const char *node, const char *action,
        const char *args_json) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || node == nullptr || action == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::string_view node_view(node);
        const std::string_view action_view(action);
        const auto finish = [&]() {
            app->request_frame();
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        };
        if (node_view == "jing.window") {
            if (action_view == "hide_to_tray") {
                if (app->tray_ == nullptr) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->hide_window_to_tray(false);
                return finish();
            }
            if (action_view == "restore_from_tray") {
                app->restore_window_from_tray();
                return finish();
            }
        }
        if (action_view == "invoke") {
            if (node_view == "jing.new_chat") {
                if (!app->new_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.background.")) {
                const std::string id(
                    node_view.substr(std::string_view("jing.background.")
                                         .size()));
                if (id.empty() || !app->open_conversation(id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.fork") {
                if (!app->fork_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.export") {
                if (!app->export_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.send") {
                if (!has_non_space(app->input_text())) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->send_wish();
                return finish();
            }
            if (node_view == "jing.desktop_control") {
                if (app->desktop_control_opening()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->toggle_desktop_control();
                return finish();
            }
            if (node_view == "jing.approval.allow" ||
                node_view == "jing.approval.allow_turn" ||
                node_view == "jing.approval.remember" ||
                node_view == "jing.approval.deny") {
                if (!app->approval_command_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const bool allow = node_view != "jing.approval.deny";
                const bool for_turn =
                    node_view == "jing.approval.allow_turn";
                const bool remember =
                    node_view == "jing.approval.remember";
                app->resolve_approval(allow, for_turn, remember);
                return finish();
            }
            if (node_view == "jing.question.skip") {
                if (!app->pending_question_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->resolve_question(true, 0);
                return finish();
            }
            if (node_view.starts_with("jing.question.option.")) {
                if (!app->pending_question_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix =
                    node_view.substr(
                        std::string_view("jing.question.option.")
                            .size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(),
                    index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->pending_question_->options.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->resolve_question(false, index);
                return finish();
            }
            if (node_view == "jing.question.submit") {
                if (!app->pending_question_ ||
                    !app->pending_question_->allow_free_text ||
                    !app->question_edit_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                std::string text =
                    trim_copy(app->question_edit_->text());
                if (text.empty()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->resolve_question(
                    false, app->pending_question_->options.size(),
                    std::move(text));
                return finish();
            }
            if (node_view == "jing.session_menu.toggle") {
                if (!app->session_context_menu_open_ ||
                    !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string id = app->session_context_menu_id_;
                const bool archived =
                    app->session_context_menu_archived_;
                app->session_context_menu_open_ = false;
                if (!app->archive_conversation(id, !archived)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.session_menu.delete") {
                if (!app->session_context_menu_open_ ||
                    !app->session_context_menu_archived_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (!app->request_delete_archived_session(
                        app->session_context_menu_id_)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.session_delete_confirm.ok") {
                if (!app->delete_session_pending_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (!app->confirm_delete_archived_session()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.session_delete_confirm.cancel") {
                if (!app->delete_session_pending_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->delete_session_pending_.reset();
                app->status = "已取消删除";
                return finish();
            }
            if (node_view == "jing.archive") {
                app->archive_panel_open_ = !app->archive_panel_open_;
                if (app->archive_panel_open_) {
                    app->refresh_archive_snapshot();
                    app->operations_panel_open_ = false;
                    app->memory_panel_open_ = false;
                    app->account_panel_open_ = false;
                    app->jobs_panel_open_ = false;
                    app->model_menu_open_ = false;
                    app->permission_menu_open_ = false;
                }
                return finish();
            }
            if (node_view == "jing.archive.close") {
                if (!app->archive_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->archive_panel_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.archive.open.")) {
                if (!app->archive_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.archive.open.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(), index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->archive_sessions_snapshot_.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string id =
                    app->archive_sessions_snapshot_[index].id;
                if (!app->open_conversation(id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->archive_panel_open_ = false;
                app->status = "已打开归档会话";
                return finish();
            }
            if (node_view == "jing.operations") {
                app->operations_panel_open_ =
                    !app->operations_panel_open_;
                if (app->operations_panel_open_) {
                    app->refresh_operations_snapshot();
                    app->archive_panel_open_ = false;
                    app->memory_panel_open_ = false;
                    app->account_panel_open_ = false;
                    app->jobs_panel_open_ = false;
                    app->model_menu_open_ = false;
                    app->permission_menu_open_ = false;
                }
                return finish();
            }
            if (node_view == "jing.operations.close") {
                if (!app->operations_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->operations_panel_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.operations.replay.")) {
                if (!app->operations_panel_open_ || !app->agent) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.operations.replay.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(), index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->operations_snapshot_.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const jing::Operation &operation =
                    app->operations_snapshot_[index];
                if (operation.tool != "shell" ||
                    !jing::shell_command_read_only(operation.command)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->status = "重放只读命令: " + ellipsize_utf8(
                    app->agent->replay_read_only_command(
                        operation.command), 100);
                return finish();
            }
            if (node_view == "jing.memory") {
                app->memory_panel_open_ = !app->memory_panel_open_;
                if (app->memory_panel_open_) {
                    app->refresh_memory_snapshot();
                    app->operations_panel_open_ = false;
                    app->archive_panel_open_ = false;
                    app->account_panel_open_ = false;
                    app->jobs_panel_open_ = false;
                    app->model_menu_open_ = false;
                    app->permission_menu_open_ = false;
                }
                return finish();
            }
            if (node_view == "jing.memory.close") {
                if (!app->memory_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->memory_panel_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.memory.delete.")) {
                if (!app->memory_panel_open_ || !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.memory.delete.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(), index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->memory_notes_snapshot_.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::uint64_t deleted_id =
                    app->memory_notes_snapshot_[index].id;
                if (!app->session_store->delete_memory_note(deleted_id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->refresh_memory_snapshot();
                app->status = "已删除记忆笔记 #" +
                              std::to_string(deleted_id);
                return finish();
            }
            if (node_view.starts_with("jing.todo.toggle.")) {
                if (!app->memory_panel_open_ || !app->session_store ||
                    !app->session_store->has_current()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.todo.toggle.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(), index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->todo_snapshot_.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::vector<jing::SessionTodoItem> todos =
                    app->todo_snapshot_;
                todos[index].status =
                    todos[index].status == "completed"
                        ? "pending" : "completed";
                if (!app->session_store->set_session_todos(
                        app->session_store->current_id(), todos)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->refresh_memory_snapshot();
                app->status = "已更新待办状态";
                return finish();
            }
            if (node_view == "jing.jobs") {
                if (app->jobs_row_count() == 0 &&
                    !app->jobs_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->jobs_panel_open_ = !app->jobs_panel_open_;
                if (app->jobs_panel_open_) {
                    app->memory_panel_open_ = false;
                    app->operations_panel_open_ = false;
                    app->archive_panel_open_ = false;
                    app->model_menu_open_ = false;
                    app->permission_menu_open_ = false;
                    app->session_context_menu_open_ = false;
                }
                return finish();
            }
            if (node_view == "jing.jobs.close") {
                if (!app->jobs_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->jobs_panel_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.jobs.stop.")) {
                if (!app->jobs_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix =
                    node_view.substr(
                        std::string_view("jing.jobs.stop.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(),
                    index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->jobs_row_count()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (index < app->jobs_snapshot_.size()) {
                    if (!app->agent ||
                        app->jobs_snapshot_[index].finished) {
                        return LIBLIUI_RESULT_INVALID_STATE;
                    }
                    (void)app->agent->request_stop_job(
                        app->jobs_snapshot_[index].id);
                    app->status = "正在停止 " +
                                  app->jobs_snapshot_[index].id;
                } else {
                    const jing::JobInfo &job =
                        app->backup_jobs_snapshot_[
                            index - app->jobs_snapshot_.size()];
                    const bool active =
                        job.status == "queued" ||
                        job.status == "running";
                    if (!active || !app->backup_jobs) {
                        return LIBLIUI_RESULT_INVALID_STATE;
                    }
                    (void)app->backup_jobs->cancel(job.id);
                    app->status = "正在取消 " + job.id;
                }
                return finish();
            }
            if (node_view == "jing.goal.toggle") {
                if (!app->goal_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->toggle_goal();
                return finish();
            }
            if (node_view == "jing.goal.clear") {
                if (!app->goal_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->clear_goal();
                return finish();
            }
            if (node_view == "jing.stop") {
                if (!app->cancel_current_turn()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.settings") {
                app->account_panel_open_ = true;
                app->memory_panel_open_ = false;
                app->operations_panel_open_ = false;
                app->archive_panel_open_ = false;
                app->model_menu_open_ = false;
                app->permission_menu_open_ = false;
                return finish();
            }
            if (node_view == "jing.permission") {
                if (app->busy_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->permission_menu_open_ =
                    !app->permission_menu_open_;
                app->model_menu_open_ = false;
                return finish();
            }
            if (node_view == "jing.model") {
                if (app->busy_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->model_menu_open_ = !app->model_menu_open_;
                app->permission_menu_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.session.")) {
                const std::string_view id =
                    node_view.substr(std::string_view("jing.session.").size());
                if (id.empty()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (app->session_store &&
                    id == app->session_store->current_id()) {
                    return finish();
                }
                if (!app->open_conversation(id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.search_result.")) {
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.search_result.").size());
                const std::size_t dot = suffix.rfind('.');
                if (dot == std::string_view::npos || dot == 0 ||
                    dot + 1 >= suffix.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string session_id(suffix.substr(0, dot));
                const std::string seq_text(suffix.substr(dot + 1));
                std::size_t consumed = 0;
                unsigned long long seq = 0;
                try {
                    seq = std::stoull(seq_text, &consumed);
                } catch (...) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (consumed != seq_text.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                for (std::size_t index = 0;
                     index < app->search_hits_.size(); ++index) {
                    const jing::SessionSearchHit &hit =
                        app->search_hits_[index];
                    if (hit.session_id == session_id &&
                        hit.seq == static_cast<std::uint64_t>(seq)) {
                        if (!app->open_search_hit(index)) {
                            return LIBLIUI_RESULT_INVALID_STATE;
                        }
                        return finish();
                    }
                }
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            if (node_view.starts_with("jing.permission.")) {
                if (app->busy_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string suffix(
                    node_view.substr(
                        std::string_view("jing.permission.").size()));
                const auto mode = jing::parse_permission_mode(suffix);
                if (!mode) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->select_permission_mode(*mode);
                if (!app->agent ||
                    app->agent->permission_mode() != *mode) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.model_option.")) {
                if (app->busy_ || !app->agent) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string model(
                    node_view.substr(
                        std::string_view("jing.model_option.").size()));
                if (!jing::is_valid_model_id(model)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string effort =
                    app->agent->reasoning_effort();
                app->select_model_settings(model, effort);
                if (app->agent->model() != model) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.effort_option.")) {
                if (app->busy_ || !app->agent) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string effort(
                    node_view.substr(
                        std::string_view("jing.effort_option.").size()));
                const auto known = std::any_of(
                    kReasoningEfforts.begin(),
                    kReasoningEfforts.end(),
                    [&](std::string_view item) {
                        return item == effort;
                    });
                if (!known) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string model = app->agent->model();
                app->select_model_settings(model, effort);
                if (app->agent->reasoning_effort() != effort) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.settings.tab.")) {
                const std::string_view key = node_view.substr(
                    std::string_view("jing.settings.tab.").size());
                SettingsTab tab = SettingsTab::account;
                if (!settings_tab_from_key(key, tab)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->settings_tab_ = tab;
                return finish();
            }
            if (node_view.starts_with("jing.settings.")) {
                if (!app->settings_action(node_view)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
        }
        if (node_view == "jing.settings_panel" &&
            action_view == "close") {
            app->account_panel_open_ = false;
            app->host_input_focused_ = false;
            return finish();
        }
        if ((std::strcmp(node, "jing.question.text") == 0) &&
            (std::strcmp(action, "set_text") == 0 ||
             std::strcmp(action, "focus") == 0)) {
            if (!app->pending_question_ ||
                !app->pending_question_->allow_free_text ||
                !app->question_edit_) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            if (std::strcmp(action, "set_text") == 0) {
                try {
                    const nlohmann::json args =
                        nlohmann::json::parse(args_json != nullptr
                                                  ? args_json
                                                  : "{}");
                    if (!args.is_object() || !args.contains("text") ||
                        !args["text"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    (void)app->question_edit_->clear_preedit();
                    (void)app->question_edit_->set_text(
                        args["text"].get<std::string>());
                } catch (...) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
            }
            const std::size_t end = app->question_edit_->text().size();
            (void)app->question_edit_->set_selection(end, end);
            app->request_frame();
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "jing.wish") == 0 &&
            std::strcmp(action, "set_text") == 0) {
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("text") ||
                    !args["text"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->set_input_text(
                    args["text"].get<std::string>());
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (std::strcmp(node, "jing.search") == 0 &&
            std::strcmp(action, "set_text") == 0) {
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("text") ||
                    !args["text"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (app->search_edit_) {
                    (void)app->search_edit_->clear_preedit();
                    (void)app->search_edit_->set_text(
                        args["text"].get<std::string>());
                    const std::size_t end =
                        app->search_edit_->text().size();
                    (void)app->search_edit_->set_selection(end, end);
                }
                app->search_refresh();
                app->request_frame();
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (std::strcmp(node, "jing.search") == 0 &&
            std::strcmp(action, "focus") == 0) {
            if (app->search_edit_) {
                const std::size_t end =
                    app->search_edit_->text().size();
                (void)app->search_edit_->set_selection(end, end);
            }
            app->set_search_focus(true);
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "jing.settings.hosts.input") == 0 &&
            std::strcmp(action, "focus") == 0) {
            if (app->remote_session_) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            app->host_input_focused_ = true;
            app->set_input_focus(false);
            app->request_frame();
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "jing.settings.hosts.input") == 0 &&
            std::strcmp(action, "set_text") == 0) {
            if (app->remote_session_) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("text") ||
                    !args["text"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (app->host_edit_) {
                    (void)app->host_edit_->clear_preedit();
                    (void)app->host_edit_->set_text(
                        args["text"].get<std::string>());
                    const std::size_t end =
                        app->host_edit_->text().size();
                    (void)app->host_edit_->set_selection(end, end);
                }
                app->request_frame();
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (std::strcmp(node, "jing.wish") == 0 &&
            std::strcmp(action, "focus") == 0) {
            app->set_input_focus(true);
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "jing.wish") == 0 &&
            std::strcmp(action, "set_text_selection") == 0) {
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("caret") ||
                    !args.contains("anchor") ||
                    !args["caret"].is_number_integer() ||
                    !args["anchor"].is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::int64_t caret =
                    args["caret"].get<std::int64_t>();
                const std::int64_t anchor =
                    args["anchor"].get<std::int64_t>();
                if (caret < 0 || anchor < 0) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (app->input_edit_) {
                    (void)app->input_edit_->set_selection(
                        std::min<std::size_t>(
                            static_cast<std::size_t>(anchor),
                            app->input_edit_->text().size()),
                        std::min<std::size_t>(
                            static_cast<std::size_t>(caret),
                            app->input_edit_->text().size()));
                }
                app->input_dragging_ = false;
                app->request_frame();
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if ((std::strcmp(node, "jing.chat") == 0 ||
             std::strcmp(node, "jing.log") == 0) &&
            std::strcmp(action, "scroll") == 0) {
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("type") ||
                    !args["type"].is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const int type = args["type"].get<int>();
                if (type != 0 && type != 1 && type != 4 && type != 5) {
                    return LIBLIUI_RESULT_UNSUPPORTED;
                }
                float *target = nullptr;
                float maximum = 0.0f;
                float viewport = 0.0f;
                if (std::strcmp(node, "jing.log") == 0) {
                    target = &app->system_scroll_target_;
                    maximum = app->system_max_scroll();
                    viewport = system_rect().height;
                } else {
                    target = &app->conversation_scroll_target_;
                    maximum = app->conversation_max_scroll();
                    viewport =
                        app->conversation_viewport_rect().height;
                }
                float delta = 48.0f;
                if (type == 4 || type == 5) {
                    delta = std::max(48.0f, viewport * 0.85f);
                }
                if (type == 0 || type == 4) {
                    delta = -delta;
                }
                const float previous = *target;
                *target = std::clamp(previous + delta, 0.0f, maximum);
                if (std::strcmp(node, "jing.chat") == 0) {
                    app->conversation_scroll_to_bottom_ = false;
                    app->conversation_follow_live_ =
                        *target >= app->conversation_max_scroll() - 1.0f;
                } else if (std::strcmp(node, "jing.log") == 0) {
                    app->system_scroll_to_bottom_ = false;
                }
                if (*target != previous) {
                    app->start_scroll_animation();
                }
                app->request_frame();
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (std::strcmp(node, "jing.approval") == 0 &&
            (std::strcmp(action, "allow") == 0 ||
             std::strcmp(action, "deny") == 0 ||
             std::strcmp(action, "allow_turn") == 0 ||
             std::strcmp(action, "remember") == 0)) {
            if (!app->approval_command_) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            const bool allow = std::strcmp(action, "deny") != 0;
            const bool for_turn = std::strcmp(action, "allow_turn") == 0;
            const bool remember = std::strcmp(action, "remember") == 0;
            app->resolve_approval(allow, for_turn, remember);
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

    static libliui_result LIBLIUI_CALL desktop_observe_result(
        void *userdata, const char *args_json, char **out_json) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || out_json == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        *out_json = nullptr;
        std::uint64_t after_seq = 0;
        std::int32_t timeout_ms = 0;
        std::string transport = "auto";
        std::string encoding = "bgra8";
        std::uint32_t max_width = 0;
        std::uint32_t max_height = 0;
        std::uint32_t quality = 0;
        bool ocr = false;
        std::string ocr_languages = "chi_sim+eng";
        try {
            if (args_json != nullptr && args_json[0] != '\0') {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json);
                if (!args.is_object()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                after_seq = args.value("after_seq", 0ULL);
                if (args.contains("kind")) {
                    if (!args["kind"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    if (args["kind"].get<std::string>() != "video") {
                        return LIBLIUI_RESULT_UNSUPPORTED;
                    }
                }
                if (args.contains("encoding")) {
                    if (!args["encoding"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    encoding = args["encoding"].get<std::string>();
                    if (encoding != "bgra8" && encoding != "png" &&
                        encoding != "jpeg") {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                const auto read_dimension = [&](const char *key,
                                                std::uint32_t &out) {
                    if (!args.contains(key)) {
                        return true;
                    }
                    if (!args[key].is_number_integer()) {
                        return false;
                    }
                    const long long value =
                        args[key].get<long long>();
                    if (value < 0 || value > 16384) {
                        return false;
                    }
                    out = static_cast<std::uint32_t>(value);
                    return true;
                };
                if (!read_dimension("max_width", max_width) ||
                    !read_dimension("max_height", max_height)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (args.contains("quality")) {
                    if (!args["quality"].is_number_integer()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const long long value =
                        args["quality"].get<long long>();
                    if (value < 0 || value > 100) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    quality = static_cast<std::uint32_t>(value);
                }
                if (encoding == "bgra8" &&
                    (max_width != 0 || max_height != 0 ||
                     quality != 0)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (encoding != "jpeg" && quality != 0) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (args.contains("ocr")) {
                    if (!args["ocr"].is_boolean()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    ocr = args["ocr"].get<bool>();
                }
                if (args.contains("ocr_languages")) {
                    if (!args["ocr_languages"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    ocr_languages =
                        args["ocr_languages"].get<std::string>();
                }
                if (args.contains("transport")) {
                    if (!args["transport"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    transport = args["transport"].get<std::string>();
                    if (transport != "auto" &&
                        transport != "inline" &&
                        transport != "artifact") {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                const auto timeout = args.value(
                    "timeout_ms", nlohmann::json(0));
                if (!timeout.is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const long long value = timeout.get<long long>();
                if (value < 0 || value > 60'000) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                timeout_ms = static_cast<std::int32_t>(value);
            }
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        libliui_desktop_frame *frame = nullptr;
        std::uint64_t session_generation = 0;
        {
            std::lock_guard<std::recursive_mutex> lock(
                app->desktop_session_mutex_);
            if (app->desktop_session_ == nullptr) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            libliui_result result = LIBLIUI_RESULT_OK;
            if (after_seq == 0 && timeout_ms == 0) {
                result = libliui_desktop_session_observe(
                    app->desktop_session_, &frame);
            } else {
                result = libliui_desktop_session_wait_frame(
                    app->desktop_session_, after_seq, timeout_ms,
                    &frame);
            }
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            session_generation =
                app->desktop_session_generation_.load();
        }
        libliui_desktop_frame_info info{};
        const libliui_result info_result =
            libliui_desktop_frame_get_info(frame, &info);
        const std::uint8_t *pixels =
            libliui_desktop_frame_pixels(frame);
        if (info_result != LIBLIUI_RESULT_OK || pixels == nullptr ||
            info.stride == 0 || info.height == 0 ||
            static_cast<std::uint64_t>(info.stride) * info.height >
                std::numeric_limits<std::size_t>::max()) {
            libliui_desktop_frame_release(frame);
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        try {
            const std::size_t source_bytes =
                static_cast<std::size_t>(info.stride) * info.height;
            const auto frame_hash = [](const std::uint8_t *data,
                                       std::size_t bytes) {
#if defined(JING_HAVE_XXHASH)
                return static_cast<std::uint64_t>(
                    XXH3_64bits(data, bytes));
#else
                std::uint64_t hash = 14695981039346656037ULL;
                for (std::size_t index = 0; index < bytes;
                     index += 8) {
                    std::uint64_t word = 0;
                    const std::size_t count =
                        std::min<std::size_t>(8, bytes - index);
                    std::memcpy(&word, data + index, count);
                    hash ^= word;
                    hash *= 1099511628211ULL;
                }
                return hash;
#endif
            };
            const std::uint64_t content_hash =
                frame_hash(pixels, source_bytes);
            char hash_text[17] = {};
            std::snprintf(hash_text, sizeof(hash_text), "%016llx",
                          static_cast<unsigned long long>(content_hash));
            constexpr std::size_t inline_limit = 2u << 20;
            struct EncodedHolder {
                libliui_desktop_encoded_image image{};
                EncodedHolder() {
                    image.struct_size = sizeof(image);
                }
                ~EncodedHolder() {
                    libliui_desktop_encoded_image_free(&image);
                }
            } encoded;
            const std::uint8_t *payload = pixels;
            std::size_t payload_size = source_bytes;
            std::uint32_t image_width = info.width;
            std::uint32_t image_height = info.height;
            std::string mime = "image/bgra8";
            std::string media_kind = "video";
            std::string ocr_text;
            bool ocr_cache_hit = false;
            bool frame_changed = false;
            {
                std::lock_guard cache_lock(
                    app->desktop_ocr_cache_mutex_);
                frame_changed =
                    app->desktop_last_frame_hash_generation_ !=
                        session_generation ||
                    app->desktop_last_frame_hash_ != content_hash;
                app->desktop_last_frame_hash_generation_ =
                    session_generation;
                app->desktop_last_frame_hash_ = content_hash;
            }
            const bool encoded_request = encoding != "bgra8";
            if (encoded_request) {
                libliui_desktop_encode_options options{};
                options.struct_size = sizeof(options);
                options.encoding =
                    encoding == "jpeg"
                        ? LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG
                        : LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG;
                options.max_width = max_width;
                options.max_height = max_height;
                options.quality = quality;
                const libliui_result result =
                    libliui_desktop_frame_encode(
                        frame, &options, &encoded.image);
                if (result != LIBLIUI_RESULT_OK) {
                    libliui_desktop_frame_release(frame);
                    return result;
                }
                payload = encoded.image.data;
                payload_size =
                    static_cast<std::size_t>(encoded.image.size);
                image_width = encoded.image.width;
                image_height = encoded.image.height;
                mime = encoding == "jpeg" ? "image/jpeg"
                                          : "image/png";
                media_kind = "image";
            }
            if (ocr) {
                {
                    std::lock_guard cache_lock(
                        app->desktop_ocr_cache_mutex_);
                    for (const auto &entry :
                         app->desktop_ocr_cache_) {
                        if (entry.generation == session_generation &&
                            entry.frame_hash == content_hash &&
                            entry.width == info.width &&
                            entry.height == info.height &&
                            entry.languages == ocr_languages) {
                            ocr_text = entry.text;
                            ocr_cache_hit = true;
                            app->desktop_ocr_cache_hits_.fetch_add(1);
                            break;
                        }
                    }
                }
                if (!ocr_cache_hit) {
                    app->desktop_ocr_cache_misses_.fetch_add(1);
                    char *text = nullptr;
                    const libliui_result result =
                        libliui_desktop_frame_ocr(
                            frame, ocr_languages.c_str(), &text);
                    if (result != LIBLIUI_RESULT_OK) {
                        libliui_desktop_frame_release(frame);
                        return result;
                    }
                    if (text != nullptr) {
                        ocr_text = text;
                        libliui_desktop_string_free(text);
                    }
                    {
                        std::lock_guard cache_lock(
                            app->desktop_ocr_cache_mutex_);
                        app->desktop_ocr_cache_.push_back(
                            App::DesktopOcrCacheEntry{
                                .generation = session_generation,
                                .frame_hash = content_hash,
                                .width = info.width,
                                .height = info.height,
                                .languages = ocr_languages,
                                .text = ocr_text,
                            });
                        while (app->desktop_ocr_cache_.size() > 8) {
                            app->desktop_ocr_cache_.pop_front();
                        }
                        std::size_t cache_bytes = 0;
                        for (const auto &entry :
                             app->desktop_ocr_cache_) {
                            cache_bytes += entry.text.size();
                        }
                        while (cache_bytes > (1u << 20) &&
                               !app->desktop_ocr_cache_.empty()) {
                            cache_bytes -=
                                app->desktop_ocr_cache_.front().text.size();
                            app->desktop_ocr_cache_.pop_front();
                        }
                    }
                }
            }
            const std::size_t base64_size =
                ((payload_size + 2u) / 3u) * 4u;
            const bool inline_fits = base64_size <= inline_limit;
            if (transport == "inline" && !inline_fits) {
                libliui_desktop_frame_release(frame);
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const bool use_artifact =
                transport == "artifact" ||
                (transport == "auto" && !inline_fits);
            App *const app_ref = app;
            if (use_artifact && !app_ref->session_store) {
                libliui_desktop_frame_release(frame);
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            nlohmann::json artifact;
            if (use_artifact) {
                std::lock_guard lock(
                    app_ref->desktop_frame_artifact_mutex_);
                const auto stored = app_ref->session_store->put_artifact(
                    std::string_view(
                        reinterpret_cast<const char *>(payload),
                        payload_size),
                    mime);
                if (!stored) {
                    libliui_desktop_frame_release(frame);
                    return LIBLIUI_RESULT_INTERNAL;
                }
                (void)app_ref->session_store->retain_artifacts(
                    std::vector<std::string_view>{
                        "image/bgra8", "image/png", "image/jpeg"},
                    2);
                artifact = {
                    {"id", stored->id},
                    {"size", stored->size},
                    {"media_type", stored->media_type},
                    {"encoding", encoding},
                };
            }
            nlohmann::json result = {
                {"source", "desktop"},
                {"media",
                 {
                     {"kind", media_kind},
                     {"mime", mime},
                     {"encoding", encoding},
                     {"transport", use_artifact ? "artifact" : "cpu"},
                     {"inline_base64", !use_artifact},
                     {"seq", info.seq},
                     {"timestamp_ns", info.timestamp_ns},
                     {"width", image_width},
                     {"height", image_height},
                     {"source_width", info.width},
                     {"source_height", info.height},
                 }},
                {"seq", info.seq},
                {"stream_index", info.stream_index},
                {"width", image_width},
                {"height", image_height},
                {"source_width", info.width},
                {"source_height", info.height},
                {"source_stride", info.stride},
                {"stride", encoded_request ? 0u : info.stride},
                {"format", encoding},
                {"timestamp_ns", info.timestamp_ns},
                {"dropped", info.dropped},
            };
            if (!encoded_request) {
                result["media"]["stride"] = info.stride;
            }
            if (use_artifact) {
                result["media"]["artifact"] = artifact;
                result["artifact_id"] = artifact["id"];
            } else {
                result["image_base64"] =
                    base64_encode_main(std::string_view(
                        reinterpret_cast<const char *>(payload),
                        payload_size));
            }
            if (ocr) {
                result["ocr_text"] = ocr_text;
                result["ocr_languages"] = ocr_languages;
                result["ocr_cache_hit"] = ocr_cache_hit;
            }
            result["frame_hash"] = hash_text;
            result["frame_changed"] = frame_changed;
            if (frame_changed) {
                app->desktop_frame_changed_count_.fetch_add(1);
            } else {
                app->desktop_frame_unchanged_count_.fetch_add(1);
            }
            const std::string text = result.dump();
            char *buffer =
                static_cast<char *>(std::malloc(text.size() + 1));
            libliui_desktop_frame_release(frame);
            if (buffer == nullptr) {
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
            std::memcpy(buffer, text.data(), text.size());
            buffer[text.size()] = '\0';
            *out_json = buffer;
            return LIBLIUI_RESULT_OK;
        } catch (...) {
            libliui_desktop_frame_release(frame);
            return LIBLIUI_RESULT_INTERNAL;
        }
    }

    static std::uint32_t desktop_button_code(const nlohmann::json &event) {
        if (event.contains("button_code") &&
            event["button_code"].is_number_integer()) {
            return event["button_code"].get<std::uint32_t>();
        }
        const std::string button =
            event.value("button", std::string("left"));
        if (button == "left") {
            return 272u;
        }
        if (button == "right") {
            return 273u;
        }
        if (button == "middle") {
            return 274u;
        }
        return 0u;
    }

    static libliui_result LIBLIUI_CALL desktop_input_event(
        void *userdata, const char *event_json) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || event_json == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        nlohmann::json event;
        try {
            event = nlohmann::json::parse(event_json);
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (!event.is_object() || !event.contains("type") ||
            !event["type"].is_string()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::string type = event["type"].get<std::string>();
        std::lock_guard<std::recursive_mutex> lock(
            app->desktop_session_mutex_);
        if (app->desktop_session_ == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        libliui_desktop_session *session = app->desktop_session_;
        if (type == "key") {
            if (event.contains("key") && event["key"].is_string()) {
                if (!event.contains("phase") ||
                    !event["phase"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string phase =
                    event["phase"].get<std::string>();
                if (phase != "press" && phase != "release") {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                return libliui_desktop_session_key(
                    session, event["key"].get<std::string>().c_str(),
                    phase == "press" ? 1 : 0);
            }
            if (!event.contains("keycode") ||
                !event["keycode"].is_number_integer() ||
                !event.contains("phase") ||
                !event["phase"].is_string()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::string phase = event["phase"].get<std::string>();
            if (phase != "press" && phase != "release") {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            return libliui_desktop_session_keycode(
                session, event["keycode"].get<std::uint32_t>(),
                phase == "press" ? 1 : 0);
        }
        if (type == "keycombo") {
            if (!event.contains("combo") ||
                !event["combo"].is_string()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            return libliui_desktop_session_keycombo(
                session, event["combo"].get<std::string>().c_str());
        }
        if (type == "text") {
            if (!event.contains("text") ||
                !event["text"].is_string()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            std::uint32_t mode = LIBLIUI_DESKTOP_TEXT_MODE_KEYBOARD;
            if (event.contains("mode")) {
                if (!event["mode"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string name =
                    event["mode"].get<std::string>();
                if (name == "keyboard") {
                    mode = LIBLIUI_DESKTOP_TEXT_MODE_KEYBOARD;
                } else if (name == "text") {
                    mode = LIBLIUI_DESKTOP_TEXT_MODE_TEXT;
                } else if (name == "clipboard") {
                    mode = LIBLIUI_DESKTOP_TEXT_MODE_CLIPBOARD;
                } else {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
            }
            return libliui_desktop_session_text(
                session, event["text"].get<std::string>().c_str(),
                mode);
        }
        if (type == "touch") {
            if (!event.contains("id") ||
                !event["id"].is_number_integer() ||
                !event.contains("phase") ||
                !event["phase"].is_string() ||
                !event.contains("x") || !event.contains("y") ||
                !event["x"].is_number() || !event["y"].is_number()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::string phase = event["phase"].get<std::string>();
            std::uint32_t value = 0;
            if (phase == "down") {
                value = LIBLIUI_DESKTOP_TOUCH_DOWN;
            } else if (phase == "move") {
                value = LIBLIUI_DESKTOP_TOUCH_MOVE;
            } else if (phase == "up") {
                value = LIBLIUI_DESKTOP_TOUCH_UP;
            } else if (phase == "cancel") {
                value = LIBLIUI_DESKTOP_TOUCH_CANCEL;
            } else {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            return libliui_desktop_session_touch(
                session, event["id"].get<std::uint32_t>(),
                event["x"].get<double>(), event["y"].get<double>(),
                value);
        }
        if (type != "pointer") {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        const std::string phase =
            event.value("phase", std::string("move"));
        const bool has_xy =
            event.contains("x") && event.contains("y");
        const double x = event.value("x", 0.0);
        const double y = event.value("y", 0.0);
        if (!std::isfinite(x) || !std::isfinite(y)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::uint32_t stream =
            event.value("stream", 0u);
        if (phase == "move" || phase == "motion" || phase == "press" ||
            phase == "release") {
            if (has_xy) {
                const libliui_result moved =
                    libliui_desktop_session_pointer_motion_absolute(
                        session, stream, x, y);
                if (moved != LIBLIUI_RESULT_OK) {
                    return moved;
                }
            }
            if (phase == "press" || phase == "release") {
                const std::uint32_t button =
                    desktop_button_code(event);
                if (button == 0) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                return libliui_desktop_session_pointer_button(
                    session, button, phase == "press" ? 1 : 0);
            }
            return has_xy ? LIBLIUI_RESULT_OK
                          : LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (phase == "relative_motion") {
            const double rx = event.value(
                "relative_x", event.value("x", 0.0));
            const double ry = event.value(
                "relative_y", event.value("y", 0.0));
            if (!std::isfinite(rx) || !std::isfinite(ry)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            return libliui_desktop_session_pointer_motion_relative(
                session, rx, ry);
        }
        if (phase == "scroll" || phase == "scroll_stop") {
            const double dx = event.value(
                "scroll_x", event.value("x", 0.0));
            const double dy = event.value(
                "scroll_y", event.value("y", 0.0));
            if (!std::isfinite(dx) || !std::isfinite(dy)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            return libliui_desktop_session_pointer_scroll(
                session, dx, dy, phase == "scroll_stop" ? 1 : 0);
        }
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

    static libliui_result LIBLIUI_CALL input_event(
        void *userdata, const char *event_json) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || app->window == nullptr ||
            event_json == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        try {
            const nlohmann::json event =
                nlohmann::json::parse(event_json);
            if (!event.is_object() || !event.contains("type") ||
                !event["type"].is_string()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::string type = event["type"].get<std::string>();
            if (type == "pointer") {
                libliui::core::PointerEvent pointer;
                const std::string phase =
                    event.value("phase", std::string("move"));
                if (phase == "enter") {
                    pointer.type = PointerEventType::enter;
                } else if (phase == "leave") {
                    pointer.type = PointerEventType::leave;
                } else if (phase == "move" ||
                           phase == "motion") {
                    pointer.type = PointerEventType::move;
                } else if (phase == "press") {
                    pointer.type = PointerEventType::press;
                } else if (phase == "release") {
                    pointer.type = PointerEventType::release;
                } else if (phase == "scroll") {
                    pointer.type = PointerEventType::scroll;
                } else if (phase == "relative_motion") {
                    pointer.type = PointerEventType::relative_motion;
                } else {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const double x = event.value("x", 0.0);
                const double y = event.value("y", 0.0);
                const double scroll_x =
                    event.value("scroll_x", 0.0);
                const double scroll_y =
                    event.value("scroll_y", 0.0);
                if (!std::isfinite(x) || !std::isfinite(y) ||
                    !std::isfinite(scroll_x) ||
                    !std::isfinite(scroll_y)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                pointer.x = static_cast<float>(x);
                pointer.y = static_cast<float>(y);
                pointer.scroll_x = static_cast<float>(scroll_x);
                pointer.scroll_y = static_cast<float>(scroll_y);
                pointer.mods = event.value("mods", 0u);
                pointer.time = event.value("time", 0u);
                pointer.wheel = event.value("wheel", false);
                pointer.stop = event.value("stop", false);
                pointer.click_count =
                    event.value("click_count", 0u);
                pointer.double_click =
                    event.value("double_click", false);
                pointer.cancelled =
                    event.value("cancelled", false);
                pointer.relative_x =
                    event.value("relative_x", 0.0f);
                pointer.relative_y =
                    event.value("relative_y", 0.0f);
                if (event.contains("button")) {
                    if (!event["button"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const std::string button =
                        event["button"].get<std::string>();
                    if (button == "left") {
                        pointer.button = PointerButton::left;
                    } else if (button == "right") {
                        pointer.button = PointerButton::right;
                    } else if (button == "middle") {
                        pointer.button = PointerButton::middle;
                    } else {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                const auto result =
                    app->window->inject_pointer(pointer);
                if (!result) {
                    return result.error().code;
                }
            } else if (type == "touch") {
                libliui::core::TouchEvent touch;
                const std::string phase =
                    event.value("phase", std::string("move"));
                if (phase == "down") {
                    touch.type = libliui::core::TouchEventType::down;
                } else if (phase == "move") {
                    touch.type = libliui::core::TouchEventType::move;
                } else if (phase == "up") {
                    touch.type = libliui::core::TouchEventType::up;
                } else if (phase == "cancel") {
                    touch.type = libliui::core::TouchEventType::cancel;
                } else {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (event.contains("id")) {
                    if (!event["id"].is_number_integer()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const auto id = event["id"].get<std::int64_t>();
                    if (id < 0 || id > 4294967295LL) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    touch.id = static_cast<std::uint32_t>(id);
                }
                const double x = event.value("x", 0.0);
                const double y = event.value("y", 0.0);
                if (!std::isfinite(x) || !std::isfinite(y)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                touch.x = static_cast<float>(x);
                touch.y = static_cast<float>(y);
                touch.serial = event.value("serial", 0u);
                touch.time = event.value("time", 0u);
                const auto result =
                    app->window->inject_touch(touch);
                if (!result) {
                    return result.error().code;
                }
            } else if (type == "key") {
                libliui::core::KeyEvent key;
                const std::string phase =
                    event.value("phase", std::string("press"));
                if (phase != "press" && phase != "release") {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                key.pressed = phase == "press";
                std::uint32_t keysym = event.value("keysym", 0u);
                if (keysym == 0 && event.contains("key")) {
                    if (!event["key"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    keysym = xkb_keysym_from_name(
                        event["key"].get<std::string>().c_str(),
                        XKB_KEYSYM_CASE_INSENSITIVE);
                    if (keysym == XKB_KEY_NoSymbol) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                key.keysym = keysym;
                key.mods = event.value("mods", 0u);
                key.serial = event.value("serial", 0u);
                key.repeat = event.value("repeat", false);
                const std::string text =
                    event.value("text", std::string());
                key.text = text;
                const auto result = app->window->inject_key(key);
                if (!result) {
                    return result.error().code;
                }
            } else if (type == "text" || type == "ime") {
                libliui::core::TextInputEvent text_event;
                const std::string fallback =
                    type == "text" ? event.value("text", std::string())
                                   : std::string();
                const std::string commit =
                    event.value("commit", fallback);
                const std::string preedit =
                    event.value("preedit", std::string());
                text_event.commit = commit;
                text_event.preedit = preedit;
                text_event.preedit_cursor =
                    event.value("preedit_cursor", -1);
                text_event.delete_before =
                    event.value("delete_before", 0u);
                text_event.delete_after =
                    event.value("delete_after", 0u);
                const auto result =
                    app->window->inject_text_input(text_event);
                if (!result) {
                    return result.error().code;
                }
            } else {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }

    void start_agency_pump() {
        if (agency_pump_.joinable()) {
            return;
        }
        agency_pump_ = std::jthread(
            [this](std::stop_token token) {
                while (!token.stop_requested()) {
                    if (application != nullptr) {
                        (void)application->post(&App::tick_task, this);
                    }
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(16));
                }
            });
    }

    static void LIBLIUI_CALL tick_task(void *userdata) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || app->host_ == nullptr ||
            app->shutting_down_.load()) {
            return;
        }
        (void)libliui_agency_host_tick(app->host_);
    }

    bool settings_action(std::string_view node) {
        if (!account_panel_open_) {
            return false;
        }
        if (node == "jing.settings.close") {
            account_panel_open_ = false;
            host_input_focused_ = false;
            snapshot_delete_pending_.clear();
            return true;
        }
        if (node == "jing.settings.account.action") {
            if (account_busy_.load() || !account) {
                return false;
            }
            if (account->logged_in()) {
                start_account_logout();
            } else {
                start_account_login();
            }
            return true;
        }
        if (node == "jing.settings.auth_mode.auto" ||
            node == "jing.settings.auth_mode.account" ||
            node == "jing.settings.auth_mode.key") {
            if (!session_store) return false;
            const std::string mode =
                node == "jing.settings.auth_mode.auto"
                    ? "auto"
                    : (node == "jing.settings.auth_mode.account"
                           ? "account" : "api_key");
            (void)session_store->set_app_setting("deepseek_auth_mode", mode);
            set_kimi_input_focus(false);
            request_frame();
            return true;
        }
        if (node == "jing.settings.web_chat") {
            if (!session_store) return false;
            const bool next = session_store->app_setting("web_chat_mode")
                                  .value_or("off") != "on";
            (void)session_store->set_app_setting("web_chat_mode",
                                                 next ? "on" : "off");
            if (agent) {
                agent->set_web_chat_mode(next);
            }
            status = next
                         ? "已开启联网问答模式（请使用 deepseek-flash 模型，仅模型 token 计费）"
                         : "已关闭联网问答模式";
            request_frame();
            return true;
        }
        if (node == "jing.settings.workspace.pick") {
            if (path_picker_busy_.load()) {
                return false;
            }
            start_directory_picker(PathPickerTarget::workspace);
            return true;
        }
        if (node == "jing.settings.backup.pick") {
            if (path_picker_busy_.load()) {
                return false;
            }
            start_directory_picker(PathPickerTarget::git_backup);
            return true;
        }
        if (node == "jing.settings.backup.auto") {
            if (git_backup_busy_.load()) {
                return false;
            }
            toggle_git_backup_enabled();
            return true;
        }
        if (node == "jing.settings.backup.history") {
            if (git_backup_busy_.load() || busy_) {
                return false;
            }
            toggle_git_history_retention();
            return true;
        }
        if (node == "jing.settings.backup.run") {
            if (git_backup_busy_.load() || busy_) {
                return false;
            }
            start_git_backup();
            return true;
        }
        if (node == "jing.settings.backup.helper_cache") {
            if (busy_ || snapshot_busy_.load() ||
                !resolve_backup_helper()) {
                return false;
            }
            toggle_helper_auth_cache();
            return true;
        }
        if (node == "jing.settings.snapshots.initialize") {
            if (busy_ || snapshot_busy_.load() ||
                !resolve_backup_helper()) {
                return false;
            }
            const std::string source = backup_source_path();
            if (!source.empty() &&
                jing::is_btrfs_subvolume_root(source)) {
                return false;
            }
            snapshot_delete_pending_.clear();
            start_snapshot_operation(
                SnapshotOperation::initialize_subvolume);
            return true;
        }
        if (node == "jing.settings.snapshots.create") {
            if (busy_ || snapshot_busy_.load() ||
                !resolve_backup_helper()) {
                return false;
            }
            const std::string source = backup_source_path();
            if (source.empty() ||
                !jing::is_btrfs_subvolume_root(source)) {
                return false;
            }
            snapshot_delete_pending_.clear();
            start_snapshot_operation(SnapshotOperation::create);
            return true;
        }
        if (node == "jing.settings.snapshots.auto") {
            if (snapshot_busy_.load() ||
                !resolve_backup_helper()) {
                return false;
            }
            const std::string source = backup_source_path();
            if (source.empty() ||
                !jing::is_btrfs_subvolume_root(source)) {
                return false;
            }
            snapshot_delete_pending_.clear();
            toggle_btrfs_snapshot_enabled();
            return true;
        }
        if (const auto index = parse_index_suffix(
                node, "jing.settings.snapshots.delete.");
            index.has_value()) {
            if (busy_ || snapshot_busy_.load() ||
                !resolve_backup_helper()) {
                return false;
            }
            const auto snapshots = snapshot_names();
            if (*index >= snapshots.size()) {
                return false;
            }
            const std::string &name = snapshots[*index];
            if (snapshot_delete_pending_ == name) {
                snapshot_delete_pending_.clear();
                start_snapshot_operation(
                    SnapshotOperation::remove, name);
            } else {
                snapshot_delete_pending_ = name;
                snapshot_note_ = "再次调用确认删除: " + name;
            }
            return true;
        }
        if (const auto index = parse_index_suffix(
                node, "jing.settings.recovery.backup.");
            index.has_value()) {
            if (recovery_busy_.load()) {
                return false;
            }
            const auto backups = recovery_backups();
            if (*index >= backups.size()) {
                return false;
            }
            start_recovery_compare(backups[*index]);
            return true;
        }
        if (node == "jing.settings.recovery.back") {
            if (recovery_busy_.load()) {
                return false;
            }
            recovery_backup_.reset();
            recovery_files_.clear();
            recovery_selected_.clear();
            recovery_scroll_ = 0;
            recovery_note_.clear();
            return true;
        }
        if (node == "jing.settings.recovery.restore_selected") {
            if (recovery_busy_.load() || busy_) {
                return false;
            }
            start_recovery_restore(false);
            return true;
        }
        if (node == "jing.settings.recovery.restore_all") {
            if (recovery_busy_.load() || busy_) {
                return false;
            }
            start_recovery_restore(true);
            return true;
        }
        if (node == "jing.settings.recovery.export") {
            if (recovery_busy_.load() || path_picker_busy_.load() ||
                git_backup_busy_.load() || snapshot_busy_.load()) {
                return false;
            }
            start_directory_picker(PathPickerTarget::recovery_export);
            return true;
        }
        if (const auto index = parse_index_suffix(
                node, "jing.settings.recovery.file.");
            index.has_value()) {
            if (recovery_busy_.load() || busy_ ||
                *index >= recovery_files_.size() ||
                *index >= recovery_selected_.size()) {
                return false;
            }
            recovery_selected_[*index] =
                recovery_selected_[*index] == 0 ? 1 : 0;
            return true;
        }
        if (node == "jing.settings.state.pick") {
            if (path_picker_busy_.load() ||
                state_backup_busy_.load() ||
                recovery_busy_.load()) {
                return false;
            }
            start_directory_picker(PathPickerTarget::state_backup);
            return true;
        }
        if (node == "jing.settings.state.run") {
            if (state_backup_busy_.load() || busy_ ||
                git_backup_busy_.load() || snapshot_busy_.load() ||
                recovery_busy_.load() ||
                path_picker_busy_.load() ||
                state_backup_path().empty()) {
                return false;
            }
            start_state_backup();
            return true;
        }
        if (node == "jing.settings.state.retention") {
            if (state_backup_busy_.load() || busy_ ||
                path_picker_busy_.load()) {
                return false;
            }
            toggle_state_retention();
            return true;
        }
        if (node == "jing.settings.hosts.remote_toggle") {
            if (remote_session_ || !session_store) {
                return false;
            }
            toggle_remote_connections_enabled();
            return true;
        }
        if (node == "jing.settings.hosts.add") {
            if (remote_session_ || host_probe_busy_.load() ||
                !remote_connections_enabled()) {
                return false;
            }
            return start_add_remote_host();
        }
        if (const auto index = parse_index_suffix(
                node, "jing.settings.hosts.delete.");
            index.has_value()) {
            const auto hosts = configured_hosts();
            if (remote_session_ || *index >= hosts.size()) {
                return false;
            }
            return delete_remote_host(hosts[*index].name);
        }
        if (const auto index = parse_index_suffix(
                node, "jing.settings.hosts.item.");
            index.has_value()) {
            const auto hosts = configured_hosts();
            if (*index == 0) {
                return open_host_window(std::string{});
            }
            if (*index - 1 >= hosts.size()) {
                return false;
            }
            return open_host_window(hosts[*index - 1].name);
        }
        return false;
    }

    void refresh_jobs_snapshot() {
        backup_jobs_snapshot_.clear();
        if (!agent) {
            jobs_snapshot_.clear();
            if (session_store) {
                backup_jobs_snapshot_ =
                    session_store->recent_jobs(40);
            }
            if (jobs_row_count() == 0) {
                jobs_panel_open_ = false;
            }
            return;
        }
        jobs_snapshot_ = agent->shell_job_snapshot();
        if (session_store) {
            backup_jobs_snapshot_ =
                session_store->recent_jobs(40);
        }
        if (jobs_row_count() == 0) {
            jobs_panel_open_ = false;
        }
    }

    std::size_t jobs_row_count() const {
        return jobs_snapshot_.size() + backup_jobs_snapshot_.size();
    }

    void refresh_memory_snapshot() {
        memory_notes_snapshot_.clear();
        todo_snapshot_.clear();
        if (!session_store) {
            return;
        }
        memory_notes_snapshot_ = session_store->list_memory_notes(50);
        if (session_store->has_current()) {
            todo_snapshot_ =
                session_store->session_todos(session_store->current_id());
        }
    }

    void refresh_operations_snapshot() {
        operations_snapshot_.clear();
        if (!session_store) {
            return;
        }
        operations_snapshot_ =
            session_store->search_operations("", "", 0, 0, 20);
    }

    void refresh_archive_snapshot() {
        archive_sessions_snapshot_.clear();
        archive_stats_ = {};
        if (!session_store) {
            return;
        }
        archive_stats_ = session_store->storage_stats();
        for (const jing::SessionSummary &session :
             session_store->sessions()) {
            if (session.archived) {
                archive_sessions_snapshot_.push_back(session);
            }
        }
    }

    void sync_world() {
        if (world_ == nullptr || !world_dirty_) {
            return;
        }
        world_dirty_ = false;
        refresh_jobs_snapshot();
        if (memory_panel_open_) {
            refresh_memory_snapshot();
        }
        if (operations_panel_open_) {
            refresh_operations_snapshot();
        }
        if (archive_panel_open_) {
            refresh_archive_snapshot();
        }
        const std::vector<jing::SessionSummary> empty_sessions;
        const std::vector<Entry> empty_entries;
        const auto sessions_snapshot =
            session_store ? session_store->sessions_snapshot() : nullptr;
        const auto entries_snapshot =
            session_store ? session_store->entries_snapshot() : nullptr;
        const std::vector<jing::SessionSummary> &session_summaries =
            sessions_snapshot ? *sessions_snapshot : empty_sessions;
        const std::vector<Entry> &entries =
            entries_snapshot ? *entries_snapshot : empty_entries;
        const auto set_node = [&](const libliui_agency_node_desc &node) {
            (void)libliui_agency_world_set_node(world_, &node);
        };
        libliui_agency_node_desc window_node{};
        window_node.struct_size =
            static_cast<std::uint32_t>(sizeof(window_node));
        window_node.id = "jing.window";
        window_node.role = "window";
        window_node.name = "景";
        if (remote_session_ && remote_local_daemon_) {
            window_description_ = "实现愿望的窗口 · 本机服务端";
        } else if (remote_session_) {
            window_description_ =
                "实现愿望的窗口 · 远程会话 " + remote_host_;
        } else if (!active_host_name_.empty()) {
            window_description_ =
                "实现愿望的窗口 · 执行主机 " + active_host_name_;
        } else {
            window_description_ = "实现愿望的窗口";
        }
        window_node.description = window_description_.c_str();
        window_node.value =
            window_minimized_.load() ? "托盘" : "显示";
        window_node.bounds[0] = 0.0;
        window_node.bounds[1] = 0.0;
        window_node.bounds[2] = window_width;
        window_node.bounds[3] = window_height;
        window_node.flags =
            (window_active_.load() && !window_minimized_.load())
                ? LIBLIUI_AGENCY_NODE_ACTIVE
                : 0u;
        static const char *window_actions[] = {
            "hide_to_tray", "restore_from_tray"};
        window_node.actions = window_actions;
        window_node.action_count = 2;
        set_node(window_node);

        std::set<std::string> next_dynamic_nodes;
        static const char *invoke_actions[] = {"invoke"};
        const auto set_dynamic_node =
            [&](const libliui_agency_node_desc &node) {
                set_node(node);
                if (node.id != nullptr) {
                    next_dynamic_nodes.emplace(node.id);
                }
            };
        const auto set_button = [&](const char *id, const Rect &bounds,
                                    std::string_view name,
                                    std::string_view description,
                                    std::string_view value,
                                    bool disabled, bool checked = false) {
            const std::string name_text(name);
            const std::string description_text(description);
            const std::string value_text(value);
            libliui_agency_node_desc button{};
            button.struct_size =
                static_cast<std::uint32_t>(sizeof(button));
            button.id = id;
            button.parent = "jing.window";
            button.role = "button";
            button.name = name_text.c_str();
            button.description = description_text.c_str();
            button.value = value_text.c_str();
            button.bounds[0] = bounds.x;
            button.bounds[1] = bounds.y;
            button.bounds[2] = bounds.width;
            button.bounds[3] = bounds.height;
            button.flags =
                (disabled ? LIBLIUI_AGENCY_NODE_DISABLED : 0u) |
                (checked ? LIBLIUI_AGENCY_NODE_CHECKED : 0u);
            button.actions = invoke_actions;
            button.action_count = 1;
            set_node(button);
        };
        const jing::PermissionMode current_permission =
            agent ? agent->permission_mode()
                  : jing::PermissionMode::workspace_write;
        const std::string permission_text =
            permission_label(current_permission);
        const std::string current_model =
            agent ? agent->model() : default_model;
        const std::string current_effort =
            agent ? agent->reasoning_effort()
                  : default_reasoning_effort;
        const std::string model_text =
            current_model + " · " + reasoning_label(current_effort);
        set_button("jing.new_chat", sidebar_new_chat_rect(),
                   "新对话", "新建会话", {}, busy_);
        set_button("jing.fork", sidebar_fork_rect(), "分支",
                   "创建当前会话的分支", {}, busy_);
        set_button("jing.export", sidebar_export_rect(), "导出",
                   "导出当前会话", {}, busy_);
        set_button("jing.archive", sidebar_archive_rect(), "冷归档",
                   "查看冷归档统计与归档会话", {}, false);
        set_button("jing.operations", sidebar_operations_rect(), "操作账本",
                   "查看最近操作并重放只读 shell 命令", {}, false);
        set_button("jing.memory", sidebar_memory_rect(), "记忆与待办",
                   "查看跨会话记忆和当前会话待办", {}, false);
        set_button("jing.settings", sidebar_settings_rect(), "设置",
                   "打开设置面板", {}, false);
        set_button("jing.permission", permission_settings_button_rect(),
                   "权限: " + permission_text, "当前权限模式",
                   permission_text, busy_);
        set_button("jing.model", model_settings_button_rect(),
                   "模型: " + model_text, "当前模型与思考强度",
                   model_text, busy_);
        set_button("jing.desktop_control", desktop_control_button_rect(),
                   "屏幕和键鼠控制", desktop_control_description(),
                   desktop_control_state_text(), desktop_control_opening(),
                   desktop_control_ready());
        if (desktop_public_state_.load() ==
            static_cast<std::uint32_t>(
                LIBLIUI_DESKTOP_SESSION_READY)) {
            const std::string report =
                desktop_capabilities_report_json();
            const Rect boundaries = desktop_control_button_rect();
            libliui_agency_node_desc capabilities{};
            capabilities.struct_size =
                static_cast<std::uint32_t>(
                    sizeof(capabilities));
            capabilities.id = "jing.desktop.capabilities";
            capabilities.parent = "jing.desktop_control";
            capabilities.role = "label";
            capabilities.name = "桌面后端能力";
            capabilities.description =
                "后端自动探测报告（含缓存信息）";
            capabilities.value = report.c_str();
            capabilities.bounds[0] = boundaries.x;
            capabilities.bounds[1] = boundaries.y;
            capabilities.bounds[2] = boundaries.width;
            capabilities.bounds[3] = boundaries.height;
            set_dynamic_node(capabilities);
        }
        set_button("jing.send", send_button_rect(),
                   busy_ ? "追加" : "发送",
                   busy_ ? "追加愿望到当前回合" : "发送愿望", {},
                   !has_non_space(input_text()));
        if (busy_ && agent) {
            libliui_agency_node_desc stop_node{};
            stop_node.struct_size =
                static_cast<std::uint32_t>(sizeof(stop_node));
            stop_node.id = "jing.stop";
            stop_node.parent = "jing.window";
            stop_node.role = "button";
            stop_node.name = "停止";
            stop_node.description = "停止当前回合";
            const Rect stop = system_action_rect();
            stop_node.bounds[0] = stop.x;
            stop_node.bounds[1] = stop.y;
            stop_node.bounds[2] = stop.width;
            stop_node.bounds[3] = stop.height;
            stop_node.actions = invoke_actions;
            stop_node.action_count = 1;
            set_dynamic_node(stop_node);
        }

        {
            std::size_t running_jobs = 0;
            std::string jobs_description;
            for (const auto &job : jobs_snapshot_) {
                if (!job.finished) {
                    ++running_jobs;
                }
                if (!jobs_description.empty()) {
                    jobs_description += "; ";
                }
                jobs_description += job.id + " ";
                jobs_description += job.finished ? "已结束" : "运行中";
                jobs_description += " · " + job.command;
            }
            for (const auto &job : backup_jobs_snapshot_) {
                if (job.status == "queued" ||
                    job.status == "running") {
                    ++running_jobs;
                }
                if (!jobs_description.empty()) {
                    jobs_description += "; ";
                }
                jobs_description += job.kind + " " + job.id + " " +
                                    job.status;
                if (!job.error.empty()) {
                    jobs_description += " · " + job.error;
                }
            }
            libliui_agency_node_desc jobs_node{};
            jobs_node.struct_size =
                static_cast<std::uint32_t>(sizeof(jobs_node));
            jobs_node.id = "jing.jobs";
            jobs_node.parent = "jing.window";
            jobs_node.role = "button";
            jobs_node.name = "作业";
            jobs_node.description =
                jobs_description.empty() ? "当前没有任务"
                                         : jobs_description.c_str();
            const std::string jobs_value =
                jobs_row_count() == 0
                    ? std::string("0")
                    : std::to_string(running_jobs) + "/" +
                          std::to_string(jobs_row_count());
            jobs_node.value = jobs_value.c_str();
            const Rect bounds = jobs_button_rect();
            jobs_node.bounds[0] = bounds.x;
            jobs_node.bounds[1] = bounds.y;
            jobs_node.bounds[2] = bounds.width;
            jobs_node.bounds[3] = bounds.height;
            jobs_node.flags =
                (jobs_panel_open_ ? LIBLIUI_AGENCY_NODE_CHECKED : 0u) |
                (jobs_row_count() == 0 && !jobs_panel_open_
                     ? LIBLIUI_AGENCY_NODE_DISABLED
                     : 0u);
            jobs_node.actions = invoke_actions;
            jobs_node.action_count = 1;
            set_dynamic_node(jobs_node);
            if (jobs_panel_open_) {
                const std::size_t rows = jobs_row_count();
                const std::size_t shell_rows = jobs_snapshot_.size();
                const Rect panel = jobs_panel_rect(rows);
                libliui_agency_node_desc panel_node{};
                panel_node.struct_size =
                    static_cast<std::uint32_t>(sizeof(panel_node));
                panel_node.id = "jing.jobs.panel";
                panel_node.parent = "jing.window";
                panel_node.role = "dialog";
                panel_node.name = "任务中心";
                panel_node.description = "shell 与备份/恢复任务列表";
                panel_node.value = jobs_value.c_str();
                panel_node.bounds[0] = panel.x;
                panel_node.bounds[1] = panel.y;
                panel_node.bounds[2] = panel.width;
                panel_node.bounds[3] = panel.height;
                set_dynamic_node(panel_node);
                for (std::size_t index = 0;
                     index < rows && index < jobs_panel_max_rows;
                     ++index) {
                    libliui_agency_node_desc row{};
                    row.struct_size =
                        static_cast<std::uint32_t>(sizeof(row));
                    const std::string row_id =
                        "jing.jobs.row." + std::to_string(index);
                    row.id = row_id.c_str();
                    row.parent = "jing.jobs.panel";
                    row.role = "label";
                    const Rect row_rect = jobs_row_stop_rect(index, rows);
                    row.bounds[0] = panel.x + 24.0f;
                    row.bounds[1] = row_rect.y - 8.0f;
                    row.bounds[2] = panel.width - 150.0f;
                    row.bounds[3] = 50.0f;
                    row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                    std::string row_name;
                    std::string row_description;
                    std::string row_value;
                    bool active = false;
                    if (index < shell_rows) {
                        const jing::Agent::ShellJobInfo &job =
                            jobs_snapshot_[index];
                        row_name = job.id;
                        row_description = job.command;
                        row_value = job.id +
                                    (job.finished
                                         ? std::string(" 已结束")
                                         : std::string(" 运行中"));
                        active = !job.finished;
                    } else {
                        const jing::JobInfo &job =
                            backup_jobs_snapshot_[index - shell_rows];
                        row_name = job.kind + " " + job.id;
                        row_description = job.request + " · " +
                                          job.status;
                        if (!job.error.empty()) {
                            row_description += " · " + job.error;
                        }
                        row_value = job.id + " " + job.status;
                        active = job.status == "queued" ||
                                 job.status == "running";
                    }
                    row.name = row_name.c_str();
                    row.description = row_description.c_str();
                    row.value = row_value.c_str();
                    set_dynamic_node(row);
                    if (active) {
                        libliui_agency_node_desc stop_button{};
                        stop_button.struct_size =
                            static_cast<std::uint32_t>(
                                sizeof(stop_button));
                        const std::string stop_id =
                            "jing.jobs.stop." + std::to_string(index);
                        stop_button.id = stop_id.c_str();
                        stop_button.parent = row_id.c_str();
                        stop_button.role = "button";
                        stop_button.name =
                            index < shell_rows ? "停止" : "取消";
                        stop_button.description =
                            index < shell_rows
                                ? "停止这个 shell 作业"
                                : "取消这个异步任务";
                        stop_button.bounds[0] = row_rect.x;
                        stop_button.bounds[1] = row_rect.y;
                        stop_button.bounds[2] = row_rect.width;
                        stop_button.bounds[3] = row_rect.height;
                        stop_button.flags =
                            LIBLIUI_AGENCY_NODE_FOCUSABLE;
                        stop_button.actions = invoke_actions;
                        stop_button.action_count = 1;
                        set_dynamic_node(stop_button);
                    }
                }
                libliui_agency_node_desc close_button{};
                close_button.struct_size =
                    static_cast<std::uint32_t>(sizeof(close_button));
                close_button.id = "jing.jobs.close";
                close_button.parent = "jing.jobs.panel";
                close_button.role = "button";
                close_button.name = "关闭";
                close_button.description = "关闭作业面板";
                const Rect close_rect = jobs_close_rect(rows);
                close_button.bounds[0] = close_rect.x;
                close_button.bounds[1] = close_rect.y;
                close_button.bounds[2] = close_rect.width;
                close_button.bounds[3] = close_rect.height;
                close_button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                close_button.actions = invoke_actions;
                close_button.action_count = 1;
                set_dynamic_node(close_button);
            }
        }

        if (archive_panel_open_ && !account_panel_open_) {
            const Rect panel = archive_panel_rect();
            libliui_agency_node_desc panel_node{};
            panel_node.struct_size =
                static_cast<std::uint32_t>(sizeof(panel_node));
            panel_node.id = "jing.archive.panel";
            panel_node.parent = "jing.window";
            panel_node.role = "dialog";
            panel_node.name = "冷归档";
            panel_node.description = "冷归档统计与归档会话列表";
            panel_node.bounds[0] = panel.x;
            panel_node.bounds[1] = panel.y;
            panel_node.bounds[2] = panel.width;
            panel_node.bounds[3] = panel.height;
            set_dynamic_node(panel_node);
            for (std::size_t index = 0;
                 index < archive_sessions_snapshot_.size() &&
                 index < archive_panel_rows;
                 ++index) {
                const jing::SessionSummary &session =
                    archive_sessions_snapshot_[index];
                libliui_agency_node_desc row{};
                row.struct_size =
                    static_cast<std::uint32_t>(sizeof(row));
                const std::string row_id =
                    "jing.archive.row." + std::to_string(index);
                row.id = row_id.c_str();
                row.parent = "jing.archive.panel";
                row.role = "label";
                row.name = session.title.c_str();
                row.description = session.id.c_str();
                row.value = session.id.c_str();
                const Rect row_rect = archive_open_rect(index);
                row.bounds[0] = panel.x + 24.0f;
                row.bounds[1] = row_rect.y - 8.0f;
                row.bounds[2] = panel.width - 150.0f;
                row.bounds[3] = 34.0f;
                row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(row);
                libliui_agency_node_desc open{};
                open.struct_size =
                    static_cast<std::uint32_t>(sizeof(open));
                const std::string open_id =
                    "jing.archive.open." + std::to_string(index);
                open.id = open_id.c_str();
                open.parent = row_id.c_str();
                open.role = "button";
                open.name = "打开";
                open.description = "打开归档会话并把事件移回热库";
                open.bounds[0] = row_rect.x;
                open.bounds[1] = row_rect.y;
                open.bounds[2] = row_rect.width;
                open.bounds[3] = row_rect.height;
                open.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                open.actions = invoke_actions;
                open.action_count = 1;
                set_dynamic_node(open);
            }
            libliui_agency_node_desc close{};
            close.struct_size =
                static_cast<std::uint32_t>(sizeof(close));
            close.id = "jing.archive.close";
            close.parent = "jing.archive.panel";
            close.role = "button";
            close.name = "关闭";
            close.description = "关闭冷归档面板";
            const Rect close_rect = archive_close_rect();
            close.bounds[0] = close_rect.x;
            close.bounds[1] = close_rect.y;
            close.bounds[2] = close_rect.width;
            close.bounds[3] = close_rect.height;
            close.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            close.actions = invoke_actions;
            close.action_count = 1;
            set_dynamic_node(close);
        }

        if (operations_panel_open_ && !account_panel_open_) {
            const Rect panel = operations_panel_rect();
            libliui_agency_node_desc panel_node{};
            panel_node.struct_size =
                static_cast<std::uint32_t>(sizeof(panel_node));
            panel_node.id = "jing.operations.panel";
            panel_node.parent = "jing.window";
            panel_node.role = "dialog";
            panel_node.name = "操作账本";
            panel_node.description = "最近操作记录与只读重放";
            panel_node.bounds[0] = panel.x;
            panel_node.bounds[1] = panel.y;
            panel_node.bounds[2] = panel.width;
            panel_node.bounds[3] = panel.height;
            set_dynamic_node(panel_node);
            for (std::size_t index = 0;
                 index < operations_snapshot_.size() &&
                 index < operations_panel_rows;
                 ++index) {
                const jing::Operation &operation =
                    operations_snapshot_[index];
                libliui_agency_node_desc row{};
                row.struct_size =
                    static_cast<std::uint32_t>(sizeof(row));
                const std::string row_id =
                    "jing.operations.row." + std::to_string(index);
                row.id = row_id.c_str();
                row.parent = "jing.operations.panel";
                row.role = "label";
                row.name = operation.tool.c_str();
                row.description = operation.command.c_str();
                row.value = operation.command.c_str();
                const Rect row_rect =
                    operations_replay_rect(index);
                row.bounds[0] = panel.x + 24.0f;
                row.bounds[1] = row_rect.y - 8.0f;
                row.bounds[2] = panel.width - 150.0f;
                row.bounds[3] = 40.0f;
                row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(row);
                if (operation.tool == "shell" &&
                    jing::shell_command_read_only(operation.command)) {
                    libliui_agency_node_desc replay{};
                    replay.struct_size =
                        static_cast<std::uint32_t>(sizeof(replay));
                    const std::string replay_id =
                        "jing.operations.replay." +
                        std::to_string(index);
                    replay.id = replay_id.c_str();
                    replay.parent = row_id.c_str();
                    replay.role = "button";
                    replay.name = "重放";
                    replay.description = "只读重放这条 shell 命令";
                    replay.bounds[0] = row_rect.x;
                    replay.bounds[1] = row_rect.y;
                    replay.bounds[2] = row_rect.width;
                    replay.bounds[3] = row_rect.height;
                    replay.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    replay.actions = invoke_actions;
                    replay.action_count = 1;
                    set_dynamic_node(replay);
                }
            }
            libliui_agency_node_desc close{};
            close.struct_size =
                static_cast<std::uint32_t>(sizeof(close));
            close.id = "jing.operations.close";
            close.parent = "jing.operations.panel";
            close.role = "button";
            close.name = "关闭";
            close.description = "关闭操作账本";
            const Rect close_rect = operations_close_rect();
            close.bounds[0] = close_rect.x;
            close.bounds[1] = close_rect.y;
            close.bounds[2] = close_rect.width;
            close.bounds[3] = close_rect.height;
            close.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            close.actions = invoke_actions;
            close.action_count = 1;
            set_dynamic_node(close);
        }

        if (memory_panel_open_ && !account_panel_open_) {
            const Rect panel = memory_panel_rect();
            libliui_agency_node_desc panel_node{};
            panel_node.struct_size =
                static_cast<std::uint32_t>(sizeof(panel_node));
            panel_node.id = "jing.memory.panel";
            panel_node.parent = "jing.window";
            panel_node.role = "dialog";
            panel_node.name = "记忆与待办";
            panel_node.description = "长期记忆笔记与当前会话待办";
            panel_node.bounds[0] = panel.x;
            panel_node.bounds[1] = panel.y;
            panel_node.bounds[2] = panel.width;
            panel_node.bounds[3] = panel.height;
            set_dynamic_node(panel_node);
            for (std::size_t index = 0;
                 index < memory_notes_snapshot_.size() &&
                 index < memory_notes_panel_rows;
                 ++index) {
                const jing::MemoryNote &note =
                    memory_notes_snapshot_[index];
                libliui_agency_node_desc row{};
                row.struct_size =
                    static_cast<std::uint32_t>(sizeof(row));
                const std::string row_id =
                    "jing.memory.note." + std::to_string(index);
                row.id = row_id.c_str();
                row.parent = "jing.memory.panel";
                row.role = "label";
                const std::string note_name =
                    "#" + std::to_string(note.id);
                row.name = note_name.c_str();
                row.description = note.text.c_str();
                row.value = note.text.c_str();
                const Rect row_rect = memory_note_delete_rect(index);
                row.bounds[0] = panel.x + 24.0f;
                row.bounds[1] = row_rect.y - 8.0f;
                row.bounds[2] = panel.width - 150.0f;
                row.bounds[3] = 34.0f;
                row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(row);
                libliui_agency_node_desc remove{};
                remove.struct_size =
                    static_cast<std::uint32_t>(sizeof(remove));
                const std::string remove_id =
                    "jing.memory.delete." + std::to_string(index);
                remove.id = remove_id.c_str();
                remove.parent = row_id.c_str();
                remove.role = "button";
                remove.name = "删除";
                remove.description = "删除这条记忆笔记";
                remove.bounds[0] = row_rect.x;
                remove.bounds[1] = row_rect.y;
                remove.bounds[2] = row_rect.width;
                remove.bounds[3] = row_rect.height;
                remove.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                remove.actions = invoke_actions;
                remove.action_count = 1;
                set_dynamic_node(remove);
            }
            for (std::size_t index = 0;
                 index < todo_snapshot_.size() &&
                 index < memory_todos_panel_rows;
                 ++index) {
                const jing::SessionTodoItem &todo =
                    todo_snapshot_[index];
                libliui_agency_node_desc row{};
                row.struct_size =
                    static_cast<std::uint32_t>(sizeof(row));
                const std::string row_id =
                    "jing.todo.row." + std::to_string(index);
                row.id = row_id.c_str();
                row.parent = "jing.memory.panel";
                row.role = "label";
                row.name = todo.status.c_str();
                row.description = todo.content.c_str();
                row.value = todo.content.c_str();
                const Rect row_rect = memory_todo_toggle_rect(index);
                row.bounds[0] = panel.x + 24.0f;
                row.bounds[1] = row_rect.y - 8.0f;
                row.bounds[2] = panel.width - 150.0f;
                row.bounds[3] = 34.0f;
                row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(row);
                libliui_agency_node_desc toggle{};
                toggle.struct_size =
                    static_cast<std::uint32_t>(sizeof(toggle));
                const std::string toggle_id =
                    "jing.todo.toggle." + std::to_string(index);
                toggle.id = toggle_id.c_str();
                toggle.parent = row_id.c_str();
                toggle.role = "button";
                toggle.name =
                    todo.status == "completed" ? "恢复" : "完成";
                toggle.description = "切换这个待办的状态";
                toggle.bounds[0] = row_rect.x;
                toggle.bounds[1] = row_rect.y;
                toggle.bounds[2] = row_rect.width;
                toggle.bounds[3] = row_rect.height;
                toggle.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                toggle.actions = invoke_actions;
                toggle.action_count = 1;
                set_dynamic_node(toggle);
            }
            libliui_agency_node_desc close{};
            close.struct_size =
                static_cast<std::uint32_t>(sizeof(close));
            close.id = "jing.memory.close";
            close.parent = "jing.memory.panel";
            close.role = "button";
            close.name = "关闭";
            close.description = "关闭记忆与待办面板";
            const Rect close_rect = memory_close_rect();
            close.bounds[0] = close_rect.x;
            close.bounds[1] = close_rect.y;
            close.bounds[2] = close_rect.width;
            close.bounds[3] = close_rect.height;
            close.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            close.actions = invoke_actions;
            close.action_count = 1;
            set_dynamic_node(close);
        }

        static const char *wish_actions[] = {
            "focus", "set_text", "set_text_selection"};
        libliui_agency_node_desc wish_node{};
        wish_node.struct_size =
            static_cast<std::uint32_t>(sizeof(wish_node));
        wish_node.id = "jing.wish";
        wish_node.parent = "jing.window";
        wish_node.role = "text_field";
        wish_node.name = "愿望";
        wish_node.description = "输入要交给景的愿望";
        const std::string_view wish_text = input_text();
        wish_node.value =
            wish_text.empty() ? "" : wish_text.data();
        const Rect field = input_field_rect();
        wish_node.bounds[0] = field.x;
        wish_node.bounds[1] = field.y;
        wish_node.bounds[2] = field.width;
        wish_node.bounds[3] = field.height;
        wish_node.flags =
            LIBLIUI_AGENCY_NODE_HAS_TEXT |
            LIBLIUI_AGENCY_NODE_EDITABLE |
            LIBLIUI_AGENCY_NODE_FOCUSABLE |
            (input_focused_ ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
        wish_node.caret =
            input_edit_ ? input_edit_->cursor() : 0;
        wish_node.anchor =
            input_edit_ ? input_edit_->anchor() : 0;
        wish_node.actions = wish_actions;
        wish_node.action_count = 3;
        set_node(wish_node);

        static const char *scroll_actions[] = {"scroll"};
        libliui_agency_node_desc chat_scroll_node{};
        chat_scroll_node.struct_size =
            static_cast<std::uint32_t>(sizeof(chat_scroll_node));
        chat_scroll_node.id = "jing.chat";
        chat_scroll_node.parent = "jing.window";
        chat_scroll_node.role = "scroll_pane";
        chat_scroll_node.name = "会话";
        chat_scroll_node.description = "当前聊天视口";
        const Rect chat_viewport = conversation_viewport_rect();
        chat_scroll_node.bounds[0] = chat_viewport.x;
        chat_scroll_node.bounds[1] = chat_viewport.y;
        chat_scroll_node.bounds[2] = chat_viewport.width;
        chat_scroll_node.bounds[3] = chat_viewport.height;
        chat_scroll_node.flags =
            LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
        chat_scroll_node.numeric_value = conversation_scroll_target_;
        chat_scroll_node.numeric_min = 0.0;
        chat_scroll_node.numeric_max = conversation_max_scroll();
        chat_scroll_node.numeric_increment = 48.0;
        chat_scroll_node.actions = scroll_actions;
        chat_scroll_node.action_count = 1;
        set_node(chat_scroll_node);

        libliui_agency_node_desc log_scroll_node{};
        log_scroll_node.struct_size =
            static_cast<std::uint32_t>(sizeof(log_scroll_node));
        log_scroll_node.id = "jing.log";
        log_scroll_node.parent = "jing.window";
        log_scroll_node.role = "scroll_pane";
        log_scroll_node.name = "控制流";
        log_scroll_node.description = "右侧系统控制流视口";
        const Rect log_viewport = system_rect();
        log_scroll_node.bounds[0] = log_viewport.x;
        log_scroll_node.bounds[1] = log_viewport.y;
        log_scroll_node.bounds[2] = log_viewport.width;
        log_scroll_node.bounds[3] = log_viewport.height;
        log_scroll_node.flags =
            LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
        log_scroll_node.numeric_value = system_scroll_target_;
        log_scroll_node.numeric_min = 0.0;
        log_scroll_node.numeric_max = system_max_scroll();
        log_scroll_node.numeric_increment = 48.0;
        log_scroll_node.actions = scroll_actions;
        log_scroll_node.action_count = 1;
        set_node(log_scroll_node);

        libliui_agency_node_desc status_node{};
        status_node.struct_size =
            static_cast<std::uint32_t>(sizeof(status_node));
        status_node.id = "jing.status";
        status_node.parent = "jing.window";
        status_node.role = "label";
        status_node.name = "状态";
        status_node.value = status.c_str();
        const Rect center_panel = center_rect();
        status_node.bounds[0] = center_panel.x + center_panel.width - 250.0;
        status_node.bounds[1] = center_panel.y + 26.0;
        status_node.bounds[2] = 230.0;
        status_node.bounds[3] = 24.0;
        status_node.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
        set_node(status_node);

        libliui_agency_node_desc session_node{};
        session_node.struct_size =
            static_cast<std::uint32_t>(sizeof(session_node));
        session_node.id = "jing.session";
        session_node.parent = "jing.window";
        session_node.role = "label";
        session_node.name = "当前会话";
        const std::string session_id_text =
            session_store ? session_store->current_id() : std::string{};
        const std::string session_title_text =
            session_store ? session_store->current_title()
                          : std::string("新对话");
        session_node.description = session_id_text.c_str();
        session_node.value = session_title_text.c_str();
        const Rect sidebar_panel = sidebar_rect();
        session_node.bounds[0] = sidebar_panel.x;
        session_node.bounds[1] = sidebar_panel.y + 80.0;
        session_node.bounds[2] = sidebar_panel.width;
        session_node.bounds[3] = 38.0;
        session_node.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
        set_node(session_node);

        static const char *search_actions[] = {"focus", "set_text"};
        libliui_agency_node_desc search_node{};
        search_node.struct_size =
            static_cast<std::uint32_t>(sizeof(search_node));
        search_node.id = "jing.search";
        search_node.parent = "jing.window";
        search_node.role = "text_field";
        search_node.name = "搜索";
        const std::string search_description =
            search_active()
                ? std::string("FTS 搜索结果 ") +
                      std::to_string(search_hits_.size()) + " 条"
                : std::string("搜索当前或全部会话");
        const std::string search_value(search_text());
        search_node.description = search_description.c_str();
        search_node.value =
            search_value.empty() ? "" : search_value.c_str();
        const Rect search_field = sidebar_search_field_rect();
        search_node.bounds[0] = search_field.x;
        search_node.bounds[1] = search_field.y;
        search_node.bounds[2] = search_field.width;
        search_node.bounds[3] = search_field.height;
        search_node.flags =
            LIBLIUI_AGENCY_NODE_HAS_TEXT |
            LIBLIUI_AGENCY_NODE_EDITABLE |
            LIBLIUI_AGENCY_NODE_FOCUSABLE |
            (search_focused_ ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
        search_node.actions = search_actions;
        search_node.action_count = 2;
        search_node.caret = search_edit_ ? search_edit_->cursor() : 0;
        search_node.anchor = search_edit_ ? search_edit_->anchor() : 0;
        set_node(search_node);

        static const char *approval_actions[] = {
            "allow", "deny", "allow_turn", "remember"};
        libliui_agency_node_desc approval_node{};
        approval_node.struct_size =
            static_cast<std::uint32_t>(sizeof(approval_node));
        approval_node.id = "jing.approval";
        approval_node.parent = "jing.window";
        approval_node.role = "dialog";
        approval_node.name = "工具审批";
        approval_node.description = "当前等待确认的系统操作";
        approval_node.value =
            approval_command_ ? approval_command_->c_str() : "";
        approval_node.bounds[0] = approval_panel_rect().x;
        approval_node.bounds[1] = approval_panel_rect().y;
        approval_node.bounds[2] = approval_panel_rect().width;
        approval_node.bounds[3] = approval_panel_rect().height;
        approval_node.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
        if (approval_command_) {
            approval_node.actions = approval_actions;
            approval_node.action_count = 4;
        }
        set_node(approval_node);
        if (approval_command_) {
            const auto add_approval_button =
                [&](const char *id, const Rect &rect,
                    const char *name, const char *description) {
                    libliui_agency_node_desc button{};
                    button.struct_size =
                        static_cast<std::uint32_t>(sizeof(button));
                    button.id = id;
                    button.parent = "jing.approval";
                    button.role = "button";
                    button.name = name;
                    button.description = description;
                    button.bounds[0] = rect.x;
                    button.bounds[1] = rect.y;
                    button.bounds[2] = rect.width;
                    button.bounds[3] = rect.height;
                    button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    button.actions = invoke_actions;
                    button.action_count = 1;
                    set_dynamic_node(button);
                };
            add_approval_button(
                "jing.approval.remember", approval_remember_rect(),
                "本会话记住",
                "允许当前命令并在本会话记住该命令");
            add_approval_button(
                "jing.approval.allow_turn", approval_allow_turn_rect(),
                "本回合全部允许",
                "允许当前命令以及本回合之后的所有审批请求");
            add_approval_button(
                "jing.approval.allow", approval_allow_rect(),
                "允许执行", "允许执行当前等待确认的系统操作");
            add_approval_button(
                "jing.approval.deny", approval_deny_rect(),
                "拒绝", "拒绝当前等待确认的系统操作");
        }
        if (pending_question_) {
            const jing::UserQuestion &question = *pending_question_;
            const std::string header =
                question.header.empty() ? "需要你的选择"
                                        : question.header;
            libliui_agency_node_desc dialog{};
            dialog.struct_size =
                static_cast<std::uint32_t>(sizeof(dialog));
            dialog.id = "jing.question";
            dialog.parent = "jing.window";
            dialog.role = "dialog";
            dialog.name = header.c_str();
            dialog.description = "需要用户选择的决策";
            dialog.value = question.question.c_str();
            const Rect panel = question_panel_rect(question);
            dialog.bounds[0] = panel.x;
            dialog.bounds[1] = panel.y;
            dialog.bounds[2] = panel.width;
            dialog.bounds[3] = panel.height;
            dialog.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
            set_dynamic_node(dialog);
            for (std::size_t index = 0;
                 index < question.options.size(); ++index) {
                const std::string id =
                    "jing.question.option." +
                    std::to_string(index);
                const std::string label =
                    std::to_string(index + 1) + ". " +
                    question.options[index].label;
                const Rect rect =
                    question_option_rect(question, index);
                libliui_agency_node_desc button{};
                button.struct_size =
                    static_cast<std::uint32_t>(sizeof(button));
                button.id = id.c_str();
                button.parent = "jing.question";
                button.role = "button";
                button.name = label.c_str();
                button.description =
                    question.options[index].description.c_str();
                button.bounds[0] = rect.x;
                button.bounds[1] = rect.y;
                button.bounds[2] = rect.width;
                button.bounds[3] = rect.height;
                button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                button.actions = invoke_actions;
                button.action_count = 1;
                set_dynamic_node(button);
            }
            if (question.allow_free_text) {
                static const char *question_text_actions[] = {
                    "focus", "set_text"};
                const Rect text_rect = question_text_rect(question);
                libliui_agency_node_desc text_node{};
                text_node.struct_size =
                    static_cast<std::uint32_t>(sizeof(text_node));
                text_node.id = "jing.question.text";
                text_node.parent = "jing.question";
                text_node.role = "text_field";
                text_node.name = "其他回答";
                text_node.description = "输入选项之外的补充回答";
                const std::string_view answer_text =
                    question_edit_ ? question_edit_->text()
                                   : std::string_view{};
                text_node.value =
                    answer_text.empty() ? "" : answer_text.data();
                text_node.bounds[0] = text_rect.x;
                text_node.bounds[1] = text_rect.y;
                text_node.bounds[2] = text_rect.width;
                text_node.bounds[3] = text_rect.height;
                text_node.flags =
                    LIBLIUI_AGENCY_NODE_HAS_TEXT |
                    LIBLIUI_AGENCY_NODE_EDITABLE |
                    LIBLIUI_AGENCY_NODE_FOCUSABLE;
                text_node.caret =
                    question_edit_ ? question_edit_->cursor() : 0;
                text_node.actions = question_text_actions;
                text_node.action_count = 2;
                set_dynamic_node(text_node);
                const Rect submit = question_submit_rect(question);
                libliui_agency_node_desc submit_button{};
                submit_button.struct_size =
                    static_cast<std::uint32_t>(sizeof(submit_button));
                submit_button.id = "jing.question.submit";
                submit_button.parent = "jing.question";
                submit_button.role = "button";
                submit_button.name = "使用此回答";
                submit_button.bounds[0] = submit.x;
                submit_button.bounds[1] = submit.y;
                submit_button.bounds[2] = submit.width;
                submit_button.bounds[3] = submit.height;
                submit_button.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE;
                submit_button.actions = invoke_actions;
                submit_button.action_count = 1;
                set_dynamic_node(submit_button);
            }
            const Rect skip = question_skip_rect(question);
            libliui_agency_node_desc skip_button{};
            skip_button.struct_size =
                static_cast<std::uint32_t>(sizeof(skip_button));
            skip_button.id = "jing.question.skip";
            skip_button.parent = "jing.question";
            skip_button.role = "button";
            skip_button.name = "跳过";
            skip_button.description = "跳过这个问题并继续";
            skip_button.bounds[0] = skip.x;
            skip_button.bounds[1] = skip.y;
            skip_button.bounds[2] = skip.width;
            skip_button.bounds[3] = skip.height;
            skip_button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            skip_button.actions = invoke_actions;
            skip_button.action_count = 1;
            set_dynamic_node(skip_button);
        }
        if (goal_) {
            const jing::Goal &goal = *goal_;
            const Rect strip = goal_strip_rect();
            libliui_agency_node_desc goal_node{};
            goal_node.struct_size =
                static_cast<std::uint32_t>(sizeof(goal_node));
            goal_node.id = "jing.goal";
            goal_node.parent = "jing.window";
            goal_node.role = "label";
            goal_node.name = "目标";
            goal_node.description = goal.status.c_str();
            goal_node.value = goal.objective.c_str();
            goal_node.bounds[0] = strip.x;
            goal_node.bounds[1] = strip.y;
            goal_node.bounds[2] = strip.width;
            goal_node.bounds[3] = strip.height;
            goal_node.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
            set_dynamic_node(goal_node);
            const auto add_goal_button =
                [&](const char *id, const Rect &rect,
                    const char *name, const char *description) {
                    libliui_agency_node_desc button{};
                    button.struct_size =
                        static_cast<std::uint32_t>(sizeof(button));
                    button.id = id;
                    button.parent = "jing.goal";
                    button.role = "button";
                    button.name = name;
                    button.description = description;
                    button.bounds[0] = rect.x;
                    button.bounds[1] = rect.y;
                    button.bounds[2] = rect.width;
                    button.bounds[3] = rect.height;
                    button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    button.actions = invoke_actions;
                    button.action_count = 1;
                    set_dynamic_node(button);
                };
            if (goal.status != "completed") {
                add_goal_button(
                    "jing.goal.toggle", goal_toggle_rect(),
                    goal.status == "active" ? "暂停" : "继续",
                    goal.status == "active" ? "暂停目标自动推进"
                                            : "继续目标自动推进");
            }
            add_goal_button("jing.goal.clear", goal_clear_rect(),
                            "清除", "清除当前目标");
        }

        const Rect sidebar_view = sidebar_session_viewport();
        if (!search_active()) {
            libliui_agency_node_desc sessions_node{};
            sessions_node.struct_size =
                static_cast<std::uint32_t>(sizeof(sessions_node));
            sessions_node.id = "jing.sessions";
            sessions_node.parent = "jing.window";
            sessions_node.role = "group";
            sessions_node.name = "会话";
            sessions_node.description = "会话列表";
            sessions_node.bounds[0] = sidebar_view.x;
            sessions_node.bounds[1] = sidebar_view.y;
            sessions_node.bounds[2] = sidebar_view.width;
            sessions_node.bounds[3] = sidebar_view.height;
            set_dynamic_node(sessions_node);
            const auto &items =
                cached_sidebar_session_items(sessions_snapshot);
            float item_y = sidebar_view.y - sidebar_scroll_;
            for (const SidebarSessionItem &item : items) {
                if (item.header) {
                    item_y += item.height;
                    continue;
                }
                if (item.session_index < session_summaries.size()) {
                    const jing::SessionSummary &summary =
                        session_summaries[item.session_index];
                    const std::string node_id =
                        "jing.session." + summary.id;
                    const std::string title =
                        summary.title.empty() ? "新对话"
                                              : summary.title;
                    std::string description =
                        summary.archived ? "已归档会话" : "会话";
                    if (!summary.parent_id.empty()) {
                        description += " · 分支";
                    }
                    if (session_is_running_background(summary.id)) {
                        description += " · 后台运行";
                    }
                    description += " · " +
                                   std::to_string(summary.entry_count) +
                                   " 条";
                    const std::string value = summary.id;
                    libliui_agency_node_desc session_node{};
                    session_node.struct_size =
                        static_cast<std::uint32_t>(
                            sizeof(session_node));
                    session_node.id = node_id.c_str();
                    session_node.parent = "jing.sessions";
                    session_node.role = "button";
                    session_node.name = title.c_str();
                    session_node.description = description.c_str();
                    session_node.value = value.c_str();
                    session_node.bounds[0] = sidebar_view.x;
                    session_node.bounds[1] = item_y;
                    session_node.bounds[2] = sidebar_view.width;
                    session_node.bounds[3] = item.height;
                    session_node.flags =
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                        (session_store &&
                                 summary.id == session_store->current_id()
                             ? LIBLIUI_AGENCY_NODE_SELECTED
                             : 0u);
                    session_node.actions = invoke_actions;
                    session_node.action_count = 1;
                    set_dynamic_node(session_node);
                }
                item_y += item.height;
            }
        } else {
            libliui_agency_node_desc results_node{};
            results_node.struct_size =
                static_cast<std::uint32_t>(sizeof(results_node));
            results_node.id = "jing.search_results";
            results_node.parent = "jing.window";
            results_node.role = "group";
            results_node.name = "搜索结果";
            const std::string results_description =
                std::to_string(search_hits_.size()) + " 条";
            results_node.description = results_description.c_str();
            results_node.bounds[0] = sidebar_view.x;
            results_node.bounds[1] = sidebar_view.y;
            results_node.bounds[2] = sidebar_view.width;
            results_node.bounds[3] = sidebar_view.height;
            set_dynamic_node(results_node);
            for (std::size_t index = 0;
                 index < search_hits_.size(); ++index) {
                const jing::SessionSearchHit &hit = search_hits_[index];
                const std::string node_id =
                    "jing.search_result." + hit.session_id + "." +
                    std::to_string(hit.seq);
                const std::string event_title =
                    hit.title.empty()
                        ? (hit.channel == "system" ? "控制流" : "聊天")
                        : hit.title;
                const std::string title =
                    session_title_for(hit.session_id) + " · " +
                    event_title;
                const std::string description =
                    std::string(hit.channel == "system" ? "控制流"
                                                         : "聊天") +
                    " · 事件 " +
                    std::to_string(hit.seq);
                libliui_agency_node_desc hit_node{};
                hit_node.struct_size =
                    static_cast<std::uint32_t>(sizeof(hit_node));
                hit_node.id = node_id.c_str();
                hit_node.parent = "jing.search_results";
                hit_node.role = "button";
                hit_node.name = title.c_str();
                hit_node.description = description.c_str();
                hit_node.value = hit.snippet.c_str();
                hit_node.bounds[0] = sidebar_view.x;
                hit_node.bounds[1] =
                    sidebar_view.y - sidebar_scroll_ +
                    static_cast<float>(index) * search_result_height;
                hit_node.bounds[2] = sidebar_view.width;
                hit_node.bounds[3] = search_result_height;
                hit_node.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (session_store &&
                             hit.session_id ==
                                 session_store->current_id()
                         ? LIBLIUI_AGENCY_NODE_SELECTED
                         : 0u);
                hit_node.actions = invoke_actions;
                hit_node.action_count = 1;
                set_dynamic_node(hit_node);
            }
        }

        if (!background_turns_.empty()) {
            const Rect strip = background_tasks_strip_rect();
            libliui_agency_node_desc group{};
            group.struct_size =
                static_cast<std::uint32_t>(sizeof(group));
            group.id = "jing.background";
            group.parent = "jing.window";
            group.role = "group";
            group.name = "后台任务";
            const std::string group_desc =
                std::to_string(background_turns_.size()) +
                " 个后台会话正在运行";
            group.description = group_desc.c_str();
            group.bounds[0] = strip.x;
            group.bounds[1] = strip.y;
            group.bounds[2] = strip.width;
            group.bounds[3] = strip.height;
            set_dynamic_node(group);
            const std::size_t rows = background_task_row_count();
            for (std::size_t index = 0; index < rows; ++index) {
                const BackgroundTurn &turn = *background_turns_[index];
                const std::string title =
                    turn.title.empty()
                        ? session_title_for(turn.session_id)
                        : turn.title;
                const std::string node_id =
                    "jing.background." + turn.session_id;
                std::string description = "后台运行 · " + turn.activity;
                const Rect row = background_task_row_rect(index);
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.background";
                item.role = "button";
                item.name = title.c_str();
                item.description = description.c_str();
                item.value = turn.session_id.c_str();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
        }
        if (session_context_menu_open_) {
            libliui_agency_node_desc menu{};
            menu.struct_size =
                static_cast<std::uint32_t>(sizeof(menu));
            menu.id = "jing.session_menu";
            menu.parent = "jing.window";
            menu.role = "menu";
            menu.name = "会话操作";
            menu.description = session_context_menu_archived_
                                   ? "已归档会话：取消归档或删除"
                                   : "会话：归档";
            menu.value = session_context_menu_id_.c_str();
            const Rect bounds = session_context_menu_rect();
            menu.bounds[0] = bounds.x;
            menu.bounds[1] = bounds.y;
            menu.bounds[2] = bounds.width;
            menu.bounds[3] = bounds.height;
            set_dynamic_node(menu);
            for (int index = 0;
                 index < session_context_menu_count(); ++index) {
                const std::string label =
                    session_context_menu_label(index);
                const std::string node_id =
                    index == 0
                        ? std::string("jing.session_menu.toggle")
                        : (index == 1
                               ? std::string("jing.session_menu.rename")
                               : std::string("jing.session_menu.delete"));
                const Rect row =
                    session_context_menu_item_rect(index);
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.session_menu";
                item.role = "menu_item";
                item.name = label.c_str();
                item.description =
                    index == 0
                        ? "归档或取消归档这个会话"
                        : (index == 1
                               ? "重命名这个会话"
                               : "删除已归档会话树（需确认）");
                item.value = label.c_str();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
        }
        if (delete_session_pending_) {
            const Rect dialog = delete_session_dialog_rect();
            libliui_agency_node_desc confirm_dialog{};
            confirm_dialog.struct_size =
                static_cast<std::uint32_t>(sizeof(confirm_dialog));
            confirm_dialog.id = "jing.session_delete_confirm";
            confirm_dialog.parent = "jing.window";
            confirm_dialog.role = "dialog";
            confirm_dialog.name = "删除已归档会话";
            confirm_dialog.description =
                delete_session_pending_->tree_count > 1
                    ? "确认删除该会话及其分支（备份存档保留）"
                    : "确认删除该会话（备份存档保留）";
            confirm_dialog.value =
                delete_session_pending_->title.c_str();
            confirm_dialog.bounds[0] = dialog.x;
            confirm_dialog.bounds[1] = dialog.y;
            confirm_dialog.bounds[2] = dialog.width;
            confirm_dialog.bounds[3] = dialog.height;
            set_dynamic_node(confirm_dialog);
            const auto add_dialog_button =
                [&](const char *id, const Rect &rect, const char *name) {
                    libliui_agency_node_desc button{};
                    button.struct_size =
                        static_cast<std::uint32_t>(sizeof(button));
                    button.id = id;
                    button.parent = "jing.session_delete_confirm";
                    button.role = "button";
                    button.name = name;
                    button.bounds[0] = rect.x;
                    button.bounds[1] = rect.y;
                    button.bounds[2] = rect.width;
                    button.bounds[3] = rect.height;
                    button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    button.actions = invoke_actions;
                    button.action_count = 1;
                    set_dynamic_node(button);
                };
            add_dialog_button(
                "jing.session_delete_confirm.ok",
                delete_session_confirm_ok_rect(), "删除");
            add_dialog_button(
                "jing.session_delete_confirm.cancel",
                delete_session_confirm_cancel_rect(), "取消");
        }

        if (permission_menu_open_ && !account_panel_open_) {
            libliui_agency_node_desc menu{};
            menu.struct_size =
                static_cast<std::uint32_t>(sizeof(menu));
            menu.id = "jing.permission_menu";
            menu.parent = "jing.window";
            menu.role = "menu";
            menu.name = "权限";
            menu.description = "选择文件与 shell 权限模式";
            const Rect bounds = permission_menu_rect();
            menu.bounds[0] = bounds.x;
            menu.bounds[1] = bounds.y;
            menu.bounds[2] = bounds.width;
            menu.bounds[3] = bounds.height;
            set_dynamic_node(menu);
            for (std::size_t index = 0;
                 index < kPermissionKeys.size(); ++index) {
                const std::string node_id =
                    "jing.permission." +
                    std::string(kPermissionKeys[index]);
                const Rect row = permission_menu_row_rect(
                    static_cast<int>(index));
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.permission_menu";
                item.role = "menu_item";
                item.name = kPermissionLabels[index].data();
                item.description = "选择权限模式";
                item.value = kPermissionKeys[index].data();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (kPermissionKeys[index] ==
                             jing::permission_mode_key(
                                 current_permission)
                         ? LIBLIUI_AGENCY_NODE_SELECTED
                         : 0u);
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
        }

        if (model_menu_open_ && !account_panel_open_ &&
            !permission_menu_open_) {
            libliui_agency_node_desc menu{};
            menu.struct_size =
                static_cast<std::uint32_t>(sizeof(menu));
            menu.id = "jing.model_menu";
            menu.parent = "jing.window";
            menu.role = "menu";
            menu.name = "模型";
            menu.description = "选择模型与思考强度";
            const std::vector<std::string> models = available_models();
            const Rect bounds = model_menu_rect(models.size());
            menu.bounds[0] = bounds.x;
            menu.bounds[1] = bounds.y;
            menu.bounds[2] = bounds.width;
            menu.bounds[3] = bounds.height;
            set_dynamic_node(menu);
            for (std::size_t index = 0;
                 index < models.size(); ++index) {
                const std::string node_id =
                    "jing.model_option." + models[index];
                const Rect row = model_menu_model_row_rect(
                    static_cast<int>(index), models.size());
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.model_menu";
                item.role = "menu_item";
                item.name = models[index].c_str();
                const std::string desc =
                    "选择模型" +
                    (model_supports_image_hint(models[index])
                         ? std::string("（支持原生视觉输入）")
                         : std::string("（纯文本输入）"));
                item.description = desc.c_str();
                item.value = models[index].c_str();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (current_model == models[index]
                         ? LIBLIUI_AGENCY_NODE_SELECTED
                         : 0u);
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
            for (std::size_t index = 0;
                 index < kReasoningEfforts.size(); ++index) {
                const std::string node_id =
                    "jing.effort_option." + std::string(
                        kReasoningEfforts[index]);
                const Rect row = model_menu_effort_row_rect(
                    static_cast<int>(index), models.size());
                const std::string label =
                    std::string(kReasoningLabels[index]) + " (" +
                    std::string(kReasoningEfforts[index]) + ")";
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.model_menu";
                item.role = "menu_item";
                item.name = label.c_str();
                item.description = "选择思考强度";
                item.value = kReasoningEfforts[index].data();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (current_effort == kReasoningEfforts[index]
                         ? LIBLIUI_AGENCY_NODE_SELECTED
                         : 0u);
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
        }

        if (account_panel_open_) {
            static const char *close_actions[] = {"close"};
            libliui_agency_node_desc panel{};
            panel.struct_size =
                static_cast<std::uint32_t>(sizeof(panel));
            panel.id = "jing.settings_panel";
            panel.parent = "jing.window";
            panel.role = "dialog";
            panel.name = "设置";
            panel.description = "景的设置面板";
            const Rect bounds = account_panel_rect();
            panel.bounds[0] = bounds.x;
            panel.bounds[1] = bounds.y;
            panel.bounds[2] = bounds.width;
            panel.bounds[3] = bounds.height;
            panel.actions = close_actions;
            panel.action_count = 1;
            set_dynamic_node(panel);
            const std::string_view active_tab_key =
                settings_tab_key(settings_tab_);
            for (std::size_t index = 0;
                 index < kSettingsTabKeys.size(); ++index) {
                const std::string node_id =
                    "jing.settings.tab." +
                    std::string(kSettingsTabKeys[index]);
                const Rect tab = settings_tab_rect(
                    static_cast<int>(index));
                const bool active =
                    kSettingsTabKeys[index] == active_tab_key;
                libliui_agency_node_desc tab_node{};
                tab_node.struct_size =
                    static_cast<std::uint32_t>(sizeof(tab_node));
                tab_node.id = node_id.c_str();
                tab_node.parent = "jing.settings_panel";
                tab_node.role = "tab";
                tab_node.name = kSettingsTabLabels[index].data();
                tab_node.description = "设置页签";
                const Rect tab_bounds = tab;
                tab_node.bounds[0] = tab_bounds.x;
                tab_node.bounds[1] = tab_bounds.y;
                tab_node.bounds[2] = tab_bounds.width;
                tab_node.bounds[3] = tab_bounds.height;
                tab_node.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (active ? LIBLIUI_AGENCY_NODE_SELECTED : 0u);
                tab_node.actions = invoke_actions;
                tab_node.action_count = 1;
                set_dynamic_node(tab_node);
            }

            const auto settings_label_rect =
                [&](float top, float height = 24.0f) {
                    const Rect area = account_panel_rect();
                    return Rect{area.x + 24.0f, area.y + top,
                                area.width - 48.0f, height};
                };
            const auto add_settings_node =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view role, std::string_view name,
                    std::string_view description,
                    std::string_view value, std::uint32_t flags,
                    bool disabled, const char *const *actions,
                    std::uint32_t action_count) {
                    const std::string name_text(name);
                    const std::string description_text(description);
                    const std::string value_text(value);
                    libliui_agency_node_desc node{};
                    node.struct_size =
                        static_cast<std::uint32_t>(sizeof(node));
                    node.id = id.c_str();
                    node.parent = "jing.settings_panel";
                    node.role = role.data();
                    node.name = name_text.c_str();
                    node.description = description_text.c_str();
                    node.value = value_text.c_str();
                    node.bounds[0] = bounds.x;
                    node.bounds[1] = bounds.y;
                    node.bounds[2] = bounds.width;
                    node.bounds[3] = bounds.height;
                    node.flags = flags |
                                 (disabled
                                      ? LIBLIUI_AGENCY_NODE_DISABLED
                                      : 0u);
                    node.actions = actions;
                    node.action_count = action_count;
                    set_dynamic_node(node);
                };
            const auto add_settings_label =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view name,
                    std::string_view description,
                    std::string_view value) {
                    add_settings_node(id, bounds, "label", name,
                                      description, value, 0u, false,
                                      nullptr, 0);
                };
            const auto add_settings_button =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view name,
                    std::string_view description,
                    std::string_view value, bool disabled) {
                    add_settings_node(
                        id, bounds, "button", name, description, value,
                        LIBLIUI_AGENCY_NODE_FOCUSABLE, disabled,
                        invoke_actions, 1);
                };
            const auto add_settings_switch =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view name,
                    std::string_view description,
                    std::string_view value, bool checked,
                    bool disabled) {
                    add_settings_node(
                        id, bounds, "switch", name, description, value,
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                            (checked ? LIBLIUI_AGENCY_NODE_CHECKED : 0u),
                        disabled, invoke_actions, 1);
                };
            const auto add_settings_checkbox =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view name,
                    std::string_view description,
                    std::string_view value, bool checked,
                    bool disabled) {
                    add_settings_node(
                        id, bounds, "checkbox", name, description, value,
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                            (checked ? LIBLIUI_AGENCY_NODE_CHECKED : 0u),
                        disabled, invoke_actions, 1);
                };

            const auto settings_column_rect =
                [&](float x, float top, float width,
                    float height = 20.0f) {
                    const Rect area = account_panel_rect();
                    return Rect{area.x + x, area.y + top, width, height};
                };

            switch (settings_tab_) {
            case SettingsTab::account: {
                const bool logged_in =
                    account && account->logged_in();
                std::string account_status =
                    logged_in ? "已连接" : "尚未连接";
                if (logged_in) {
                    const std::string name = account->name();
                    const std::string contact = account->contact();
                    if (!name.empty()) {
                        account_status += " · " + name;
                    }
                    if (!contact.empty()) {
                        account_status += " · " + contact;
                    }
                }
                const std::string world_auth_mode = session_store
                    ? session_store->app_setting("deepseek_auth_mode").value_or("auto")
                    : std::string("auto");
                account_status += " · 认证方式：" + auth_mode_label_for(world_auth_mode);
                if (account_busy_.load()) {
                    account_status = "正在处理 DeepSeek 账号…";
                }
                add_settings_label(
                    "jing.settings.account.status",
                    settings_label_rect(128.0f),
                    "DeepSeek 账号", "账号连接状态",
                    account_status);
                std::string account_error;
                {
                    std::lock_guard lock(account_state_mutex_);
                    account_error = account_error_;
                }
                if (account_error.empty() && account) {
                    account_error = account->auth_invalid_reason();
                }
                if (!account_error.empty()) {
                    add_settings_label(
                        "jing.settings.account.error",
                        settings_label_rect(188.0f),
                        "账号错误", "最近的账号错误",
                        account_error);
                }
                add_settings_button(
                    "jing.settings.account.action",
                    account_action_rect(),
                    logged_in ? "退出登录" : "连接 DeepSeek 账号",
                    "切换 DeepSeek 账号登录状态", {},
                    account_busy_.load());
                add_settings_button(
                    "jing.settings.auth_mode.auto", auth_mode_button_rect(0),
                    "认证方式：自动（账号优先，无账号回退 Key）",
                    "选择模型请求使用自动认证方式",
                    world_auth_mode == "auto" ? "当前" : "", false);
                add_settings_button(
                    "jing.settings.auth_mode.account", auth_mode_button_rect(1),
                    "认证方式：仅 DeepSeek 账号", "强制仅使用 DeepSeek 登录账号凭据",
                    world_auth_mode == "account" ? "当前" : "", false);
                add_settings_button(
                    "jing.settings.auth_mode.key", auth_mode_button_rect(2),
                    "认证方式：仅 API Key", "强制仅使用 DeepSeek API Key",
                    world_auth_mode == "api_key" ? "当前" : "", false);
                const bool world_wc = session_store &&
                    session_store->app_setting("web_chat_mode").value_or("off") == "on";
                add_settings_button(
                    "jing.settings.web_chat", web_chat_button_rect(),
                    world_wc ? "联网问答：已开启" : "联网问答：已关闭",
                    "切换免费服务端联网问答模式（仅 deepseek-flash 支持）",
                    world_wc ? "当前" : "", false);
                break;
            }
            case SettingsTab::workspace: {
                const std::string workspace =
                    agent
                        ? agent->workspace_root().string()
                        : (session_store
                               ? session_store
                                     ->app_setting("workspace_root")
                                     .value_or(
                                         default_workspace_root())
                               : default_workspace_root());
                add_settings_label(
                    "jing.settings.workspace.path",
                    settings_label_rect(128.0f),
                    "默认工作区", "当前 Agent 工作区路径",
                    workspace);
                add_settings_button(
                    "jing.settings.workspace.pick",
                    workspace_pick_rect(), "选择工作区目录",
                    "打开系统目录选择器", {},
                    path_picker_busy_.load());
                break;
            }
            case SettingsTab::hosts: {
                const auto hosts = configured_hosts();
                const bool enabled = remote_connections_enabled();
                std::string current =
                    active_host_name_.empty()
                        ? std::string("本机")
                        : active_host_name_;
                if (remote_session_) {
                    if (!remote_local_daemon_) {
                        current += " · 远程会话";
                    }
                } else if (agent) {
                    const auto &host = agent->exec_host();
                    if (!host.hostname.empty()) {
                        current += " · " + host.hostname;
                    }
                }
                add_settings_label(
                    "jing.settings.hosts.current",
                    settings_column_rect(24.0f, 134.0f, 560.0f),
                    "执行主机", "当前 shell 与文件工具的执行主机",
                    current);
                add_settings_switch(
                    "jing.settings.hosts.remote_toggle",
                    host_toggle_rect(), "允许远程连接",
                    "打开后才建立 ssh 转发与远程会话窗口",
                    enabled ? "开" : "关", enabled, remote_session_);
                {
                    const std::string input_text(host_input_text());
                    libliui_agency_node_desc input_node{};
                    input_node.struct_size =
                        static_cast<std::uint32_t>(sizeof(input_node));
                    input_node.id = "jing.settings.hosts.input";
                    input_node.parent = "jing.settings_panel";
                    input_node.role = "text_field";
                    input_node.name = "远程连接目标";
                    input_node.description = "目标 IP 或 user@host";
                    input_node.value = input_text.c_str();
                    const Rect input_bounds = host_input_rect();
                    input_node.bounds[0] = input_bounds.x;
                    input_node.bounds[1] = input_bounds.y;
                    input_node.bounds[2] = input_bounds.width;
                    input_node.bounds[3] = input_bounds.height;
                    input_node.flags =
                        LIBLIUI_AGENCY_NODE_HAS_TEXT |
                        LIBLIUI_AGENCY_NODE_EDITABLE |
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                        (host_input_focused_
                             ? LIBLIUI_AGENCY_NODE_FOCUSED
                             : 0u) |
                        ((!enabled || remote_session_)
                             ? LIBLIUI_AGENCY_NODE_DISABLED
                             : 0u);
                    static const char *host_input_actions[] = {
                        "focus", "set_text"};
                    input_node.actions = host_input_actions;
                    input_node.action_count = 2;
                    input_node.caret =
                        host_edit_ ? host_edit_->cursor() : 0;
                    input_node.anchor =
                        host_edit_ ? host_edit_->anchor() : 0;
                    set_dynamic_node(input_node);
                }
                add_settings_button(
                    "jing.settings.hosts.add", host_add_rect(),
                    "添加主机", "探测目标并加入主机列表", {},
                    host_probe_busy_.load() || !enabled ||
                        remote_session_);
                add_settings_label(
                    "jing.settings.hosts.note",
                    settings_column_rect(24.0f, 262.0f, 560.0f),
                    "远程连接提示", "新建远程连接提示",
                    host_probe_note_);
                const std::size_t visible =
                    std::min<std::size_t>(hosts.size() + 1, 4);
                for (std::size_t index = 0; index < visible;
                     ++index) {
                    const std::string id =
                        "jing.settings.hosts.item." +
                        std::to_string(index);
                    const std::string label =
                        index == 0 ? std::string("本机")
                                   : hosts[index - 1].name;
                    const bool selected =
                        index == 0
                            ? active_host_name_.empty()
                            : hosts[index - 1].name ==
                                  active_host_name_;
                    const std::string value =
                        index == 0
                            ? std::string("本机")
                            : (!hosts[index - 1].ssh.empty()
                                   ? hosts[index - 1].ssh
                                   : hosts[index - 1].socket);
                    add_settings_node(
                        id,
                        host_row_rect(static_cast<int>(index)),
                        "button", label,
                        selected ? "当前窗口的主机"
                                 : "在新窗口打开该主机",
                        value,
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                            (selected ? LIBLIUI_AGENCY_NODE_SELECTED
                                      : 0u),
                        false, invoke_actions, 1);
                    if (index > 0 && !remote_session_) {
                        const bool pending =
                            host_delete_pending_ ==
                            hosts[index - 1].name;
                        add_settings_button(
                            "jing.settings.hosts.delete." +
                                std::to_string(index - 1),
                            host_delete_rect(
                                static_cast<int>(index)),
                            pending ? "确认删除" : "删除",
                            "删除该主机（需二次确认）",
                            hosts[index - 1].name, false);
                    }
                }
                add_settings_label(
                    "jing.settings.hosts.hint",
                    settings_column_rect(24.0f, 458.0f, 560.0f),
                    "主机说明", "主机切换说明",
                    enabled
                        ? "本机始终本机；点击远程主机在独立窗口打开远程会话。"
                        : "允许远程连接已关闭：只使用本机；打开开关后可连接远程主机。");
                break;
            }
            case SettingsTab::backup: {
                const std::string backup_source =
                    session_store
                        ? session_store
                              ->app_setting("backup_source")
                              .value_or(default_workspace_root())
                        : default_workspace_root();
                const std::string git_backup =
                    session_store
                        ? session_store
                              ->app_setting("git_backup_path")
                              .value_or(std::string{})
                        : std::string{};
                const bool helper_available =
                    static_cast<bool>(resolve_backup_helper());
                const std::string source = backup_source_path();
                const bool is_subvolume =
                    !source.empty() &&
                    jing::is_btrfs_subvolume_root(source);
                const auto snapshots = snapshot_names();
                add_settings_label(
                    "jing.settings.backup.source",
                    settings_column_rect(24.0f, 130.0f, 280.0f),
                    "默认备份范围", "当前备份源路径",
                    backup_source);
                add_settings_label(
                    "jing.settings.backup.git_path",
                    settings_column_rect(24.0f, 148.0f, 280.0f),
                    "Git 备份目录", "当前 Git 备份目录",
                    git_backup.empty() ? "未设置" : git_backup);
                add_settings_button(
                    "jing.settings.backup.pick",
                    backup_git_pick_rect(), "选择 Git 备份目录",
                    "打开系统目录选择器", {},
                    path_picker_busy_.load());
                add_settings_button(
                    "jing.settings.backup.run",
                    backup_git_run_rect(), "立即 Git 备份",
                    "创建一次 Git 备份", {},
                    git_backup_busy_.load() || git_backup.empty() ||
                        busy_);
                add_settings_switch(
                    "jing.settings.backup.auto",
                    backup_git_auto_rect(),
                    "自动 Git 备份", "自动 Git 备份开关",
                    git_backup_enabled() ? "开" : "关",
                    git_backup_enabled(),
                    git_backup_busy_.load());
                add_settings_switch(
                    "jing.settings.backup.history",
                    backup_git_history_rect(),
                    "Git 历史轮换", "Git 历史自动归档开关",
                    git_history_retention_enabled() ? "开" : "关",
                    git_history_retention_enabled(),
                    git_backup.empty() ||
                        git_backup_busy_.load() || busy_);
                std::string backup_note = backup_note_;
                if (backup_note.empty() && session_store) {
                    const auto latest =
                        session_store->latest_backup("git");
                    if (latest) {
                        backup_note =
                            "最近 Git 备份 · " +
                            latest->ref.substr(
                                0, std::min<std::size_t>(
                                       latest->ref.size(), 12)) +
                            " · " +
                            entry_time_label(latest->created_at);
                    }
                }
                if (backup_note.empty()) {
                    backup_note =
                        "Git 备份目录应与工作区分离。";
                }
                add_settings_label(
                    "jing.settings.backup.note",
                    settings_column_rect(24.0f, 244.0f, 280.0f),
                    "Git 备份状态", "最近 Git 备份或提示",
                    backup_note);
                add_settings_label(
                    "jing.settings.backup.history_note",
                    settings_column_rect(24.0f, 262.0f, 280.0f),
                    "历史轮换状态", "Git 历史轮换说明",
                    git_history_retention_enabled()
                        ? "Git 历史按阈值轮换归档；仅自动/检查点历史可被清理，手动/Agent/恢复前保留。"
                        : "Git 历史轮换关闭：不会自动归档或清理历史。");
                add_settings_switch(
                    "jing.settings.backup.helper_cache",
                    backup_helper_cache_rect(),
                    "备份授权缓存", "btrfs 授权缓存开关",
                    helper_auth_cache_enabled() ? "开" : "关",
                    helper_auth_cache_enabled(),
                    !helper_available || snapshot_busy_.load() ||
                        busy_);
                std::string helper_note = helper_auth_note_;
                if (helper_note.empty()) {
                    helper_note =
                        helper_auth_cache_enabled()
                            ? "授权缓存开启：下次 btrfs 授权后 30 分钟内免重复授权。"
                            : "未开启授权缓存：btrfs 操作每次经 Polkit 授权。";
                }
                add_settings_label(
                    "jing.settings.backup.helper_note",
                    settings_column_rect(320.0f, 244.0f, 296.0f),
                    "授权缓存状态", "btrfs helper 授权提示",
                    helper_note);
                add_settings_label(
                    "jing.settings.snapshots.source",
                    settings_column_rect(320.0f, 130.0f, 296.0f),
                    "快照源", "当前 btrfs 快照源路径",
                    source);
                add_settings_label(
                    "jing.settings.snapshots.status",
                    settings_column_rect(320.0f, 148.0f, 296.0f),
                    "快照源状态", "当前工作区是否 btrfs 子卷",
                    is_subvolume
                        ? "btrfs 子卷已就绪"
                        : "工作区不是 btrfs 子卷，需要先初始化");
                add_settings_button(
                    "jing.settings.snapshots.initialize",
                    backup_snapshot_init_rect(),
                    "初始化工作区子卷",
                    "将工作区初始化为 btrfs 子卷", {},
                    is_subvolume || snapshot_busy_.load() || busy_ ||
                        !helper_available);
                add_settings_button(
                    "jing.settings.snapshots.create",
                    backup_snapshot_create_rect(),
                    "创建 btrfs 快照", "创建一次 btrfs 快照", {},
                    !is_subvolume || snapshot_busy_.load() || busy_ ||
                        !helper_available);
                add_settings_switch(
                    "jing.settings.snapshots.auto",
                    backup_snapshot_auto_rect(), "自动快照",
                    "自动 btrfs 快照开关",
                    btrfs_snapshot_enabled() ? "开" : "关",
                    btrfs_snapshot_enabled(),
                    !is_subvolume || snapshot_busy_.load() || busy_ ||
                        !helper_available);
                std::string note = snapshot_note_;
                if (note.empty() && !helper_available) {
                    const auto helper = resolve_backup_helper();
                    note = helper ? std::string{}
                                  : helper.error();
                }
                if (!note.empty()) {
                    add_settings_label(
                        "jing.settings.snapshots.note",
                        settings_column_rect(320.0f, 262.0f, 296.0f),
                        "快照状态", "最近快照操作提示", note);
                }
                add_settings_label(
                    "jing.settings.snapshots.count",
                    settings_column_rect(320.0f, 288.0f, 296.0f),
                    "快照列表", "当前快照数量",
                    std::to_string(snapshots.size()));
                const std::size_t visible =
                    std::min<std::size_t>(snapshots.size(), 3);
                for (std::size_t index = 0; index < visible; ++index) {
                    const std::string item_name =
                        "jing.settings.snapshots.item." +
                        std::to_string(index);
                    const Rect row = snapshot_row_rect(
                        static_cast<int>(index));
                    add_settings_label(
                        item_name, row, "快照",
                        "btrfs 快照名称", snapshots[index]);
                    const bool pending =
                        snapshot_delete_pending_ == snapshots[index];
                    add_settings_button(
                        "jing.settings.snapshots.delete." +
                            std::to_string(index),
                        snapshot_delete_rect(
                            static_cast<int>(index)),
                        pending ? "确认删除" : "删除",
                        "删除该 btrfs 快照（需二次确认）",
                        snapshots[index],
                        snapshot_busy_.load() || busy_ ||
                            !helper_available);
                }
                const std::string state_root =
                    session_store ? session_store->root().string()
                                  : std::string{};
                const std::string destination = state_backup_path();
                add_settings_label(
                    "jing.settings.state.root",
                    settings_column_rect(24.0f, 314.0f, 280.0f),
                    "状态数据目录", "当前状态数据库目录",
                    state_root);
                add_settings_label(
                    "jing.settings.state.destination",
                    settings_column_rect(24.0f, 332.0f, 280.0f),
                    "状态备份目录", "当前状态备份目标",
                    destination.empty() ? "未设置" : destination);
                add_settings_button(
                    "jing.settings.state.pick",
                    backup_state_pick_rect(), "选择状态备份目录",
                    "打开系统目录选择器", {},
                    path_picker_busy_.load() ||
                        state_backup_busy_.load() ||
                        recovery_busy_.load());
                add_settings_button(
                    "jing.settings.state.run",
                    backup_state_run_rect(), "立即备份景状态",
                    "创建一次状态备份", {},
                    state_backup_busy_.load() || busy_ ||
                        destination.empty() || git_backup_busy_.load() ||
                        snapshot_busy_.load() ||
                        recovery_busy_.load() ||
                        path_picker_busy_.load());
                add_settings_switch(
                    "jing.settings.state.retention",
                    backup_state_retention_rect(), "状态自动保留",
                    "状态备份自动保留开关",
                    state_retention_enabled() ? "开" : "关",
                    state_retention_enabled(),
                    state_backup_busy_.load() || busy_ ||
                        path_picker_busy_.load());
                std::string state_note = state_backup_note_;
                if (state_note.empty() && session_store) {
                    const auto latest =
                        session_store->latest_backup("state");
                    if (latest) {
                        state_note = "最近状态备份: " +
                               std::filesystem::path(
                                   latest->target)
                                   .filename()
                                   .string() +
                               " · " +
                               entry_time_label(latest->created_at);
                    }
                }
                if (state_note.empty()) {
                    state_note = "状态备份需在停止景后离线恢复。";
                }
                add_settings_label(
                    "jing.settings.state.note",
                    settings_column_rect(24.0f, 432.0f, 280.0f),
                    "状态备份提示", "最近状态备份或提示",
                    state_note);
                break;
            }
            case SettingsTab::recovery: {
                if (!recovery_backup_) {
                    const auto backups = recovery_backups();
                    add_settings_label(
                        "jing.settings.recovery.hint",
                        settings_label_rect(134.0f),
                        "恢复", "恢复备份选择提示",
                        backups.empty()
                            ? "尚无可用备份记录"
                            : "选择一行查看备份差异");
                    const std::size_t visible =
                        std::min<std::size_t>(backups.size(), 8);
                    for (std::size_t index = 0;
                         index < visible; ++index) {
                        const auto &backup = backups[index];
                        std::string label =
                            (backup.kind == "git"
                                 ? "Git"
                                 : backup.kind == "btrfs"
                                       ? "btrfs"
                                       : backup.kind) +
                            std::string(" · ") +
                            truncate_text(backup.ref, 16) + " · " +
                            entry_time_label(backup.created_at);
                        if (!backup.source.empty()) {
                            label += " · " +
                                     std::filesystem::path(
                                         backup.source)
                                         .filename()
                                         .string();
                        }
                        add_settings_button(
                            "jing.settings.recovery.backup." +
                                std::to_string(index),
                            recovery_backup_row_rect(
                                static_cast<int>(index)),
                            truncate_text(label, 92),
                            "打开该备份的恢复差异", backup.ref, false);
                    }
                } else {
                    const auto &backup = *recovery_backup_;
                    std::string header =
                        "恢复 · " +
                        (backup.kind == "git" ? "Git" : backup.kind) +
                        " " + truncate_text(backup.ref, 20);
                    add_settings_label(
                        "jing.settings.recovery.header",
                        settings_label_rect(128.0f),
                        "恢复备份", "当前恢复比较的备份",
                        header);
                    std::string note = recovery_note_;
                    if (note.empty()) {
                        note = "恢复目标: " + backup_source_path() +
                               "；恢复前自动创建安全备份";
                    }
                    add_settings_label(
                        "jing.settings.recovery.note",
                        settings_label_rect(158.0f),
                        "恢复提示", "当前恢复操作提示", note);
                    constexpr std::size_t visible_files = 7;
                    for (std::size_t row_index = 0;
                         row_index < visible_files; ++row_index) {
                        const std::size_t file_index =
                            recovery_scroll_ + row_index;
                        if (file_index >= recovery_files_.size()) {
                            break;
                        }
                        const jing::RecoveryFile &file =
                            recovery_files_[file_index];
                        std::string label = file.path;
                        if (!file.exists_in_workspace) {
                            label += "（当前缺失）";
                        }
                        add_settings_checkbox(
                            "jing.settings.recovery.file." +
                                std::to_string(file_index),
                            recovery_file_row_rect(
                                static_cast<int>(row_index)),
                            label, "恢复文件选择",
                            file.path,
                            file_index < recovery_selected_.size() &&
                                recovery_selected_[file_index] != 0,
                            recovery_busy_.load() || busy_);
                    }
                    std::size_t selected_count = 0;
                    for (const char selected : recovery_selected_) {
                        if (selected != 0) {
                            ++selected_count;
                        }
                    }
                    add_settings_button(
                        "jing.settings.recovery.restore_selected",
                        recovery_restore_selected_rect(),
                        "恢复选中 (" +
                            std::to_string(selected_count) + ")",
                        "恢复选中的文件", {},
                        selected_count == 0 || recovery_busy_.load() ||
                            busy_);
                    add_settings_button(
                        "jing.settings.recovery.restore_all",
                        recovery_restore_all_rect(), "恢复全部",
                        "恢复该备份中的全部文件", {},
                        recovery_files_.empty() ||
                            recovery_busy_.load() || busy_);
                    add_settings_button(
                        "jing.settings.recovery.back",
                        recovery_back_rect(), "返回列表",
                        "返回恢复备份列表", {},
                        recovery_busy_.load());
                    add_settings_button(
                        "jing.settings.recovery.export",
                        recovery_export_rect(), "导出离线包",
                        "选择目录导出恢复离线包", {},
                        recovery_busy_.load() ||
                            path_picker_busy_.load() ||
                            git_backup_busy_.load() ||
                            snapshot_busy_.load());
                }
                break;
            }
            }
            add_settings_button(
                "jing.settings.close", account_close_rect(),
                "关闭", "关闭设置面板", {}, false);
        }

        const Rect chat = conversation_viewport_rect();
        const Rect system = system_rect();
        while (published_entry_count_ < entries.size()) {
            const Entry &entry = entries[published_entry_count_++];
            const std::string id =
                "jing.message." + std::to_string(entry.id);
            libliui_agency_node_desc message{};
            message.struct_size =
                static_cast<std::uint32_t>(sizeof(message));
            message.id = id.c_str();
            message.parent = "jing.window";
            message.role = entry.channel == Entry::Channel::system
                               ? "log"
                               : "label";
            message.name = entry.title.c_str();
            message.description =
                entry.channel == Entry::Channel::system
                    ? "景的系统调用或 shell 输出"
                    : "景的对话消息";
            std::string preview_help;
            const std::string preview =
                world_message_preview(entry, preview_help);
            message.value = preview.c_str();
            if (!preview_help.empty()) {
                message.help_text = preview_help.c_str();
            }
            const Rect bounds =
                entry.channel == Entry::Channel::system ? system : chat;
            message.bounds[0] = bounds.x;
            message.bounds[1] = bounds.y;
            message.bounds[2] = bounds.width;
            message.bounds[3] = bounds.height;
            message.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
            set_node(message);
            published_message_ids_.push_back(id);
        }
        for (const std::string &id : dynamic_world_nodes_) {
            if (!next_dynamic_nodes.contains(id)) {
                (void)libliui_agency_world_remove_node(world_,
                                                       id.c_str());
            }
        }
        dynamic_world_nodes_ = std::move(next_dynamic_nodes);
    }

    void wake_ui() {
        if (application != nullptr) {
            (void)application->post(&App::drain_task, this);
        }
    }

    static void LIBLIUI_CALL drain_task(void *userdata) {
        static_cast<App *>(userdata)->drain_events();
    }

    void drain_events() {
        maybe_start_catalog_refresh();
        if (tray_exit_requested_.exchange(false)) {
            if (busy_ &&
                !tray_exit_confirmation_pending_.exchange(true)) {
                status =
                    "Agent 回合进行中；再次点击托盘菜单的“确认退出”";
                update_tray_menu();
                request_frame();
            } else {
                tray_exit_confirmation_pending_.store(false);
                shutdown();
                if (application != nullptr) {
                    (void)application->stop();
                }
                return;
            }
        }
        if (tray_restore_requested_.exchange(false)) {
            restore_window_from_tray();
        }
        if (tray_toggle_requested_.exchange(false)) {
            if (window_minimized_.load()) {
                restore_window_from_tray();
            } else {
                hide_window_to_tray(false);
            }
        }
        process_agent_window_action();
        sync_desktop_control_state();
        {
            std::optional<RemoteHostProbeOutcome> probe;
            {
                std::lock_guard lock(host_probe_mutex_);
                if (host_probe_outcome_) {
                    probe = std::move(*host_probe_outcome_);
                    host_probe_outcome_.reset();
                }
            }
            if (probe) {
                if (!probe->error.empty()) {
                    host_probe_note_ = probe->error;
                    status = probe->error;
                } else if (session_store && !remote_session_) {
                    auto hosts = configured_hosts();
                    bool replaced = false;
                    for (RemoteHostConfig &host : hosts) {
                        if (host.name == probe->host.name) {
                            host = probe->host;
                            replaced = true;
                            break;
                        }
                    }
                    if (!replaced) {
                        hosts.push_back(probe->host);
                    }
                    (void)session_store->set_app_setting(
                        "remote_hosts", remote_hosts_to_json(hosts));
                    host_probe_note_ = probe->note;
                    status = probe->note;
                    host_delete_pending_.clear();
                    if (host_edit_) {
                        (void)host_edit_->set_text(std::string_view{});
                    }
                    world_dirty_ = true;
                }
                request_frame();
            }
        }
        std::optional<PathPickerResult> picked_directory;
        {
            std::lock_guard lock(path_picker_mutex_);
            if (path_picker_result_) {
                picked_directory = std::move(*path_picker_result_);
                path_picker_result_.reset();
            }
        }
        if (picked_directory) {
            apply_path_picker_result(*picked_directory);
        }
        std::optional<GitBackupOutcome> backup_outcome;
        {
            std::lock_guard lock(git_backup_mutex_);
            if (git_backup_result_) {
                backup_outcome = std::move(*git_backup_result_);
                git_backup_result_.reset();
            }
        }
        if (backup_outcome) {
            apply_git_backup_outcome(*backup_outcome);
        }
        std::optional<SnapshotOutcome> snapshot_outcome;
        {
            std::lock_guard lock(snapshot_mutex_);
            if (snapshot_result_) {
                snapshot_outcome = std::move(*snapshot_result_);
                snapshot_result_.reset();
            }
        }
        if (snapshot_outcome) {
            apply_snapshot_outcome(*snapshot_outcome);
        }
        std::optional<RecoveryOutcome> recovery_outcome;
        {
            std::lock_guard lock(recovery_mutex_);
            if (recovery_result_) {
                recovery_outcome = std::move(*recovery_result_);
                recovery_result_.reset();
            }
        }
        if (recovery_outcome) {
            apply_recovery_outcome(*recovery_outcome);
        }
        std::optional<StateBackupOutcome> state_backup_outcome;
        {
            std::lock_guard lock(state_backup_mutex_);
            if (state_backup_result_) {
                state_backup_outcome =
                    std::move(*state_backup_result_);
                state_backup_result_.reset();
            }
        }
        if (state_backup_outcome) {
            apply_state_backup_outcome(*state_backup_outcome);
        }
        std::deque<QueuedEvent> events;
        {
            std::lock_guard lock(queue_mutex_);
            events.swap(events_);
        }
        if (remote_session_mode()) {
            std::deque<nlohmann::json> remote_events;
            {
                std::lock_guard lock(remote_events_mutex_);
                remote_events.swap(remote_events_);
            }
            const std::string current =
                session_store ? session_store->current_id() : std::string{};
            for (const auto &value : remote_events) {
                if (!value.is_object()) {
                    continue;
                }
                const std::string type = value.value("type", "");
                if (type == rpcmsg::kTypeApprovalRequest) {
                    const std::string remote_command =
                        json_string_field(value, "command");
                    bool auto_allow = false;
                    {
                        std::lock_guard lock(approval_mutex_);
                        auto_allow =
                            turn_allow_all_approvals_ ||
                            trusted_approval_commands_.find(
                                remote_command) !=
                                trusted_approval_commands_.end();
                    }
                    if (auto_allow) {
                        send_remote_command(
                            rpcmsg::encode_approval(true));
                        continue;
                    }
                    auto request = std::make_shared<ApprovalRequestState>();
                    request->session_id = current;
                    request->command = remote_command;
                    {
                        std::lock_guard lock(approval_mutex_);
                        approval_active_ = request;
                    }
                    remote_approval_pending_ = true;
                    QueuedEvent queued;
                    queued.kind = QueuedEvent::Kind::approval;
                    queued.command = request->command;
                    queued.session_id = current;
                    queued.approval_request = request;
                    events.push_back(std::move(queued));
                    continue;
                }
                if (type == rpcmsg::kTypeQuestionRequest) {
                    jing::UserQuestion question;
                    const nlohmann::json payload =
                        value.contains("question") &&
                                value["question"].is_object()
                            ? value["question"]
                            : nlohmann::json::object();
                    question.header =
                        json_string_field(payload, "header");
                    question.question =
                        json_string_field(payload, "question");
                    question.allow_free_text =
                        payload.value("allow_free_text", false);
                    if (payload.contains("options") &&
                        payload["options"].is_array()) {
                        for (const auto &option : payload["options"]) {
                            if (!option.is_object()) {
                                continue;
                            }
                            jing::UserQuestionOption item;
                            item.label =
                                json_string_field(option, "label");
                            item.description =
                                json_string_field(option,
                                                  "description");
                            question.options.push_back(
                                std::move(item));
                        }
                    }
                    auto request =
                        std::make_shared<QuestionRequestState>();
                    request->session_id = current;
                    request->question = question;
                    {
                        std::lock_guard lock(question_mutex_);
                        question_active_ = request;
                    }
                    remote_question_pending_ = true;
                    QueuedEvent queued;
                    queued.kind = QueuedEvent::Kind::question;
                    queued.question = std::move(question);
                    queued.session_id = current;
                    queued.question_request = request;
                    events.push_back(std::move(queued));
                    continue;
                }
                if (type == rpcmsg::kTypeState) {
                    const std::string you =
                        json_string_field(value, "you");
                    if (!you.empty()) {
                        remote_client_label_ = you;
                    }
                    const bool busy = json_bool_field(value, "busy");
                    const std::string owner =
                        json_string_field(value, "lock_owner");
                    const std::int64_t queued =
                        json_int_field(value, "queued");
                    // server 按不可复用的客户端 generation 算好 per-client
                    // 的 mine；老 server 没有该字段时退回 label 比较。
                    const bool mine =
                        value.contains("mine") &&
                                value["mine"].is_boolean()
                            ? value["mine"].get<bool>()
                            : (!owner.empty() &&
                               owner == remote_client_label_);
                    if (busy) {
                        if (!busy_) {
                            turn_cancelled_ = false;
                            reset_turn_approvals();
                        }
                        busy_ = true;
                        if (!mine) {
                            status = "客户端 " + owner +
                                     " 正在工作中（会话已锁定）";
                            if (queued > 0) {
                                status += "，排队 " +
                                          std::to_string(queued) +
                                          " 位";
                            }
                            status += "…";
                        } else {
                            status = "景正在思考（" + remote_host_ +
                                     "）…";
                        }
                    } else if (busy_) {
                        busy_ = false;
                        turn_cancelled_ = false;
                        reset_turn_approvals();
                        status = "待命";
                    }
                    if (!busy_ && !remote_pending_session_.empty()) {
                        const std::string pending =
                            remote_pending_session_;
                        remote_pending_session_.clear();
                        (void)apply_remote_session_switch(pending);
                    }
                    // 服务端设置是远端会话的唯一真源：把 state 里的
                    // model/reasoning_effort/permission_mode 同步到本地
                    // 显示与 mirror store（用户刚发的 settings.set 也会
                    // 经这里回显）。
                    apply_remote_agent_settings(value);
                    world_dirty_ = true;
                    request_frame();
                    continue;
                }
                if (type == rpcmsg::kTypeSession) {
                    if (session_store &&
                        value.contains("sessions") &&
                        value["sessions"].is_array()) {
                        for (const auto &item : value["sessions"]) {
                            const std::string sid =
                                json_string_field(item, "id");
                            if (sid.empty()) {
                                continue;
                            }
                            const std::int64_t updated =
                                json_int_field(item, "updated_at");
                            (void)session_store->import_session(
                                sid,
                                json_string_field(item, "title"),
                                json_string_field(item, "parent_id"),
                                json_bool_field(item, "archived"),
                                updated, updated);
                        }
                    }
                    const std::string next_current =
                        json_string_field(value, "current");
                    if (!next_current.empty() && session_store &&
                        next_current != session_store->current_id()) {
                        if (busy_) {
                            // 本地还认为有回合在跑（state busy=false 还没
                            // 到）：先记下来，空闲后再切。
                            remote_pending_session_ = next_current;
                        } else {
                            (void)apply_remote_session_switch(
                                next_current);
                        }
                    }
                    world_dirty_ = true;
                    request_frame();
                    continue;
                }
                if (type == rpcmsg::kTypeLinkClosed) {
                    remote_link_closed_ = true;
                    remote_pending_session_.clear();
                    remote_inflight_msg_ids_.clear();
                    if (busy_) {
                        busy_ = false;
                        turn_cancelled_ = false;
                    }
                    status = "远端会话连接已断开";
                    append_entry(
                        Entry::Channel::conversation,
                        Entry::Kind::error, "注意",
                        "远端会话连接已断开（server 退出或 ssh 中断）");
                    conversation_scroll_to_bottom_ = true;
                    world_dirty_ = true;
                    request_frame();
                    continue;
                }
                if (type == rpcmsg::kTypeResponse) {
                    const long long response_id =
                        json_int_field(value, "id");
                    if (remote_settings_request_id_ != 0 &&
                        response_id == remote_settings_request_id_) {
                        remote_settings_request_id_ = 0;
                        if (json_bool_field(value, "ok")) {
                            if (value.contains("data") &&
                                value["data"].is_object()) {
                                apply_remote_agent_settings(value["data"]);
                            }
                            status = "服务端设置已生效";
                        } else {
                            status = "服务端拒绝设置：" +
                                     json_string_field(value, "error",
                                                       "未知错误");
                        }
                        world_dirty_ = true;
                        request_frame();
                    }
                    if (remote_compact_request_id_ != 0 &&
                        response_id == remote_compact_request_id_) {
                        remote_compact_request_id_ = 0;
                        if (json_bool_field(value, "ok")) {
                            status = "上下文已压缩";
                        } else {
                            status = "压缩上下文失败：" +
                                     json_string_field(value, "error",
                                                       "未知错误");
                        }
                        world_dirty_ = true;
                        request_frame();
                    }
                    const auto artifact_request =
                        remote_artifact_requests_.find(response_id);
                    if (artifact_request !=
                        remote_artifact_requests_.end()) {
                        const std::string artifact_id =
                            artifact_request->second;
                        remote_artifact_requests_.erase(
                            artifact_request);
                        remote_artifact_inflight_.erase(artifact_id);
                        const bool ok = json_bool_field(value, "ok");
                        std::string error_text =
                            json_string_field(value, "error");
                        bool stored = false;
                        std::string bytes;
                        if (ok && value.contains("data") &&
                            value["data"].is_object()) {
                            const auto &data = value["data"];
                            const std::string encoded =
                                json_string_field(data,
                                                  "data_base64");
                            const auto decoded =
                                base64_decode_main(encoded);
                            if (decoded) {
                                bytes = *decoded;
                                std::string media_type =
                                    json_string_field(data,
                                                      "media_type");
                                if (media_type.empty()) {
                                    media_type = "text/plain";
                                }
                                if (session_store) {
                                    stored =
                                        session_store->cache_artifact(
                                            artifact_id, media_type,
                                            bytes);
                                }
                            } else {
                                error_text = "base64 解码失败";
                            }
                        }
                        if (!ok && error_text.empty()) {
                            error_text = "远端读取失败";
                        }
                        if (!stored && error_text.empty()) {
                            error_text = "缓存远端附件失败";
                        }
                        if (response_id ==
                            remote_artifact_expand_request_) {
                            remote_artifact_expand_request_ = 0;
                            const std::uint64_t entry_id =
                                remote_artifact_expand_entry_;
                            remote_artifact_expand_entry_ = 0;
                            if (stored) {
                                artifact_text_cache_[entry_id] = bytes;
                                expanded_artifact_entries_.insert(
                                    entry_id);
                                conversation_view_cache_
                                    .invalidate_documents();
                                system_view_cache_
                                    .invalidate_documents();
                                world_dirty_ = true;
                                status = "已展开附件全文";
                            } else {
                                status =
                                    "远端读取附件失败: " + error_text;
                            }
                        } else if (stored) {
                            decoded_image_cache_.erase(artifact_id);
                            image_texture_cache_.erase(artifact_id);
                            status = "已从远端读取附件";
                        }
                        request_frame();
                    }
                    continue;
                }
                if (type != "event") {
                    continue;
                }
                const std::string name = json_string_field(value, "event");
                if (name == "queued_message") {
                    // 本窗口发出的 prompt 已在本地记过用户条目：server 广播
                    // 的 queued_message 带同一个 client_msg_id，按 id 跳过；
                    // 其它窗口/客户端的消息照常显示。
                    const std::string msg_id =
                        json_string_field(value, "client_msg_id");
                    if (!msg_id.empty()) {
                        const auto it = std::find(
                            remote_inflight_msg_ids_.begin(),
                            remote_inflight_msg_ids_.end(), msg_id);
                        if (it != remote_inflight_msg_ids_.end()) {
                            remote_inflight_msg_ids_.erase(it);
                            continue;
                        }
                    }
                }
                if (name == "timer_fired") {
                    append_entry(Entry::Channel::system,
                                 Entry::Kind::process, "定时 · 触发",
                                 json_string_field(value, "text"));
                    system_scroll_to_bottom_ = true;
                    request_frame();
                    continue;
                }
                jing::AgentEvent event;
                if (!agent_event_kind_from_rpc_name(name, event.kind)) {
                    continue;
                }
                event.title = json_string_field(value, "title", "景");
                event.text = json_string_field(value, "text");
                event.call_id = json_string_field(value, "call_id");
                // 另一客户端驱动 server 的回合：把窗口的忙碌状态也跟着点亮，
                // 这样本窗口再输入时走"排队"路径并显示被锁定的提示。
                const bool remote_turn_active =
                    event.kind != jing::AgentEventKind::turn_finished &&
                    event.kind != jing::AgentEventKind::turn_cancelled &&
                    event.kind != jing::AgentEventKind::usage &&
                    event.kind != jing::AgentEventKind::compaction &&
                    event.kind != jing::AgentEventKind::model_retry &&
                    event.kind != jing::AgentEventKind::job_finished &&
                    event.kind != jing::AgentEventKind::queued_message &&
                    event.kind != jing::AgentEventKind::error;
                if (remote_turn_active && !busy_ &&
                    (current.empty() ||
                     current == session_store->current_id())) {
                    busy_ = true;
                    turn_cancelled_ = false;
                    status = "景正在思考（" + remote_host_ + "）…";
                    world_dirty_ = true;
                }
                QueuedEvent queued;
                queued.kind = QueuedEvent::Kind::agent;
                queued.agent = std::move(event);
                queued.session_id = current;
                events.push_back(std::move(queued));
            }
        }
        // A batch of only streaming deltas does not request a frame unless
        // the live snapshot is actually rebuilt in this pass: the deltas
        // just accumulate text, the visible snapshot refreshes at most
        // every live_refresh_interval_ms (see refresh_live_conversation_
        // entries), and any deferred refresh is woken by the timer pump.
        // Without this, every streamed chunk scheduled a full render.
        bool delta_only_batch = !events.empty();
        for (QueuedEvent &queued : events) {
            if (delta_only_batch &&
                (queued.kind != QueuedEvent::Kind::agent ||
                 (queued.agent.kind !=
                      jing::AgentEventKind::reasoning_delta &&
                  queued.agent.kind !=
                      jing::AgentEventKind::assistant_delta))) {
                delta_only_batch = false;
            }
            if (!queued.session_id.empty() && session_store &&
                queued.session_id != session_store->current_id()) {
                // Background session events never pop modals; they land in
                // that session's log instead.
                if (queued.kind == QueuedEvent::Kind::approval) {
                    (void)session_store->append_to(
                        queued.session_id, Entry::Channel::system,
                        Entry::Kind::process, "控制 · 后台审批",
                        "后台会话需要审批的命令已自动拒绝：" +
                            queued.command);
                    if (queued.approval_request) {
                        std::lock_guard lock(approval_mutex_);
                        queued.approval_request->decided = true;
                        queued.approval_request->granted = false;
                        if (approval_active_ ==
                            queued.approval_request) {
                            approval_active_.reset();
                        }
                    }
                    approval_cv_.notify_all();
                    world_dirty_ = true;
                    continue;
                }
                if (queued.kind == QueuedEvent::Kind::question) {
                    (void)session_store->append_to(
                        queued.session_id, Entry::Channel::system,
                        Entry::Kind::process, "控制 · 后台询问",
                        "后台会话的询问已跳过：" + queued.question.question);
                    if (queued.question_request) {
                        std::lock_guard lock(question_mutex_);
                        queued.question_request->answer =
                            jing::UserQuestionAnswer{};
                        queued.question_request->answer.skipped = true;
                        queued.question_request->answered = true;
                        if (question_active_ ==
                            queued.question_request) {
                            question_active_.reset();
                        }
                    }
                    question_cv_.notify_all();
                    world_dirty_ = true;
                    continue;
                }
                handle_background_event(queued.session_id, queued.agent);
                continue;
            }
            if (queued.kind == QueuedEvent::Kind::approval) {
                bool active = false;
                {
                    std::lock_guard lock(approval_mutex_);
                    active = queued.approval_request &&
                             approval_active_ ==
                                 queued.approval_request &&
                             !queued.approval_request->decided;
                }
                if (!active ||
                    (agent && agent->stop_requested())) {
                    // 请求已解决/已取消：确保等待方被唤醒并得到拒绝。
                    if (queued.approval_request) {
                        std::lock_guard lock(approval_mutex_);
                        queued.approval_request->decided = true;
                        queued.approval_request->granted = false;
                        if (approval_active_ ==
                            queued.approval_request) {
                            approval_active_.reset();
                        }
                    }
                    approval_cv_.notify_all();
                    continue;
                }
                if (search_focused_) {
                    set_search_focus(false);
                }
                approval_command_ = std::move(queued.command);
                status = "等待你的确认";
                set_input_focus(false);
                if (window_unattended() && approval_command_) {
                    notify_desktop(
                        "景等待你的确认",
                        "需要批准的命令：" + *approval_command_, 2);
                }
                continue;
            }
            if (queued.kind == QueuedEvent::Kind::question) {
                bool active = false;
                {
                    std::lock_guard lock(question_mutex_);
                    active = queued.question_request &&
                             question_active_ ==
                                 queued.question_request &&
                             !queued.question_request->answered;
                }
                if (!active ||
                    (agent && agent->stop_requested()) ||
                    shutting_down_.load()) {
                    if (queued.question_request) {
                        std::lock_guard lock(question_mutex_);
                        queued.question_request->answer =
                            jing::UserQuestionAnswer{};
                        queued.question_request->answer.skipped = true;
                        queued.question_request->answered = true;
                        if (question_active_ ==
                            queued.question_request) {
                            question_active_.reset();
                        }
                    }
                    question_cv_.notify_all();
                    continue;
                }
                if (search_focused_) {
                    set_search_focus(false);
                }
                model_menu_open_ = false;
                permission_menu_open_ = false;
                session_context_menu_open_ = false;
                account_panel_open_ = false;
                host_input_focused_ = false;
                question_displayed_ = queued.question_request;
                pending_question_ = std::move(queued.question);
                question_edit_.reset();
                if (pending_question_->allow_free_text) {
                    if (auto created = TextEdit::create(false)) {
                        question_edit_.emplace(std::move(*created));
                    }
                }
                status = "等待你的选择";
                set_input_focus(false);
                if (window_unattended() && pending_question_) {
                    notify_desktop("景等待你的选择",
                                   pending_question_->question, 2);
                }
                request_frame();
                continue;
            }
            const jing::AgentEvent &event = queued.agent;
            switch (event.kind) {
                case jing::AgentEventKind::usage:
                {
                    try {
                        const nlohmann::json usage =
                            nlohmann::json::parse(event.text);
                        if (usage.is_object()) {
                            ++turn_requests_;
                            if (usage.contains("model") &&
                                usage["model"].is_string()) {
                                const std::string model =
                                    usage["model"].get<std::string>();
                                if (!model.empty()) {
                                    turn_model_name_ = model;
                                }
                            }
                            if (usage.contains("prompt_tokens") &&
                                usage["prompt_tokens"]
                                    .is_number_integer()) {
                                turn_prompt_tokens_ +=
                                    std::max<std::int64_t>(
                                        0, usage["prompt_tokens"]
                                               .get<std::int64_t>());
                            }
                            if (usage.contains("completion_tokens") &&
                                usage["completion_tokens"]
                                    .is_number_integer()) {
                                turn_completion_tokens_ +=
                                    std::max<std::int64_t>(
                                        0, usage["completion_tokens"]
                                               .get<std::int64_t>());
                            }
                            if (usage.contains("elapsed_ms") &&
                                usage["elapsed_ms"]
                                    .is_number_integer()) {
                                turn_model_ms_ +=
                                    std::max<std::int64_t>(
                                        0, usage["elapsed_ms"]
                                               .get<std::int64_t>());
                            }
                            std::int64_t cached = -1;
                            if (usage.contains("cached_prompt_tokens") &&
                                usage["cached_prompt_tokens"]
                                    .is_number_integer()) {
                                cached =
                                    usage["cached_prompt_tokens"]
                                        .get<std::int64_t>();
                            } else if (usage.contains(
                                           "prompt_tokens_details") &&
                                       usage["prompt_tokens_details"]
                                           .is_object() &&
                                       usage["prompt_tokens_details"]
                                           .contains("cached_tokens") &&
                                       usage["prompt_tokens_details"]
                                               ["cached_tokens"]
                                           .is_number_integer()) {
                                cached =
                                    usage["prompt_tokens_details"]
                                         ["cached_tokens"]
                                             .get<std::int64_t>();
                            } else if (usage.contains(
                                           "prompt_cache_hit_tokens") &&
                                       usage["prompt_cache_hit_tokens"]
                                           .is_number_integer()) {
                                cached =
                                    usage["prompt_cache_hit_tokens"]
                                        .get<std::int64_t>();
                            }
                            if (cached >= 0) {
                                turn_cache_reported_ = true;
                                turn_cached_tokens_ += cached;
                            }
                            if (usage.contains("prompt_cache_miss_tokens") &&
                                usage["prompt_cache_miss_tokens"]
                                    .is_number_integer()) {
                                turn_cache_miss_reported_ = true;
                                turn_cache_miss_tokens_ +=
                                    std::max<std::int64_t>(
                                        0,
                                        usage["prompt_cache_miss_tokens"]
                                            .get<std::int64_t>());
                            }
                            if (usage.contains("turn_failed_attempts") &&
                                usage["turn_failed_attempts"]
                                    .is_number_integer()) {
                                turn_failed_attempts_ =
                                    std::max<std::int64_t>(
                                        turn_failed_attempts_,
                                        usage["turn_failed_attempts"]
                                            .get<std::int64_t>());
                            }
                            if (usage.contains("request_id") &&
                                usage["request_id"].is_string()) {
                                const std::string rid =
                                    usage["request_id"].get<std::string>();
                                if (!rid.empty()) {
                                    turn_last_request_id_ = rid;
                                }
                            }
                            std::int64_t cache_write = -1;
                            if (usage.contains(
                                    "cache_write_prompt_tokens") &&
                                usage["cache_write_prompt_tokens"]
                                    .is_number_integer()) {
                                cache_write =
                                    usage["cache_write_prompt_tokens"]
                                        .get<std::int64_t>();
                            } else if (usage.contains(
                                           "prompt_tokens_details") &&
                                       usage["prompt_tokens_details"]
                                           .is_object() &&
                                       usage["prompt_tokens_details"]
                                           .contains(
                                               "cache_write_tokens") &&
                                       usage["prompt_tokens_details"]
                                               ["cache_write_tokens"]
                                           .is_number_integer()) {
                                cache_write =
                                    usage["prompt_tokens_details"]
                                         ["cache_write_tokens"]
                                             .get<std::int64_t>();
                            }
                            if (cache_write >= 0) {
                                turn_cache_write_tokens_ += cache_write;
                            }
                        }
                        if (usage.is_object() &&
                            usage.contains("prompt_tokens") &&
                            usage["prompt_tokens"].is_number_integer() &&
                            usage.contains("context_window") &&
                            usage["context_window"].is_number_integer()) {
                            const std::int64_t prompt =
                                usage["prompt_tokens"].get<std::int64_t>();
                            const std::int64_t window =
                                usage["context_window"].get<std::int64_t>();
                            if (prompt >= 0 && window > 0) {
                                context_tokens_ =
                                    static_cast<std::uint64_t>(prompt);
                                context_window_tokens_ =
                                    static_cast<std::uint64_t>(window);
                                context_usage_valid_ = true;
                                if (session_store &&
                                    session_store->has_current()) {
                                    (void)session_store->set_prompt_tokens(
                                        static_cast<std::uint64_t>(
                                            prompt));
                                }
                            }
                        }
                    } catch (...) {
                    }
                    break;
                }
                case jing::AgentEventKind::compaction:
                    if (compaction_only_turn_) {
                        compaction_only_succeeded_ = true;
                    }
                    append_entry(Entry::Channel::system,
                                 Entry::Kind::process, "上下文 · 压缩",
                                 event.text);
                    if (session_store && session_store->has_current()) {
                        (void)session_store->set_prompt_tokens(0);
                    }
                    system_scroll_to_bottom_ = true;
                    request_frame();
                    break;
                case jing::AgentEventKind::model_started:
                    live_assistant_.clear();
                    if (conversation_follow_live_) {
                        conversation_scroll_to_bottom_ = true;
                    }
                    status = "景正在思考…";
                    break;
                case jing::AgentEventKind::server_tool:
                    append_entry(Entry::Channel::conversation,
                                 Entry::Kind::process, "联网检索", event.text);
                    status = event.text;
                    if (conversation_follow_live_) {
                        conversation_scroll_to_bottom_ = true;
                    }
                    request_frame();
                    break;
                case jing::AgentEventKind::model_retry:
                    status = "模型请求失败，正在重试…";
                    // 重试前清掉失败尝试已流出的临时回答文本，避免新旧流叠加。
                    live_assistant_.clear();
                    ++live_assistant_generation_;
                    append_entry(Entry::Channel::system,
                                 Entry::Kind::process, "模型 · 重试",
                                 event.text);
                    system_scroll_to_bottom_ = true;
                    request_frame();
                    break;
                case jing::AgentEventKind::reasoning_delta:
                    turn_process_log_.append(event.text);
                    if (conversation_follow_live_) {
                        conversation_scroll_to_bottom_ = true;
                    }
                    status = "景正在思考…";
                    break;
                case jing::AgentEventKind::assistant_delta:
                    append_live_text(live_assistant_, event.text, 32000);
                    // The live answer rolls at its 32000-byte cap, so its size alone cannot tell a new chunk arrived.
                    ++live_assistant_generation_;
                    if (conversation_follow_live_) {
                        conversation_scroll_to_bottom_ = true;
                    }
                    status = "景正在回答…";
                    break;
                case jing::AgentEventKind::tool_call_delta:
                    live_assistant_.clear();
                    if (conversation_follow_live_) {
                        conversation_scroll_to_bottom_ = true;
                    }
                    status = "景正在准备工具…";
                    break;
                case jing::AgentEventKind::assistant_message:
                    flush_turn_process();
                    append_entry(Entry::Channel::conversation,
                                 Entry::Kind::assistant, "景",
                                 event.text);
                    last_assistant_reply_ = event.text;
                    live_assistant_.clear();
                    if (conversation_follow_live_) {
                        conversation_scroll_to_bottom_ = true;
                    }
                    status = "待命";
                    break;
                case jing::AgentEventKind::queued_message:
                {
                    const std::uint64_t entry_id = append_entry(
                        Entry::Channel::conversation, Entry::Kind::user,
                        "你", event.text);
                    if (entry_id != 0 && session_store &&
                        event.history.is_array()) {
                        (void)session_store->save_user_checkpoint(
                            entry_id, event.history);
                    }
                    conversation_follow_live_ = true;
                    conversation_scroll_to_bottom_ = true;
                    request_frame();
                    break;
                }
                case jing::AgentEventKind::tool_call:
                {
                    std::string display = event.text;
                    std::string call_title = event.title + " · 命令";
                    const std::string file_label =
                        file_tool_label(event.title);
                    if (!file_label.empty()) {
                        call_title = file_label;
                    }
                    if (event.title == "web_search") {
                        call_title = "网络 · 搜索";
                    }
                    if (event.title == "ask_user_question") {
                        call_title = "询问";
                    }
                    if (event.title == "create_goal") {
                        call_title = "目标 · 创建";
                    } else if (event.title == "get_goal") {
                        call_title = "目标 · 查看";
                    } else if (event.title == "update_goal") {
                        call_title = "目标 · 更新";
                    }
                    try {
                        const nlohmann::json arguments =
                            nlohmann::json::parse(event.text);
                        if (event.title == "shell_poll" ||
                            event.title == "shell_stop" ||
                            event.title == "shell_input" ||
                            event.title == "shell_signal" ||
                            event.title == "shell_tty") {
                            if (event.title == "shell_poll") {
                                call_title = "shell · 监控";
                            } else if (event.title == "shell_stop") {
                                call_title = "shell · 停止";
                            } else if (event.title == "shell_input") {
                                call_title = "shell · 输入";
                            } else if (event.title == "shell_tty") {
                                call_title = "shell · PTY";
                            } else {
                                call_title = "shell · 信号";
                            }
                            if (arguments.is_object() &&
                                arguments.contains("job_id") &&
                                arguments["job_id"].is_string()) {
                                display = "job_id: " +
                                          arguments["job_id"]
                                              .get<std::string>();
                            }
                        } else if (event.title == "ask_user_question" &&
                                   arguments.is_object() &&
                                   arguments.contains("question") &&
                                   arguments["question"].is_string()) {
                            display =
                                arguments["question"].get<std::string>();
                        } else if (arguments.is_object() &&
                            arguments.contains("command") &&
                            arguments["command"].is_string()) {
                            display =
                                arguments["command"].get<std::string>();
                        } else if (event.title == "web_search" &&
                                   arguments.is_object()) {
                            if (arguments.contains("queries") &&
                                arguments["queries"].is_array()) {
                                display.clear();
                                for (const auto &query :
                                     arguments["queries"]) {
                                    if (!query.is_string()) {
                                        continue;
                                    }
                                    if (!display.empty()) {
                                        display += "; ";
                                    }
                                    display +=
                                        query.get<std::string>();
                                }
                            } else if (
                                arguments.contains("query") &&
                                arguments["query"].is_string()) {
                                display =
                                    arguments["query"]
                                        .get<std::string>();
                            }
                        } else if (!file_label.empty() &&
                                   arguments.is_object()) {
                            if (arguments.contains("path") &&
                                arguments["path"].is_string()) {
                                display = arguments["path"]
                                              .get<std::string>();
                            } else if (arguments.contains("handle") &&
                                       arguments["handle"].is_string()) {
                                display = "handle: " +
                                          arguments["handle"]
                                              .get<std::string>();
                            }
                        }
                    } catch (...) {
                    }
                    const std::uint64_t entry_id = append_entry(
                        Entry::Channel::system, Entry::Kind::tool,
                        call_title, display);
                    record_operation_start(event, entry_id);
                    system_scroll_to_bottom_ = true;
                    {
                        const std::string step_label =
                            tool_step_label(event.title, event.text);
                        if (std::find(turn_process_labels_.begin(),
                                      turn_process_labels_.end(),
                                      step_label) ==
                            turn_process_labels_.end()) {
                            turn_process_labels_.push_back(step_label);
                        }
                        if (!turn_process_log_.empty()) {
                            if (turn_process_log_.back() != '\n') {
                                turn_process_log_ += '\n';
                            }
                            turn_process_log_ += '\n';
                        }
                        turn_process_log_ += "[工具] ";
                        turn_process_log_ += step_label;
                        if (!display.empty()) {
                            turn_process_log_ += " · ";
                            turn_process_log_ +=
                                truncate_text(display, 300);
                        }
                        turn_process_log_ += '\n';
                    }
                    live_assistant_.clear();
                    if (conversation_follow_live_) {
                        conversation_scroll_to_bottom_ = true;
                    }
                    status = "等待工具结果";
                    break;
                }
                case jing::AgentEventKind::tool_output:
                    append_entry(
                        Entry::Channel::system,
                        Entry::Kind::tool,
                        event.title == "stderr" ? "shell · stderr"
                                                : "shell · stdout",
                        event.text);
                    system_scroll_to_bottom_ = true;
                    break;
                case jing::AgentEventKind::tool_result:
                {
                    std::string result_title = event.title + " · 结果";
                    if (event.title == "shell_poll") {
                        result_title = "shell · 监控结果";
                    } else if (event.title == "shell_stop") {
                        result_title = "shell · 停止结果";
                    } else if (event.title == "shell_input") {
                        result_title = "shell · 输入结果";
                    } else if (event.title == "shell_signal") {
                        result_title = "shell · 信号结果";
                    } else if (event.title == "shell_tty") {
                        result_title = "shell · PTY 结果";
                    } else if (!file_tool_label(event.title).empty()) {
                        result_title =
                            file_tool_label(event.title) + "结果";
                    } else if (event.title == "web_search") {
                        result_title = "网络 · 搜索结果";
                    } else if (event.title == "ask_user_question") {
                        result_title = "询问 · 回答";
                    } else if (event.title == "create_goal" ||
                               event.title == "get_goal" ||
                               event.title == "update_goal") {
                        result_title = "目标 · 结果";
                    }
                    const std::uint64_t result_entry = append_entry(
                        Entry::Channel::system, Entry::Kind::tool,
                        result_title, event.text);
                    record_operation_end(event, result_entry);
                    system_scroll_to_bottom_ = true;
                    {
                        if (!turn_process_log_.empty() &&
                            turn_process_log_.back() != '\n') {
                            turn_process_log_ += '\n';
                        }
                        turn_process_log_ += "[结果] ";
                        turn_process_log_ +=
                            truncate_text(event.text, 500);
                        turn_process_log_ += "\n";
                    }
                    live_assistant_.clear();
                    if (conversation_follow_live_) {
                        conversation_scroll_to_bottom_ = true;
                    }
                    status = "景正在思考…";
                    break;
                }
                case jing::AgentEventKind::error:
                // 清除未落盘的流式临时缓冲（如安全拒答时已下发的半截内容）。
                live_assistant_.clear();
                ++live_assistant_generation_;
                    append_entry(Entry::Channel::conversation,
                                 Entry::Kind::error, "注意",
                                 event.text);
                    conversation_scroll_to_bottom_ = true;
                    if (remote_session_mode() &&
                        event.text.find("会话已锁定") !=
                            std::string::npos) {
                        // 被其它客户端锁定只是状态提示，不是故障：状态保持
                        // state 推送里的“客户端 X 正在工作中（会话已锁定）…”，
                        // 不被“出错”覆盖。
                        break;
                    }
                    status = "出错";
                    if (window_unattended()) {
                        notify_desktop("景遇到错误", event.text, 2);
                    }
                    break;
                case jing::AgentEventKind::turn_cancelled:
                    turn_cancelled_ = true;
                    append_entry(Entry::Channel::system,
                                 Entry::Kind::process, "控制 · 停止",
                                 event.text.empty()
                                     ? std::string("当前回合已停止")
                                     : event.text);
                    system_scroll_to_bottom_ = true;
                    status = "正在停止当前回合…";
                    break;
                case jing::AgentEventKind::job_finished:
                    append_entry(Entry::Channel::system,
                                 Entry::Kind::tool, "shell · 后台完成",
                                 event.text);
                    system_scroll_to_bottom_ = true;
                    if (window_minimized_.load() ||
                        !window_active_.load()) {
                        notify_shell_job_finished(event.text);
                    }
                    request_frame();
                    break;
                case jing::AgentEventKind::turn_finished:
                {
                    if (compaction_only_turn_) {
                        compaction_only_turn_ = false;
                        const bool compacted =
                            compaction_only_succeeded_;
                        compaction_only_succeeded_ = false;
                        reset_turn_approvals();
                        busy_ = false;
                        turn_cancelled_ = false;
                        live_assistant_.clear();
                        persist_agent_history();
                        if (session_store) {
                            (void)session_store->archive_idle_sessions();
                            (void)session_store->archive_idle_sessions(
                                0, true);
                        }
                        status = compacted ? "上下文已压缩"
                                           : "上下文压缩失败";
                        request_frame();
                        break;
                    }
                    reset_turn_approvals();
                    const bool cancelled = turn_cancelled_;
                    const bool unattended = window_unattended();
                    const std::string reply =
                        std::move(last_assistant_reply_);
                    last_assistant_reply_.clear();
                    turn_cancelled_ = false;
                    flush_turn_process();
                    append_turn_stats();
                    busy_ = false;
                    if (!cancelled && unattended) {
                        notify_desktop(
                            "景已完成回合",
                            reply.empty() ? std::string("回合已结束")
                                          : reply);
                    }
                    if (tray_exit_confirmation_pending_.exchange(false)) {
                        update_tray_menu();
                    }
                    status = "待命";
                    if (agent_hidden_window_.exchange(false)) {
                        restore_window_from_tray();
                    }
                    live_assistant_.clear();
                    persist_agent_history();
                    if (session_store) {
                        (void)session_store->archive_idle_sessions();
                        (void)session_store->archive_idle_sessions(
                            0, true);
                    }
                    if (session_store) {
                        auto snapshot =
                            session_store->automatic_snapshot(7);
                        if (!snapshot) {
                            append_entry(
                                Entry::Channel::system,
                                Entry::Kind::error, "快照 · 错误",
                                snapshot.error());
                            system_scroll_to_bottom_ = true;
                        }
                    }
                    if (cancelled && agent) {
                        const std::vector<std::string> recovered =
                            agent->take_pending_messages();
                        if (!recovered.empty()) {
                            std::string merged(input_text());
                            for (const std::string &message : recovered) {
                                if (!merged.empty()) {
                                    merged.push_back('\n');
                                }
                                merged += message;
                            }
                            set_input_text(std::move(merged));
                            set_input_focus(true);
                            status =
                                "已停止当前回合；" +
                                std::to_string(recovered.size()) +
                                " 条排队消息已退回输入";
                        } else {
                            status = "当前回合已停止";
                        }
                    }
                    if (!shutting_down_.load() &&
                        git_backup_enabled() && session_store &&
                        !git_backup_busy_.load()) {
                        const auto target =
                            session_store->app_setting(
                                "git_backup_path");
                        if (target && !target->empty()) {
                            start_git_backup(false, true);
                        }
                    }
                    if (!shutting_down_.load() &&
                        btrfs_snapshot_enabled() && session_store &&
                        !snapshot_busy_.load()) {
                        const std::string source =
                            backup_source_path();
                        if (!source.empty() &&
                            jing::is_btrfs_subvolume_root(source)) {
                            start_snapshot_operation(
                                SnapshotOperation::create, {}, true);
                        }
                    }
                    break;
                }
            }
        }
        if (worker_state_ &&
            worker_state_->finished.exchange(false) &&
            worker_.joinable()) {
            worker_.join();
            if (!maybe_fire_timer()) {
                (void)maybe_continue_goal();
            }
        }
        if (!busy_ && !worker_.joinable() && !shutting_down() && agent) {
            (void)maybe_fire_timer();
        }
        if (!delta_only_batch || live_refresh_due_now()) {
            request_frame();
        } else if (live_refresh_due_unix_ms_.load(
                       std::memory_order_relaxed) == 0) {
            live_refresh_due_unix_ms_.store(
                main_now_unix_ms() + live_refresh_interval_ms,
                std::memory_order_relaxed);
        }
    }

    void request_frame() {
        world_dirty_ = true;
        if (window != nullptr) {
            (void)window->request_frame();
        }
    }

    void sync_text_input_state() {
        if (window == nullptr) {
            return;
        }
        libliui::core::TextInputState state;
        state.change_cause =
            text_input_external_
                ? LIBLIUI_CORE_TEXT_INPUT_CAUSE_OTHER
                : LIBLIUI_CORE_TEXT_INPUT_CAUSE_INPUT_METHOD;
        // host_input_text() returns a std::string by value; keep it alive
        // until after set_text_input() reads state.surrounding.
        std::string host_surrounding;
        if (pending_question_ && pending_question_->allow_free_text &&
            question_edit_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 6;
            const Rect field =
                question_text_rect(*pending_question_);
            state.x = static_cast<std::int32_t>(
                std::lround(field.x + 12.0f));
            state.y = static_cast<std::int32_t>(
                std::lround(field.y + 8.0f));
            state.w = 2;
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(field.height - 16.0f)));
            host_surrounding = std::string(question_edit_->text());
            state.surrounding = host_surrounding;
            state.cursor = static_cast<std::int32_t>(
                question_edit_->cursor());
            state.anchor = static_cast<std::int32_t>(
                question_edit_->anchor());
        } else if (rename_session_dialog_open_ && rename_edit_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 1;
            const Rect field = rename_session_field_rect();
            state.x = static_cast<std::int32_t>(
                std::lround(field.x + 12.0f));
            state.y = static_cast<std::int32_t>(
                std::lround(field.y + 8.0f));
            state.w = 2;
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(field.height - 16.0f)));
            host_surrounding = std::string(rename_edit_->text());
            state.surrounding = host_surrounding;
            state.cursor = static_cast<std::int32_t>(
                rename_edit_->cursor());
            state.anchor = static_cast<std::int32_t>(
                rename_edit_->anchor());
        } else if (search_focused_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 2;
            Rect caret = search_caret_rect_;
            if (caret.width <= 0.0f || caret.height <= 0.0f) {
                const Rect field = sidebar_search_field_rect();
                caret = Rect{field.x + 10.0f, field.y + 8.0f,
                             2.0f, field.height - 16.0f};
            }
            state.x = static_cast<std::int32_t>(std::lround(caret.x));
            state.y = static_cast<std::int32_t>(std::lround(caret.y));
            state.w = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(caret.width)));
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(caret.height)));
            state.surrounding = search_text();
            if (search_edit_) {
                state.cursor = static_cast<std::int32_t>(
                    search_edit_->cursor());
                state.anchor = static_cast<std::int32_t>(
                    search_edit_->anchor());
            }
        } else if (host_input_focused_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 3;
            const Rect field = host_input_rect();
            state.x = static_cast<std::int32_t>(
                std::lround(field.x + 12.0f));
            state.y = static_cast<std::int32_t>(
                std::lround(field.y + 8.0f));
            state.w = 2;
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(field.height - 16.0f)));
            host_surrounding = host_input_text();
            state.surrounding = host_surrounding;
            if (host_edit_) {
                state.cursor = static_cast<std::int32_t>(
                    host_edit_->cursor());
                state.anchor = static_cast<std::int32_t>(
                    host_edit_->anchor());
            }
        } else if (kimi_input_focused_ && kimi_edit_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 5;
            const Rect field = kimi_key_field_rect();
            state.x = static_cast<std::int32_t>(
                std::lround(field.x + 12.0f));
            state.y = static_cast<std::int32_t>(
                std::lround(field.y + 8.0f));
            state.w = 2;
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(field.height - 16.0f)));
            host_surrounding = std::string(kimi_edit_->text());
            state.surrounding = host_surrounding;
            state.cursor = static_cast<std::int32_t>(
                kimi_edit_->cursor());
            state.anchor = static_cast<std::int32_t>(
                kimi_edit_->anchor());
        } else if (input_focused_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN |
                LIBLIUI_CORE_TEXT_INPUT_HINT_MULTILINE;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 4;
            Rect caret = input_caret_rect_;
            if (caret.width <= 0.0f || caret.height <= 0.0f) {
                const Rect field = input_field_rect();
                caret = Rect{field.x + 14.0f, field.y + 10.0f,
                             2.0f, 22.0f};
            }
            state.x = static_cast<std::int32_t>(std::lround(caret.x));
            state.y = static_cast<std::int32_t>(std::lround(caret.y));
            state.w = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(caret.width)));
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(caret.height)));
            state.surrounding = input_text();
            if (input_edit_) {
                state.cursor = static_cast<std::int32_t>(
                    input_edit_->cursor());
                state.anchor = static_cast<std::int32_t>(
                    input_edit_->anchor());
            }
        }
        (void)window->set_text_input(state);
        text_input_external_ = false;
    }

    void set_input_focus(bool focused) {
        if (focused && search_focused_) {
            search_focused_ = false;
            if (search_edit_) {
                (void)search_edit_->clear_preedit();
            }
        }
        if (focused && host_input_focused_) {
            host_input_focused_ = false;
            if (host_edit_) {
                (void)host_edit_->clear_preedit();
            }
        }
        if (focused && kimi_input_focused_) {
            kimi_input_focused_ = false;
            if (kimi_edit_) {
                (void)kimi_edit_->clear_preedit();
            }
        }
        input_focused_ = focused;
        if (!focused) {
            if (input_edit_) {
                (void)input_edit_->clear_preedit();
            }
            input_dragging_ = false;
        }
        sync_text_input_state();
        request_frame();
    }

    void set_kimi_input_focus(bool focused) {
        if (focused) {
            if (search_focused_) {
                set_search_focus(false);
            }
            if (input_focused_) {
                set_input_focus(false);
            }
            if (host_input_focused_) {
                host_input_focused_ = false;
                if (host_edit_) {
                    (void)host_edit_->clear_preedit();
                }
            }
            kimi_input_focused_ = true;
        } else {
            kimi_input_focused_ = false;
            if (kimi_edit_) {
                (void)kimi_edit_->clear_preedit();
            }
        }
        sync_text_input_state();
        request_frame();
    }

    void set_search_focus(bool focused) {
        if (search_focused_ == focused) {
            return;
        }
        if (focused) {
            input_focused_ = false;
            if (input_edit_) {
                (void)input_edit_->clear_preedit();
            }
            if (host_input_focused_) {
                host_input_focused_ = false;
                if (host_edit_) {
                    (void)host_edit_->clear_preedit();
                }
            }
            if (kimi_input_focused_) {
                kimi_input_focused_ = false;
                if (kimi_edit_) {
                    (void)kimi_edit_->clear_preedit();
                }
            }
            input_dragging_ = false;
            search_focused_ = true;
            sync_text_input_state();
            request_frame();
            return;
        }
        search_focused_ = false;
        if (search_edit_) {
            (void)search_edit_->clear_preedit();
        }
        sync_text_input_state();
        request_frame();
    }

    std::optional<TextEdit> input_edit_;
    std::optional<TextEdit> search_edit_;
    std::optional<TextEdit> host_edit_;
    bool host_input_focused_ = false;
    std::optional<TextEdit> kimi_edit_;
    bool kimi_input_focused_ = false;
    std::string kimi_api_key_;
    std::atomic_bool host_probe_busy_{false};
    std::mutex host_probe_mutex_;
    std::optional<RemoteHostProbeOutcome> host_probe_outcome_;
    std::string host_probe_note_;
    std::thread host_probe_thread_;
    std::string host_delete_pending_;
    bool input_dragging_ = false;
    bool touch_active_ = false;
    std::uint32_t touch_id_ = 0;
    float touch_x_ = 0.0f;
    float touch_y_ = 0.0f;
    std::uint32_t input_modifiers_ = 0;
    std::size_t input_scroll_line_ = 0;
    float input_scroll_x_ = 0.0f;
    std::size_t input_visible_lines_ = 1;
    float input_line_height_ = 22.0f;
    mutable std::optional<libliui::ui::TextLayout>
        input_text_layout_engine_;
    mutable const Theme *input_text_layout_theme_ = nullptr;
    Rect input_caret_rect_{};
    Rect search_caret_rect_{};
    bool input_focused_ = false;
    bool text_input_external_ = false;
    std::vector<jing::SessionSearchHit> search_hits_;
    bool search_focused_ = false;
    bool search_current_only_ = false;
    std::uint64_t trajectory_jump_seq_ = 0;
    std::uint64_t search_jump_seq_ = 0;
    Entry::Channel search_jump_channel_ =
        Entry::Channel::conversation;
    ScrollDragTarget scroll_drag_target_ = ScrollDragTarget::none;
    float scroll_drag_grab_ = 0.0f;
    bool busy_ = false;
    bool turn_cancelled_ = false;
    // Manual /compact shares the normal turn drain/join path with a worker,
    // but has no conversation reply or turn stats.
    bool compaction_only_turn_ = false;
    bool compaction_only_succeeded_ = false;
    std::uint64_t turn_start_seq_ = 0;
    float conversation_scroll_ = 0.0f;
    float system_scroll_ = 0.0f;
    float sidebar_scroll_ = 0.0f;
    mutable std::shared_ptr<
        const std::vector<jing::SessionSummary>>
        sidebar_items_sessions_;
    mutable std::vector<SidebarSessionItem> sidebar_items_cache_;
    float conversation_scroll_target_ = 0.0f;
    float system_scroll_target_ = 0.0f;
    float sidebar_scroll_target_ = 0.0f;
    float trajectory_scroll_ = 0.0f;
    float trajectory_scroll_target_ = 0.0f;
    bool trajectory_scroll_to_bottom_ = false;
    CenterTab center_tab_ = CenterTab::chat;
    ContentPanTarget content_pan_target_ = ContentPanTarget::none;
    float content_pan_last_y_ = 0.0f;
    std::atomic<bool> scroll_animation_active_{false};
    double scroll_animation_last_seconds_ = 0.0;
    std::jthread scroll_pump_;
    EntryViewCache conversation_view_cache_;
    EntryViewCache system_view_cache_;
    EntryViewCache trajectory_view_cache_;
    // Conversation presentation state: process entries collapse to a summary
    // line by default and artifact previews expand on click.
    // Per-turn stats accumulated from usage events; emitted as a meta
    // entry when the turn finishes.
    std::chrono::steady_clock::time_point turn_wall_started_{};
    std::int64_t turn_requests_ = 0;
    std::int64_t turn_prompt_tokens_ = 0;
    std::int64_t turn_cached_tokens_ = 0;
    std::int64_t turn_cache_miss_tokens_ = 0;
    bool turn_cache_miss_reported_ = false;
    std::int64_t turn_failed_attempts_ = 0;
    std::string turn_last_request_id_;
    std::int64_t turn_cache_write_tokens_ = 0;
    std::int64_t turn_completion_tokens_ = 0;
    std::int64_t turn_model_ms_ = 0;
    bool turn_cache_reported_ = false;
    std::string turn_model_name_;

    void begin_turn_timing() {
        turn_wall_started_ = std::chrono::steady_clock::now();
        turn_requests_ = 0;
        turn_prompt_tokens_ = 0;
        turn_cached_tokens_ = 0;
        turn_cache_miss_tokens_ = 0;
        turn_cache_miss_reported_ = false;
        turn_failed_attempts_ = 0;
        turn_last_request_id_.clear();
        turn_cache_write_tokens_ = 0;
        turn_completion_tokens_ = 0;
        turn_model_ms_ = 0;
        turn_cache_reported_ = false;
        turn_model_name_.clear();
    }

    void append_turn_stats() {
        if (turn_requests_ <= 0) {
            return;
        }
        const std::int64_t elapsed_ms =
            static_cast<std::int64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() -
                    turn_wall_started_)
                    .count());
        std::string stats = "耗时 " + format_duration_ms(elapsed_ms);
        if (turn_model_ms_ > 0) {
            stats += "（模型 " + format_duration_ms(turn_model_ms_) +
                     "）";
        }
        if (!turn_model_name_.empty()) {
            stats += " · 模型 " + turn_model_name_;
        }
        if (turn_prompt_tokens_ > 0) {
            // 分母优先用 DeepSeek 精确的 prompt_cache_hit_tokens +
            // prompt_cache_miss_tokens（hit + miss），无 miss 字段时回退 prompt_tokens。
            std::int64_t cache_denom = turn_prompt_tokens_;
            if (turn_cache_miss_reported_) {
                cache_denom =
                    std::max<std::int64_t>(0, turn_cached_tokens_) +
                    std::max<std::int64_t>(0, turn_cache_miss_tokens_);
            }
            const std::int64_t pct =
                turn_cache_reported_ && cache_denom > 0
                    ? std::clamp<std::int64_t>(
                          turn_cached_tokens_ * 100 / cache_denom,
                          0, 100)
                    : 0;
            stats += " · 输入 " +
                     format_token_count(static_cast<std::uint64_t>(
                         turn_prompt_tokens_));
            if (turn_cache_reported_) {
                stats += " · 缓存命中 " +
                         format_token_count(static_cast<std::uint64_t>(
                             std::max<std::int64_t>(
                                 0, turn_cached_tokens_))) +
                         " (" + std::to_string(pct) + "%)";
            }
            if (turn_cache_write_tokens_ > 0) {
                stats += " · 缓存写入 " +
                         format_token_count(static_cast<std::uint64_t>(
                             turn_cache_write_tokens_));
            }
        }
        if (turn_completion_tokens_ > 0) {
            stats += " · 输出 " +
                     format_token_count(static_cast<std::uint64_t>(
                         turn_completion_tokens_)) +
                     " tokens";
        }
        if (turn_requests_ > 1) {
            stats += " · " + std::to_string(turn_requests_) + " 次请求";
        }
        if (turn_failed_attempts_ > 0) {
            stats += " · 失败尝试 " +
                     std::to_string(turn_failed_attempts_) + " 次";
        }
        if (!turn_last_request_id_.empty()) {
            stats += " · request_id " + turn_last_request_id_;
        }
        append_entry(Entry::Channel::conversation, Entry::Kind::meta,
                     "回合统计", stats);
        if (conversation_follow_live_) {
            conversation_scroll_to_bottom_ = true;
        }
    }

    std::set<std::uint64_t> expanded_process_entries_;
    std::set<std::uint64_t> expanded_artifact_entries_;
    std::set<std::uint64_t> expanded_shell_entries_;
    std::set<std::uint64_t> expanded_tool_entries_;
    std::map<std::uint64_t, std::string> artifact_text_cache_;
    std::string search_highlight_query_;
    std::string current_session_id_cache_;
    EntryRenderContext entry_render_context_{
        &expanded_process_entries_, &expanded_artifact_entries_,
        &expanded_shell_entries_, &expanded_tool_entries_,
        &artifact_text_cache_, &search_highlight_query_, nullptr,
        &image_thumb_cache_, &current_session_id_cache_};

    struct DecodedImage {
        bool failed = false;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> pixels;
    };
    std::map<std::string, std::optional<ImageThumbInfo>> image_thumb_cache_;
    std::map<std::string, DecodedImage> decoded_image_cache_;
    std::map<std::string, libliui::core::Texture> image_texture_cache_;

    DecodedImage *decoded_image_for(const ImageThumbInfo &info) {
        const auto found = decoded_image_cache_.find(info.artifact_id);
        if (found != decoded_image_cache_.end()) {
            return found->second.failed ? nullptr : &found->second;
        }
        DecodedImage image;
        if (!session_store) {
            image.failed = true;
        } else {
            const auto bytes = session_store->read_artifact(
                info.artifact_id, 0, 32u * 1024u * 1024u);
            if (!bytes || bytes->empty()) {
                if (remote_session_mode()) {
                    (void)request_remote_artifact(
                        info.artifact_id, 16u * 1024u * 1024u);
                }
                image.failed = true;
            } else if (info.media_type == "image/png") {
                png_image png{};
                png.version = PNG_IMAGE_VERSION;
                if (png_image_begin_read_from_memory(
                        &png, bytes->data(), bytes->size())) {
                    png.format = PNG_FORMAT_RGBA;
                    image.width = png.width;
                    image.height = png.height;
                    image.pixels.resize(PNG_IMAGE_SIZE(png));
                    if (!png_image_finish_read(
                            &png, nullptr, image.pixels.data(), 0,
                            nullptr)) {
                        image.failed = true;
                        image.pixels.clear();
                    }
                    png_image_free(&png);
                } else {
                    image.failed = true;
                }
            } else if (info.media_type == "image/bgra8" &&
                       info.width > 0 && info.height > 0 &&
                       info.stride >= info.width * 4 &&
                       bytes->size() >=
                           static_cast<std::size_t>(info.stride) *
                               static_cast<std::size_t>(info.height)) {
                image.width = static_cast<std::uint32_t>(info.width);
                image.height = static_cast<std::uint32_t>(info.height);
                image.pixels.resize(
                    static_cast<std::size_t>(image.width) *
                    image.height * 4u);
                for (int y = 0; y < info.height; ++y) {
                    const auto *src =
                        reinterpret_cast<const std::uint8_t *>(
                            bytes->data() +
                            static_cast<std::size_t>(y) *
                                static_cast<std::size_t>(info.stride));
                    auto *dst =
                        image.pixels.data() +
                        static_cast<std::size_t>(y) * image.width * 4u;
                    for (int x = 0; x < info.width; ++x) {
                        dst[0] = src[2];
                        dst[1] = src[1];
                        dst[2] = src[0];
                        dst[3] = 255;
                        src += 4;
                        dst += 4;
                    }
                }
            } else {
                image.failed = true;
            }
        }
        if (decoded_image_cache_.size() >= 8) {
            const std::string oldest =
                decoded_image_cache_.begin()->first;
            decoded_image_cache_.erase(decoded_image_cache_.begin());
            image_texture_cache_.erase(oldest);
        }
        auto inserted = decoded_image_cache_.emplace(
            info.artifact_id, std::move(image));
        return inserted.first->second.failed
                   ? nullptr
                   : &inserted.first->second;
    }

    libliui::core::Texture *texture_for(libliui::core::Canvas &base,
                                        const ImageThumbInfo &info,
                                        const DecodedImage &image) {
        const auto found =
            image_texture_cache_.find(info.artifact_id);
        if (found != image_texture_cache_.end()) {
            return &found->second;
        }
        auto created = base.create_texture(image.width, image.height,
                                           image.pixels, 0);
        if (!created) {
            return nullptr;
        }
        auto inserted = image_texture_cache_.emplace(
            info.artifact_id, std::move(*created));
        return &inserted.first->second;
    }

    static void draw_entry_image_overlay(
        void *userdata, libliui::ui::Canvas &canvas,
        const Rect &entry_rect,
        const EntryViewCache::CachedDocument &document,
        float caption_line_height) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || !document.image_thumb) {
            return;
        }
        const ImageThumbInfo &info = *document.image_thumb;
        const DecodedImage *image = app->decoded_image_for(info);
        if (image == nullptr || image->width == 0 ||
            image->height == 0) {
            return;
        }
        libliui::core::Canvas &base = canvas.base();
        libliui::core::Texture *texture =
            app->texture_for(base, info, *image);
        if (texture == nullptr) {
            return;
        }
        constexpr float thumb_pad_y = 70.0f;
        constexpr float spacing_after = 8.0f;
        const float reserved =
            caption_line_height + 2.0f * thumb_pad_y;
        const float area_left = entry_rect.x + 16.0f;
        const float area_width =
            std::max(16.0f, entry_rect.width - 32.0f);
        const float area_top = entry_rect.y + entry_rect.height -
                               spacing_after - reserved + 4.0f;
        const float area_height =
            std::max(16.0f, reserved - 8.0f);
        float draw_height = std::min(area_height, 132.0f);
        float draw_width =
            draw_height * static_cast<float>(image->width) /
            static_cast<float>(image->height);
        if (draw_width > area_width) {
            draw_width = area_width;
            draw_height =
                draw_width * static_cast<float>(image->height) /
                static_cast<float>(image->width);
        }
        const Rect rect{
            area_left + (area_width - draw_width) * 0.5f,
            area_top + (area_height - draw_height) * 0.5f,
            draw_width, draw_height};
        (void)canvas.fill(rect, 6.0f, ThemeColor::fill);
        const auto drawn = base.draw_texture(
            rect, *texture,
            libliui::core::Color{1.0f, 1.0f, 1.0f, 1.0f}, 6.0f,
            0.0f);
        if (!drawn) {
            app->image_texture_cache_.erase(info.artifact_id);
        }
    }
    bool conversation_scroll_to_bottom_ = true;
    bool conversation_follow_live_ = false;
    bool system_scroll_to_bottom_ = false;
    std::optional<std::string> approval_command_;
    // Approval options chosen from the modal: approve everything left in this
    // turn, or remember exact commands for this session (both guarded by
    // approval_mutex_).
    bool turn_allow_all_approvals_ = false;
    std::set<std::string> trusted_approval_commands_;
    std::optional<jing::UserQuestion> pending_question_;
    std::optional<TextEdit> question_edit_;
    bool jobs_panel_open_ = false;
    std::vector<jing::Agent::ShellJobInfo> jobs_snapshot_;
    std::vector<jing::JobInfo> backup_jobs_snapshot_;
    bool memory_panel_open_ = false;
    std::vector<jing::MemoryNote> memory_notes_snapshot_;
    std::vector<jing::SessionTodoItem> todo_snapshot_;
    bool operations_panel_open_ = false;
    std::vector<jing::Operation> operations_snapshot_;
    bool archive_panel_open_ = false;
    std::vector<jing::SessionSummary> archive_sessions_snapshot_;
    jing::StorageStats archive_stats_;
    std::optional<jing::Goal> goal_;
    std::thread worker_;
    std::shared_ptr<AgentWorkerState> worker_state_;
    std::function<std::unique_ptr<jing::Agent>(
        std::shared_ptr<SessionTag>)>
        agent_factory;
    std::shared_ptr<SessionTag> agent_tag;
    std::vector<std::unique_ptr<BackgroundTurn>> background_turns_;
    std::string last_background_reply_;
    std::jthread agency_pump_;
    std::jthread timer_pump_;
    std::mutex timer_pump_mutex_;
    std::condition_variable_any timer_pump_cv_;
    libliui_desktop_session *desktop_session_ = nullptr;
    mutable std::recursive_mutex desktop_session_mutex_;
    std::mutex desktop_frame_artifact_mutex_;
    struct DesktopOcrCacheEntry {
        std::uint64_t generation = 0;
        std::uint64_t frame_hash = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::string languages;
        std::string text;
    };
    std::atomic<std::uint64_t> desktop_session_generation_{0};
    std::mutex desktop_ocr_cache_mutex_;
    std::deque<DesktopOcrCacheEntry> desktop_ocr_cache_;
    std::uint64_t desktop_last_frame_hash_ = 0;
    std::uint64_t desktop_last_frame_hash_generation_ = 0;
    std::atomic<std::uint64_t> desktop_ocr_cache_hits_{0};
    std::atomic<std::uint64_t> desktop_ocr_cache_misses_{0};
    std::atomic<std::uint64_t> desktop_frame_changed_count_{0};
    std::atomic<std::uint64_t> desktop_frame_unchanged_count_{0};
    std::atomic<std::uint64_t> tool_result_preview_count_{0};
    std::atomic<std::uint64_t> tool_result_preview_chars_saved_{0};
    std::uint32_t last_desktop_state_ = 0;
    std::atomic<std::uint32_t> desktop_public_state_{
        LIBLIUI_DESKTOP_SESSION_CLOSED};
    std::atomic<std::uint32_t> desktop_public_granted_{0};
    libliui_tray *tray_ = nullptr;
    std::atomic<bool> tray_available_{false};
    std::atomic<bool> tray_notification_sent_{false};
    std::jthread tray_notification_thread_;
    std::atomic<bool> window_minimized_{false};
    std::atomic<bool> window_active_{false};
    std::atomic<bool> agent_hidden_window_{false};
    std::atomic<bool> tray_restore_requested_{false};
    std::atomic<bool> tray_toggle_requested_{false};
    std::atomic<bool> tray_exit_requested_{false};
    std::atomic<bool> tray_exit_confirmation_pending_{false};
    std::atomic<int> window_action_request_{
        static_cast<int>(AgentWindowAction::none)};
    std::atomic<int> window_action_result_{
        static_cast<int>(AgentWindowResult::pending)};
    std::mutex window_action_mutex_;
    std::condition_variable window_action_cv_;
    std::jthread account_thread_;
    std::atomic_bool account_busy_{false};
    std::mutex account_state_mutex_;
    std::string account_error_;
    std::jthread path_picker_thread_;
    std::atomic_bool path_picker_busy_{false};
    std::mutex path_picker_mutex_;
    std::optional<PathPickerResult> path_picker_result_;
    std::jthread git_backup_thread_;
    std::atomic_bool git_backup_busy_{false};
    std::mutex git_backup_mutex_;
    std::optional<GitBackupOutcome> git_backup_result_;
    std::string backup_note_;
    std::string helper_auth_note_;
    std::jthread snapshot_thread_;
    std::atomic_bool snapshot_busy_{false};
    std::mutex snapshot_mutex_;
    std::optional<SnapshotOutcome> snapshot_result_;
    std::string snapshot_note_;
    std::string snapshot_delete_pending_;
    std::optional<jing::BackupInfo> recovery_backup_;
    std::vector<jing::RecoveryFile> recovery_files_;
    std::vector<char> recovery_selected_;
    std::size_t recovery_scroll_ = 0;
    std::string recovery_note_;
    std::jthread recovery_thread_;
    std::atomic_bool recovery_busy_{false};
    std::mutex recovery_mutex_;
    std::optional<RecoveryOutcome> recovery_result_;
    std::uint64_t recovery_operation_counter_ = 0;
    std::jthread state_backup_thread_;
    std::atomic_bool state_backup_busy_{false};
    std::mutex state_backup_mutex_;
    std::optional<StateBackupOutcome> state_backup_result_;
    std::string state_backup_note_;
    bool model_menu_open_ = false;
    bool permission_menu_open_ = false;
    bool account_panel_open_ = false;
    SettingsTab settings_tab_ = SettingsTab::account;
    // "" means the local machine; otherwise the name of a host entry in
    // app_settings.remote_hosts that shell / fs_* run against.
    std::string active_host_name_;
    std::string window_description_;
    // Remote session client mode: the window is a client of a
    // `libliui_jing --mode rpc` server on another host; session_store is a
    // local mirror of that server's sessions and agent is unused.
    bool remote_session_ = false;
    bool remote_local_daemon_ = false;
    bool remote_enabled_cache_ = false;
    std::string remote_host_;
    std::string remote_client_label_;
    // Prompts this window already appended locally (non-busy send): the
    // server's queued_message broadcast for the same text is skipped so the
    // user entry is not shown twice.
    std::vector<std::string> remote_inflight_msg_ids_;
    std::uint64_t remote_msg_seq_ = 0;
    // Session the server switched to while this window still had a local
    // turn marked busy; applied as soon as the window is idle again.
    std::string remote_pending_session_;
    bool remote_link_closed_ = false;
    std::shared_ptr<RemoteSessionLink> remote_link_;
    std::mutex remote_events_mutex_;
    std::deque<nlohmann::json> remote_events_;
    bool remote_approval_pending_ = false;
    bool remote_question_pending_ = false;
    // request id of the in-flight `settings.set` sent to the server, 0 when
    // none; its response/state echo updates the displayed settings.
    long long remote_settings_request_id_ = 0;
    long long remote_compact_request_id_ = 0;
    std::map<long long, std::string> remote_artifact_requests_;
    std::set<std::string> remote_artifact_inflight_;
    long long remote_artifact_expand_request_ = 0;
    std::uint64_t remote_artifact_expand_entry_ = 0;
    std::vector<RemoteHostConfig> remote_hosts_cache_;
    std::vector<Entry> live_conversation_entries_;
    std::string live_assistant_;
    std::uint64_t live_entries_generation_ = 0;
    std::uint64_t live_assistant_generation_ = 0;
    std::uint64_t live_refresh_generation_ = 0;
    std::size_t live_refresh_bytes_ = 0;
    std::chrono::steady_clock::time_point live_refresh_at_{};
    bool live_refresh_ready_ = false;
    std::atomic<std::int64_t> live_refresh_due_unix_ms_{0};
    std::string last_assistant_reply_;
    std::string turn_process_log_;
    std::vector<std::string> turn_process_labels_;
    bool context_usage_valid_ = false;
    std::uint64_t context_tokens_ = 0;
    std::uint64_t context_window_tokens_ = 0;
    struct DeleteSessionConfirmation {
        std::string id;
        std::string title;
        std::size_t tree_count = 1;
    };
    std::optional<DeleteSessionConfirmation> delete_session_pending_;
    bool session_context_menu_open_ = false;
    std::string session_context_menu_id_;
    bool session_context_menu_archived_ = false;
    float session_context_menu_x_ = 0.0f;
    float session_context_menu_y_ = 0.0f;
    TextContextMenuTarget text_context_menu_target_ =
        TextContextMenuTarget::none;
    float text_context_menu_x_ = 0.0f;
    float text_context_menu_y_ = 0.0f;
    std::uint64_t text_context_menu_branch_entry_ = 0;
    std::uint64_t text_context_menu_entry_id_ = 0;
    bool rename_session_dialog_open_ = false;
    std::string rename_session_id_;
    Rect rename_caret_rect_{};
    std::optional<TextEdit> rename_edit_;
    TextSelection text_selection_;
    bool text_selection_dragging_ = false;
    std::unique_ptr<DocumentHitTester> hit_tester_;

    libliui_agency_host *host_ = nullptr;
    libliui_agency_world *world_ = nullptr;
    std::size_t published_entry_count_ = 0;
    std::vector<std::string> published_message_ids_;
    std::set<std::string> dynamic_world_nodes_;
    bool world_dirty_ = true;

    std::mutex queue_mutex_;
    std::deque<QueuedEvent> events_;
    std::mutex approval_mutex_;
    std::condition_variable approval_cv_;
    std::shared_ptr<ApprovalRequestState> approval_active_;
    std::mutex question_mutex_;
    std::condition_variable question_cv_;
    std::shared_ptr<QuestionRequestState> question_active_;
    // UI-thread only: the request currently shown as the question modal.
    std::shared_ptr<QuestionRequestState> question_displayed_;
    std::atomic_bool shutting_down_{false};
};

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
        std::fprintf(stderr, "session store failed: %s\n",
                     opened.error().c_str());
        return 1;
    }
    jing::SessionStore store = std::move(*opened);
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
    (void)store.archive_idle_sessions();
    (void)store.archive_idle_sessions(0, true);
    (void)store.retain_artifacts(
        std::vector<std::string_view>{"image/bgra8", "image/png",
                                      "image/jpeg"},
        2);
    {
        std::string workspace_error;
        if (!apply_workspace_root(settings, store, &workspace_error)) {
            std::fprintf(stderr, "workspace failed: %s\n",
                         workspace_error.c_str());
            return 1;
        }
        append_workspace_guidance(settings, store);
    }
    (void)jing::prune_state_backups_json(store);
    (void)jing::retain_git_history_json(
        store, make_backup_agent_config(store, settings.workspace_root));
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
    settings.before_tool =
        [&](std::string_view tool, std::string_view arguments,
            std::string_view call_id) {
        (void)jing::operation_checkpoint_json(
            store,
            make_backup_agent_config(store,
                                     settings.workspace_root),
            tool, arguments, call_id);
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
    std::atomic<bool> shutting_down{false};
    // 会话锁：正在运行回合的客户端。身份用不可复用的 generation（客户端
    // 断线后 id/label 会被回收复用，不能拿来判断“是不是同一个客户端”），
    // label 只用于显示。空闲时 generation 为 0。
    // 回合 worker 线程（审批请求路由）和主循环（锁检查/转交）都会碰它，
    // 用 mutex 保护；owner_mutex 只包着这一小段状态读写。
    std::mutex owner_mutex;
    std::string turn_owner_label;
    std::uint64_t turn_owner_generation = 0;
    auto owner_snapshot = [&]() -> std::string {
        std::lock_guard lock(owner_mutex);
        return turn_owner_label;
    };
    auto owner_generation_snapshot = [&]() -> std::uint64_t {
        std::lock_guard lock(owner_mutex);
        return turn_owner_generation;
    };
    auto set_owner = [&](std::uint64_t generation, std::string label) {
        std::lock_guard lock(owner_mutex);
        turn_owner_generation = generation;
        turn_owner_label = std::move(label);
    };
    SshTunnel host_tunnel;
    std::thread worker;
    std::mutex approval_mutex;
    std::condition_variable approval_cv;
    bool approval_pending = false;
    bool approval_decided = false;
    bool approval_granted = false;
    std::string approval_command;
    std::mutex question_mutex;
    std::condition_variable question_cv;
    bool question_pending = false;
    bool question_answered = false;
    bool question_skipped = false;
    std::string question_selected;
    std::string question_free_text;
    nlohmann::json question_request_json = nlohmann::json::object();
    auto delta_callback =
        [&](jing::ModelDeltaKind kind, std::string_view text) {
            std::string event = "assistant_delta";
            if (kind == jing::ModelDeltaKind::reasoning) {
                event = "reasoning_delta";
            } else if (kind == jing::ModelDeltaKind::tool_call) {
                event = "tool_call_delta";
            } else if (kind == jing::ModelDeltaKind::server_tool) {
                event = "server_tool";
            }
            emit({{"type", rpcmsg::kTypeEvent},
                  {"event", event},
                  {"title", "景"},
                  {"text", std::string(text)}});
        };
    std::unique_ptr<jing::Agent> agent;
    auto model = [&](const nlohmann::json &request)
        -> std::expected<nlohmann::json, std::string> {
        jing::app::ModelBridgeOptions bridge_opts;
        bridge_opts.agent_getter = [&agent] { return agent.get(); };
        bridge_opts.auth_mode_getter = [&store] {
            return store.app_setting("deepseek_auth_mode").value_or("auto");
        };
        return jing::app::run_bridge_model(settings, request, account.get(),
                                           bridge_opts, delta_callback);
    };
    auto approval = [&](std::string_view command) -> bool {
        {
            std::lock_guard lock(approval_mutex);
            if (shutting_down.load() ||
                (agent && agent->stop_requested())) {
                return false;
            }
            approval_command = std::string(command);
            approval_pending = true;
            approval_decided = false;
            approval_granted = false;
        }
        {
            std::shared_ptr<RpcClientConn> owner;
            {
                const std::uint64_t owner_generation =
                    owner_generation_snapshot();
                std::lock_guard lock(hub->mutex);
                for (const auto &client : hub->clients) {
                    if (client && owner_generation != 0 &&
                        client->generation == owner_generation) {
                        owner = client;
                        break;
                    }
                }
            }
            const nlohmann::json request =
                rpcmsg::encode_approval_request(approval_command);
            if (owner) {
                emit_to(owner, request);
            } else {
                emit(request);
            }
        }
        std::unique_lock lock(approval_mutex);
        if (shutting_down.load() ||
            (agent && agent->stop_requested())) {
            approval_pending = false;
            return false;
        }
        approval_cv.wait(lock, [&] {
            return approval_decided || shutting_down.load() ||
                   (agent && agent->stop_requested());
        });
        const bool allowed =
            approval_granted && !shutting_down.load() &&
            !(agent && agent->stop_requested());
        approval_pending = false;
        return allowed;
    };
    auto question = [&](const jing::UserQuestion &value)
        -> std::optional<jing::UserQuestionAnswer> {
        {
            std::lock_guard lock(question_mutex);
            if (shutting_down.load() ||
                (agent && agent->stop_requested())) {
                return std::nullopt;
            }
            question_pending = true;
            question_answered = false;
            question_skipped = false;
            question_selected.clear();
            question_free_text.clear();
        }
        nlohmann::json options = nlohmann::json::array();
        for (const auto &option : value.options) {
            options.push_back(nlohmann::json{
                {"label", option.label},
                {"description", option.description}});
        }
        const nlohmann::json question_payload = {
            {"header", value.header},
            {"question", value.question},
            {"options", std::move(options)},
            {"allow_free_text", value.allow_free_text}};
        const nlohmann::json request =
            rpcmsg::encode_question_request(question_payload);
        {
            std::lock_guard lock(question_mutex);
            question_request_json = request;
        }
        {
            std::shared_ptr<RpcClientConn> owner;
            {
                const std::uint64_t owner_generation =
                    owner_generation_snapshot();
                std::lock_guard lock(hub->mutex);
                for (const auto &client : hub->clients) {
                    if (client && owner_generation != 0 &&
                        client->generation == owner_generation) {
                        owner = client;
                        break;
                    }
                }
            }
            if (owner) {
                emit_to(owner, request);
            } else {
                emit(request);
            }
        }
        std::unique_lock lock(question_mutex);
        if (shutting_down.load() ||
            (agent && agent->stop_requested())) {
            question_pending = false;
            question_request_json = nlohmann::json::object();
            return std::nullopt;
        }
        question_cv.wait(lock, [&] {
            return question_answered || shutting_down.load() ||
                   (agent && agent->stop_requested());
        });
        question_pending = false;
        question_request_json = nlohmann::json::object();
        if (shutting_down.load() ||
            (agent && agent->stop_requested()) || question_skipped) {
            return std::nullopt;
        }
        jing::UserQuestionAnswer answer;
        answer.skipped = false;
        answer.selected = question_selected;
        answer.text = question_free_text;
        return answer;
    };
    auto event = [&](const jing::AgentEvent &value) {
        {
            switch (value.kind) {
                case jing::AgentEventKind::assistant_message:
                    (void)store.append(jing::Entry::Channel::conversation,
                                       jing::Entry::Kind::assistant,
                                       "景", value.text);
                    break;
                case jing::AgentEventKind::tool_call: {
                    const std::uint64_t entry_seq =
                        store.append(jing::Entry::Channel::system,
                                     jing::Entry::Kind::tool,
                                     value.title, value.text);
                    if (entry_seq != 0 && !value.call_id.empty()) {
                        std::error_code cwd_error;
                        const auto cwd =
                            std::filesystem::current_path(cwd_error);
                        (void)store.begin_operation(
                            value.call_id, value.title,
                            operation_command_from_arguments(value.text),
                            value.text,
                            settings.workspace_root.string(),
                            cwd_error ? std::string{} : cwd.string(),
                            entry_seq, settings.exec_host);
                    }
                    break;
                }
                case jing::AgentEventKind::tool_result: {
                    const std::uint64_t entry_seq =
                        store.append(jing::Entry::Channel::system,
                                     jing::Entry::Kind::tool,
                                     value.title + " · 结果",
                                     value.text);
                    if (entry_seq != 0 && !value.call_id.empty()) {
                        (void)store.finish_operation(
                            value.call_id, entry_seq,
                            operation_pid_from_text(value.text));
                    }
                    break;
                }
                case jing::AgentEventKind::tool_output:
                    (void)store.append(jing::Entry::Channel::system,
                                       jing::Entry::Kind::tool,
                                       value.title == "stderr"
                                           ? "shell · stderr"
                                           : "shell · stdout",
                                       value.text);
                    break;
                case jing::AgentEventKind::queued_message: {
                    const std::uint64_t entry_seq =
                        store.append(jing::Entry::Channel::conversation,
                                     jing::Entry::Kind::user, "你",
                                     value.text);
                    if (value.history.is_array() && entry_seq != 0) {
                        (void)store.save_user_checkpoint(
                            entry_seq, value.history);
                    }
                    break;
                }
                case jing::AgentEventKind::turn_cancelled:
                    (void)store.append(jing::Entry::Channel::system,
                                       jing::Entry::Kind::process,
                                       "控制 · 停止", value.text);
                    break;
                case jing::AgentEventKind::server_tool:
                    (void)store.append(jing::Entry::Channel::system,
                                       jing::Entry::Kind::process,
                                       "联网检索", value.text);
                    break;
                case jing::AgentEventKind::job_finished:
                    (void)store.append(jing::Entry::Channel::system,
                                       jing::Entry::Kind::tool,
                                       "shell · 后台完成", value.text);
                    break;
                case jing::AgentEventKind::error:
                    (void)store.append(jing::Entry::Channel::conversation,
                                       jing::Entry::Kind::error, "注意",
                                       value.text);
                    break;
                case jing::AgentEventKind::compaction:
                    (void)store.append(jing::Entry::Channel::system,
                                       jing::Entry::Kind::process,
                                       "上下文 · 压缩", value.text);
                    (void)store.set_prompt_tokens(0);
                    break;
                case jing::AgentEventKind::usage:
                {
                    try {
                        const nlohmann::json usage =
                            nlohmann::json::parse(value.text);
                        if (usage.is_object() &&
                            usage.contains("prompt_tokens") &&
                            usage["prompt_tokens"].is_number_integer()) {
                            const std::int64_t prompt =
                                usage["prompt_tokens"]
                                    .get<std::int64_t>();
                            if (prompt >= 0) {
                                (void)store.set_prompt_tokens(
                                    static_cast<std::uint64_t>(prompt));
                            }
                        }
                    } catch (...) {
                    }
                    break;
                }
                case jing::AgentEventKind::model_retry:
                    (void)store.append(jing::Entry::Channel::system,
                                       jing::Entry::Kind::process,
                                       "模型 · 重试", value.text);
                    break;
                case jing::AgentEventKind::turn_finished:
                    (void)store.save_agent_history();
                    (void)store.archive_idle_sessions();
                    (void)store.archive_idle_sessions(0, true);
                    running.store(false);
                    break;
                default:
                    break;
            }
        }
        nlohmann::json event_payload = {
            {"type", rpcmsg::kTypeEvent},
            {"event", rpc_event_name(value.kind)},
            {"title", value.title},
            {"text", value.text},
        };
        if (!value.call_id.empty()) {
            event_payload["call_id"] = value.call_id;
        }
        emit(event_payload);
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
    settings.timer_load = [&store]() -> std::string {
        return store.app_setting(
                        "session_timers:" + store.current_id())
            .value_or("");
    };
    settings.timer_save =
        [&store](std::string_view value) -> bool {
        return store.set_app_setting(
            "session_timers:" + store.current_id(), value);
    };
    settings.native_title = [&store](std::string_view title) {
        if (store.has_current()) {
            (void)store.rename_session(store.current_id(), title);
        }
    };
    agent = std::make_unique<jing::Agent>(
        settings, model, approval, event, current_shell, question);
    (void)agent->set_history(store.agent_history());
    auto apply_session_settings = [&]() {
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
        settings.provider =
            is_kimi_model(model_name) ? "kimi" : "deepseek";
        settings.permission_mode =
            permission.value_or(base_permission);
        agent->set_model(settings.model);
        agent->set_reasoning_effort(settings.reasoning_effort);
        agent->set_provider(settings.provider);
        agent->set_kimi_api_key(settings.kimi_api_key);
        agent->set_permission_mode(settings.permission_mode);
        agent->set_history(store.agent_history());
        agent->set_last_prompt_tokens(
            store.prompt_tokens_setting());
        agent->reload_timers();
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
        {
            std::lock_guard lock(approval_mutex);
            if (approval_pending) {
                approval_decided = true;
                approval_granted = false;
            }
        }
        approval_cv.notify_all();
        {
            std::lock_guard lock(question_mutex);
            if (question_pending) {
                question_answered = true;
                question_skipped = true;
            }
        }
        question_cv.notify_all();
        if (running.load()) {
            agent->stop_all_shells();
            agent->cancel();
        }
        if (worker.joinable()) {
            worker.join();
        }
        (void)store.save_agent_history();
    };
    struct QueuedPrompt {
        std::shared_ptr<RpcClientConn> client;
        std::string label;
        std::uint64_t generation = 0;
        std::string text;
        std::string client_msg_id;
        std::vector<jing::AgentMediaDescriptor> media;
        std::string file_path;
        std::string file_purpose = "auto";
    };
    std::deque<QueuedPrompt> queued_prompts;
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
        const bool is_running = running.load();
        nlohmann::json payload;
        {
            payload = {
                {"type", rpcmsg::kTypeState},
                {"busy", is_running},
                {"lock_owner", is_running ? owner_snapshot()
                                          : std::string()},
                {"queued", queued_prompts.size()},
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
    auto spawn_turn_worker = [&](const std::string &text,
                                 std::vector<jing::AgentMediaDescriptor> media,
                                 const std::string file_path = std::string{},
                                 const std::string file_purpose = std::string("auto")) {
        worker = std::thread([&, text, media = std::move(media), file_path, file_purpose]() mutable {
            try {
                bool proceed = true;
                if (!file_path.empty()) {
                    auto doc_md = agent->prepare_document_media(file_path, file_purpose);
                    if (!doc_md.has_value()) {
                        emit({{"type", rpcmsg::kTypeEvent},
                              {"event", rpcmsg::kEventError},
                              {"title", "文档解析失败"},
                              {"text", doc_md.error()}});
                        emit({{"type", rpcmsg::kTypeEvent},
                              {"event", rpcmsg::kEventTurnFinished},
                              {"title", "景"},
                              {"text", ""}});
                        proceed = false;
                    } else {
                        media.push_back(std::move(*doc_md));
                    }
                }
                if (proceed) {
                    (void)agent->run_turn_with_media(text, std::move(media));
                }
            } catch (const std::exception &error) {
                emit({{"type", rpcmsg::kTypeEvent},
                      {"event", rpcmsg::kEventError},
                      {"title", "景"},
                      {"text", std::string("内部错误: ") +
                                   error.what()}});
            } catch (...) {
                emit({{"type", rpcmsg::kTypeEvent},
                      {"event", rpcmsg::kEventError},
                      {"title", "景"},
                      {"text", "内部错误"}});
            }
            running.store(false);
            {
                std::lock_guard lock(hub->mutex);
                RpcClientEvent wake;
                wake.wake = true;
                hub->events.push_back(std::move(wake));
            }
            hub->cv.notify_all();
        });
    };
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

    auto any_client_left = [&]() {
        std::lock_guard lock(hub->mutex);
        return !hub->clients.empty();
    };
    auto drop_queue_for_dead_clients = [&]() {
        queued_prompts.erase(
            std::remove_if(queued_prompts.begin(), queued_prompts.end(),
                           [&](const QueuedPrompt &queued) {
                               return !queued.client ||
                                      !queued.client->alive.load();
                           }),
            queued_prompts.end());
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
        emit_to(successor,
                {{"type", rpcmsg::kTypeEvent},
                 {"event", rpcmsg::kEventError},
                 {"title", "景"},
                 {"text", "客户端 " + left_label +
                              " 已断开，会话锁已转交给你"
                              "（可发 abort 停止当前回合）"}});
        bool pending = false;
        std::string pending_command;
        {
            std::lock_guard lock(approval_mutex);
            pending = approval_pending;
            pending_command = approval_command;
        }
        if (pending) {
            emit_to(successor,
                    rpcmsg::encode_approval_request(pending_command));
        }
    };

    // 后台线程（host.select 的 ssh 隧道/环境探测、session.export 的导出
    // 写盘）不阻塞主循环；完成后把收尾工作 post 回主循环线程执行。
    std::mutex background_mutex;
    std::vector<std::thread> background_threads;
    auto spawn_background = [&](std::function<void()> work) {
        std::lock_guard lock(background_mutex);
        background_threads.emplace_back([work = std::move(work)]() mutable {
            work();
        });
    };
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

    auto maybe_fire_timer = [&]() -> bool {
        if (running.load() || host_select_in_progress ||
            !queued_prompts.empty() || !agent) {
            return false;
        }
        auto timer = agent->take_due_timer(main_now_unix_ms());
        if (!timer) {
            return false;
        }
        if (worker.joinable()) {
            worker.join();
        }
        const std::string wish =
            "【定时触发 " + timer->id + "】" + timer->prompt;
        (void)store.append(jing::Entry::Channel::conversation,
                           jing::Entry::Kind::process, "定时 · 触发",
                           wish);
        set_owner(0, "timer");
        running.store(true);
        emit({{"type", rpcmsg::kTypeEvent},
              {"event", rpcmsg::kEventTimerFired},
              {"title", "定时"},
              {"text", wish}});
        broadcast_state();
        spawn_turn_worker(wish, {});
        return true;
    };

    for (;;) {
        RpcClientEvent item;
        bool has_item = false;
        {
            std::unique_lock lock(hub->mutex);
            const auto next_due =
                (!running.load() && !host_select_in_progress &&
                 queued_prompts.empty() && agent)
                    ? agent->next_timer_due_unix_ms()
                    : std::nullopt;
            if (next_due) {
                const auto due_time =
                    std::chrono::system_clock::time_point(
                        std::chrono::milliseconds(*next_due));
                if (due_time >
                    std::chrono::system_clock::now()) {
                    hub->cv.wait_until(
                        lock, due_time,
                        [&] { return !hub->events.empty(); });
                }
            } else {
                hub->cv.wait(lock, [&] {
                    return !hub->events.empty();
                });
            }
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
            if (maybe_fire_timer()) {
                continue;
            }
            continue;
        }
        if (item.task) {
            item.task();
            continue;
        }
        if (item.connected && item.client &&
            item.client->alive.load()) {
            std::string pending_command;
            bool has_approval = false;
            {
                std::lock_guard lock(approval_mutex);
                has_approval = approval_pending;
                if (has_approval) {
                    pending_command = approval_command;
                }
            }
            if (has_approval) {
                emit_to(item.client,
                        rpcmsg::encode_approval_request(pending_command));
            }
            nlohmann::json pending_question;
            bool has_question = false;
            {
                std::lock_guard lock(question_mutex);
                if (question_pending &&
                    question_request_json.is_object()) {
                    pending_question = question_request_json;
                    has_question = true;
                }
            }
            if (has_question) {
                emit_to(item.client, pending_question);
            }
            continue;
        }
        if (item.wake) {
            // 回合结束：把被锁定时排队的其它客户端 prompt 依次放行
            while (!running.load() && !queued_prompts.empty()) {
                QueuedPrompt next = std::move(queued_prompts.front());
                queued_prompts.pop_front();
                if (!next.client || !next.client->alive.load()) {
                    continue;
                }
                if (worker.joinable()) {
                    worker.join();
                }
                const std::uint64_t entry_id =
                    store.append(jing::Entry::Channel::conversation,
                                 jing::Entry::Kind::user, "你",
                                 next.text);
                if (entry_id == 0) {
                    continue;
                }
                if (!next.media.empty()) {
                    (void)store.set_entry_artifact(
                        store.current_id(), entry_id, next.media.front().artifact_id);
                }
                (void)store.save_user_checkpoint(entry_id,
                                                 agent->history());
                if (account) {
                    agent->set_account_token(account->token());
                }
                set_owner(next.generation, next.label);
                running.store(true);
                nlohmann::json released = {
                    {"type", rpcmsg::kTypeEvent},
                    {"event", rpcmsg::kEventQueuedMessage},
                    {"title", "景"},
                    {"text", next.text}};
                if (!next.client_msg_id.empty()) {
                    released["client_msg_id"] = next.client_msg_id;
                }
                emit(released);
                spawn_turn_worker(next.text, std::move(next.media),
                                  next.file_path, next.file_purpose);
                break;
            }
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
                if (running.load()) {
                    stop_worker();
                    running.store(false);
                    set_owner(0, std::string());
                }
                broadcast_state();
                continue;
            }
            if (was_owner && running.load()) {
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
        const std::string requester_label =
            current_client ? current_client->label : std::string();
        const std::uint64_t requester_generation =
            current_client ? current_client->generation : 0;
        const std::string owner_now = owner_snapshot();
        const std::uint64_t owner_generation_now =
            owner_generation_snapshot();
        bool pending_approval_waiting = false;
        {
            std::lock_guard lock(approval_mutex);
            pending_approval_waiting = approval_pending;
        }
        bool pending_question_waiting = false;
        {
            std::lock_guard lock(question_mutex);
            pending_question_waiting = question_pending;
        }
        // A client that joined mid-turn received the replayed modal; let it
        // answer a pending approval/question even if it is not the lock
        // owner. Other writes from locked-out clients stay rejected.
        const bool answers_pending =
            (type == rpcmsg::kCmdApproval && pending_approval_waiting) ||
            (type == rpcmsg::kCmdQuestion && pending_question_waiting);
        if (running.load() && owner_generation_now != 0 &&
            requester_generation != owner_generation_now &&
            !answers_pending &&
            type != "prompt" &&
            type != "shutdown" && type != "get_state" &&
            type != "session.list" && type != "session.entries" &&
            type != "artifact.read" && type != "host.list") {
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
            if (running.load() || !queued_prompts.empty()) {
                if (!running.load() ||
                    (owner_generation_now != 0 &&
                     requester_generation != owner_generation_now)) {
                    if (queued_prompts.size() >= kMaxQueuedPrompts) {
                        const std::string message =
                            "排队已满（最多 " +
                            std::to_string(kMaxQueuedPrompts) +
                            " 条），等当前回合和排队结束后再试";
                        response(id, false, nlohmann::json::object(),
                                 message);
                        emit_to(current_client,
                                {{"type", rpcmsg::kTypeEvent}, {"event", rpcmsg::kEventError},
                                 {"title", "景"}, {"text", message}});
                        continue;
                    }
                    std::size_t own_queued = 0;
                    for (const QueuedPrompt &pending : queued_prompts) {
                        if (pending.client == current_client) {
                            ++own_queued;
                        }
                    }
                    if (own_queued >= kMaxQueuedPromptsPerClient) {
                        const std::string message =
                            "该客户端排队已满（最多 " +
                            std::to_string(
                                kMaxQueuedPromptsPerClient) +
                            " 条），等已有排队执行完再试";
                        response(id, false, nlohmann::json::object(),
                                 message);
                        emit_to(current_client,
                                {{"type", rpcmsg::kTypeEvent}, {"event", rpcmsg::kEventError},
                                 {"title", "景"}, {"text", message}});
                        continue;
                    }
                    // 会话被 A 锁定：B 的 prompt 不并发执行，排队等 A 的回合结束
                    queued_prompts.push_back(QueuedPrompt{
                        current_client, requester_label,
                        requester_generation, text, client_msg_id, media,
                        file_path, file_purpose});
                    const std::string owner =
                        owner_now.empty() ? std::string("其他客户端")
                                          : "客户端 " + owner_now;
                    const std::string message =
                        owner + " 正在工作中（会话已锁定），已排队（第 " +
                        std::to_string(queued_prompts.size()) + " 位）";
                    response(id, false, nlohmann::json::object(), message);
                    emit_to(current_client,
                            {{"type", rpcmsg::kTypeEvent}, {"event", rpcmsg::kEventError},
                             {"title", "景"}, {"text", message}});
                    broadcast_state();
                    continue;
                }
                if (!media.empty()) {
                    response(id, false, nlohmann::json::object(),
                             "当前回合运行中，请等待结束后再发送带图片的消息");
                    continue;
                }
                if (!agent->enqueue_message(text)) {
                    response(id, false, nlohmann::json::object(),
                             "无法追加消息");
                    continue;
                }
                response(id, true, {{"accepted", true},
                                    {"queued", true}});
                continue;
            }
            if (worker.joinable()) {
                worker.join();
            }
            {
                const std::uint64_t entry_id =
                    store.append(jing::Entry::Channel::conversation,
                                 jing::Entry::Kind::user, "你", text);
                if (entry_id == 0) {
                    response(id, false, nlohmann::json::object(),
                             "无法写入用户消息");
                    continue;
                }
                if (!media.empty()) {
                    (void)store.set_entry_artifact(
                        store.current_id(), entry_id, media.front().artifact_id);
                }
                (void)store.save_user_checkpoint(entry_id,
                                                 agent->history());
            }
            if (account) {
                agent->set_account_token(account->token());
            }
            set_owner(requester_generation, requester_label);
            running.store(true);
            nlohmann::json accepted = {{"accepted", true}};
            if (!media.empty()) {
                accepted["image_artifact_id"] = media.front().artifact_id;
            }
            response(id, true, std::move(accepted));
            // 让所有客户端看到这条用户消息（发起方窗口靠 client_msg_id
            // 去重，其它窗口把它显示成“你”的条目）。
            nlohmann::json announced = {
                {"type", rpcmsg::kTypeEvent},
                {"event", rpcmsg::kEventQueuedMessage},
                {"title", "景"},
                {"text", text}};
            if (!client_msg_id.empty()) {
                announced["client_msg_id"] = client_msg_id;
            }
            if (!media.empty()) {
                announced["artifact_id"] = media.front().artifact_id;
            }
            emit(announced);
            broadcast_state();
            broadcast_sessions();
            spawn_turn_worker(text, std::move(media), file_path, file_purpose);
            continue;
        }
        if (type == rpcmsg::kCmdAbort) {
            if (!running.load()) {
                response(id, false, nlohmann::json::object(),
                         "当前没有运行中的回合");
                continue;
            }
            agent->request_abort();
            {
                std::lock_guard lock(approval_mutex);
                if (approval_pending) {
                    approval_decided = true;
                    approval_granted = false;
                }
            }
            approval_cv.notify_all();
            {
                std::lock_guard lock(question_mutex);
                if (question_pending) {
                    question_answered = true;
                    question_skipped = true;
                }
            }
            question_cv.notify_all();
            nlohmann::json queued = nlohmann::json::array();
            for (const std::string &message :
                 agent->take_pending_messages()) {
                queued.push_back(message);
            }
            response(id, true,
                     {{"aborting", true}, {"queued", queued}});
            continue;
        }
        if (type == rpcmsg::kCmdApproval) {
            std::lock_guard lock(approval_mutex);
            if (!approval_pending) {
                response(id, false, nlohmann::json::object(),
                         "没有待处理的审批");
                continue;
            }
            approval_granted = rpcmsg::decode_approval_allow(command);
            approval_decided = true;
            approval_cv.notify_all();
            response(id, true, {{"resolved", true},
                                {"allowed", approval_granted}});
            continue;
        }
        if (type == rpcmsg::kCmdQuestion) {
            std::lock_guard lock(question_mutex);
            if (!question_pending) {
                response(id, false, nlohmann::json::object(),
                         "没有待处理的询问");
                continue;
            }
            rpcmsg::decode_question(command, question_skipped,
                                    question_selected,
                                    question_free_text);
            question_answered = true;
            question_cv.notify_all();
            response(id, true,
                     {{"resolved", true},
                      {"skipped", question_skipped},
                      {"selected", question_selected},
                      {"text", question_free_text}});
            continue;
        }
        if (type == rpcmsg::kCmdCompact) {
            if (running.load() || !queued_prompts.empty()) {
                response(id, false, nlohmann::json::object(),
                         "当前任务运行中，完成后再压缩上下文");
                continue;
            }
            if (!agent) {
                response(id, false, nlohmann::json::object(),
                         "Agent 不可用，无法压缩上下文");
                continue;
            }
            bool compacted = false;
            try {
                compacted = agent->compact_now();
            } catch (const std::exception &error) {
                response(id, false, nlohmann::json::object(),
                         std::string("压缩上下文失败: ") + error.what());
                continue;
            } catch (...) {
                response(id, false, nlohmann::json::object(),
                         "压缩上下文失败");
                continue;
            }
            if (!compacted) {
                response(id, false, nlohmann::json::object(),
                         "没有可压缩的历史（需要至少两条消息且能缩小体积）");
                continue;
            }
            (void)store.save_agent_history();
            response(id, true, {{"compacted", true}});
            continue;
        }
        if (type == rpcmsg::kCmdGetState) {
            bool state_approval_pending = false;
            std::string state_approval_command;
            {
                std::lock_guard lock(approval_mutex);
                state_approval_pending = approval_pending;
                if (state_approval_pending) {
                    state_approval_command = approval_command;
                }
            }
            bool state_question_pending = false;
            {
                std::lock_guard lock(question_mutex);
                state_question_pending = question_pending;
            }
            response(id, true,
                     {{"session_id", store.current_id()},
                      {"title", store.current_title()},
                      {"busy", running.load()},
                      {"client", requester_label},
                      {"lock_owner", running.load()
                                         ? owner_snapshot()
                                         : std::string()},
                      {"mine", running.load() &&
                                   owner_generation_now != 0 &&
                                   requester_generation ==
                                       owner_generation_now},
                      {"queued", queued_prompts.size()},
                      {"model", settings.model},
                      {"reasoning_effort", settings.reasoning_effort},
                      {"permission_mode",
                       std::string(jing::permission_mode_key(
                           settings.permission_mode))},
                      {"approval_pending", state_approval_pending},
                      {"approval_command", state_approval_command},
                      {"question_pending", state_question_pending},
                      {"host", active_host},
                      {"exec_host_kind", settings.exec_host.kind}});
            continue;
        }
        if (type == rpcmsg::kCmdSettingsSet) {
            if (running.load()) {
                response(id, false, nlohmann::json::object(),
                         "当前任务运行中，完成后再修改设置");
                continue;
            }
            std::string next_model = settings.model;
            std::string next_effort = settings.reasoning_effort;
            jing::PermissionMode next_permission =
                settings.permission_mode;
            bool changed = false;
            bool model_changed = false;
            if (command.contains("model")) {
                if (!command["model"].is_string() ||
                    !jing::is_valid_model_id(
                        command["model"].get<std::string>())) {
                    response(id, false, nlohmann::json::object(),
                             "model 必须是合法模型 id（非空、最多 128 字节，仅含字母数字及 _ - . / :）");
                    continue;
                }
                next_model = command["model"].get<std::string>();
                changed = true;
                model_changed = true;
            }
            if (command.contains("reasoning_effort")) {
                if (!command["reasoning_effort"].is_string() ||
                    command["reasoning_effort"].get<std::string>().empty() ||
                    command["reasoning_effort"].get<std::string>().size() >
                        64) {
                    response(id, false, nlohmann::json::object(),
                             "reasoning_effort 必须是非空字符串（最多 64 字节）");
                    continue;
                }
                next_effort =
                    command["reasoning_effort"].get<std::string>();
                changed = true;
                model_changed = true;
            }
            bool web_chat_changed = false;
            bool next_web_chat = settings.web_chat_mode;
            if (command.contains("web_chat_mode")) {
                if (command["web_chat_mode"].is_boolean()) {
                    next_web_chat = command["web_chat_mode"].get<bool>();
                } else if (command["web_chat_mode"].is_string()) {
                    const std::string s = command["web_chat_mode"].get<std::string>();
                    next_web_chat = (s == "on" || s == "true" || s == "1");
                } else {
                    response(id, false, nlohmann::json::object(),
                             "web_chat_mode 必须是布尔值或 on/off");
                    continue;
                }
                changed = true;
                web_chat_changed = true;
            }
            bool permission_changed = false;
            if (command.contains("permission_mode")) {
                if (!command["permission_mode"].is_string()) {
                    response(id, false, nlohmann::json::object(),
                             "permission_mode 必须是字符串");
                    continue;
                }
                const auto parsed = jing::parse_permission_mode(
                    command["permission_mode"].get<std::string>());
                if (!parsed) {
                    response(id, false, nlohmann::json::object(),
                             "未知权限模式（read_only/workspace_write/"
                             "full_access）");
                    continue;
                }
                next_permission = *parsed;
                changed = true;
                permission_changed = true;
            }
            if (!changed) {
                response(id, false, nlohmann::json::object(),
                         "settings.set 需要 permission_mode、model、"
                         "reasoning_effort 或 web_chat_mode");
                continue;
            }
            (void)model_changed;
            (void)permission_changed;
            (void)web_chat_changed;
            const bool ok = store.set_session_settings(
                next_model, next_effort,
                std::string(jing::permission_mode_key(next_permission)));
            if (!ok) {
                response(id, false, nlohmann::json::object(),
                         "无法保存设置");
                continue;
            }
            if (web_chat_changed) {
                (void)store.set_app_setting("web_chat_mode",
                                            next_web_chat ? "on" : "off");
            }
            apply_session_settings();
            settings.web_chat_mode = next_web_chat;
            if (agent) {
                agent->set_web_chat_mode(next_web_chat);
            }
            broadcast_state();
            response(id, true,
                     {{"model", settings.model},
                      {"reasoning_effort", settings.reasoning_effort},
                      {"web_chat_mode", settings.web_chat_mode},
                      {"permission_mode",
                       std::string(jing::permission_mode_key(
                           settings.permission_mode))}});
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
            const auto entries_client = current_client;
            const nlohmann::json entries_reply_id = id;
            spawn_background([&, entries_client, entries_reply_id, wanted,
                              after_seq, limit]() {
                std::string error;
                nlohmann::json data;
                {
                    const std::string target =
                        wanted.empty() ? store.current_id() : wanted;
                    try {
                        data = nlohmann::json::parse(
                            jing::session_read_json(
                                store, target, after_seq, limit));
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
            });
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
            const auto info = store.artifact_info(artifact_id);
            const auto bytes =
                store.read_artifact(artifact_id, offset, max_bytes);
            if (!bytes) {
                response(id, false, nlohmann::json::object(),
                         bytes.error());
                continue;
            }
            nlohmann::json data = {
                {"artifact_id", artifact_id},
                {"offset", offset},
                {"bytes", bytes->size()},
                {"total_bytes",
                 info ? info->size : bytes->size()},
                {"media_type",
                 info ? info->media_type
                      : std::string("application/octet-stream")},
                {"encoding", "base64"},
                {"data_base64", base64_encode_main(*bytes)}};
            response(id, true, std::move(data));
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
            if (running.load()) {
                response(id, false, nlohmann::json::object(),
                         "当前回合仍在运行，不能切换主机");
                continue;
            }
            if (host_select_in_progress) {
                response(id, false, nlohmann::json::object(),
                         "主机切换正在进行中");
                continue;
            }
            if (worker.joinable()) {
                worker.join();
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
            spawn_background([&, host_client, host_reply_id, wanted]() {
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
                    nlohmann::json hello{{"op", "hello"},
                                         {"protocol", "libliui-unix/0.1"}};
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
                    {
                        const nlohmann::json history =
                            store.agent_history();
                        agent = std::make_unique<jing::Agent>(
                            settings, model, approval, event,
                            current_shell, question);
                        (void)agent->set_history(history);
                        agent->set_last_prompt_tokens(
                            store.prompt_tokens_setting());
                    }
                    active_host = wanted;
                    respond_to(host_client, host_reply_id, true,
                               {{"current", active_host},
                                {"exec_host_kind", host_info.kind},
                                {"exec_hostname", host_info.hostname}});
                    broadcast_state();
                });
            });
            continue;
        }
        if (type == rpcmsg::kCmdSessionNew || type == rpcmsg::kCmdSessionOpen ||
            type == rpcmsg::kCmdSessionFork ||
            type == rpcmsg::kCmdSessionForkFrom) {
            if (running.load()) {
                response(id, false, nlohmann::json::object(),
                         "当前回合仍在运行");
                continue;
            }
            std::int64_t entry_seq = 0;
            std::string open_session;
            if (type == rpcmsg::kCmdSessionForkFrom) {
                if (!command.contains("entry_seq") ||
                    !command["entry_seq"].is_number_integer() ||
                    command["entry_seq"].get<std::int64_t>() <= 0) {
                    response(id, false, nlohmann::json::object(),
                             "session.fork_from 需要正整数 entry_seq");
                    continue;
                }
                entry_seq =
                    command["entry_seq"].get<std::int64_t>();
            } else if (type == rpcmsg::kCmdSessionOpen) {
                if (command.contains("session_id") &&
                    command["session_id"].is_string()) {
                    open_session =
                        command["session_id"].get<std::string>();
                } else if (command.contains("id") &&
                           command["id"].is_string()) {
                    open_session =
                        command["id"].get<std::string>();
                }
                if (open_session.empty()) {
                    response(id, false, nlohmann::json::object(),
                             "session.open 需要字符串 session_id");
                    continue;
                }
            }
            if (worker.joinable()) {
                worker.join();
            }
            bool ok = false;
            std::string prefill;
            {
                if (type == rpcmsg::kCmdSessionNew) {
                    ok = store.create_new();
                } else if (type == rpcmsg::kCmdSessionFork) {
                    ok = store.fork_current();
                } else if (type == rpcmsg::kCmdSessionForkFrom) {
                    ok = store.fork_from_entry(
                        static_cast<std::uint64_t>(entry_seq), prefill);
                } else if (type == rpcmsg::kCmdSessionOpen) {
                    ok = store.switch_to(open_session);
                }
                if (ok) {
                    apply_session_settings();
                }
            }
            if (!ok) {
                response(id, false, nlohmann::json::object(),
                         "会话操作失败");
                continue;
            }
            nlohmann::json data = {{"id", store.current_id()},
                                   {"title", store.current_title()}};
            if (type == rpcmsg::kCmdSessionForkFrom) {
                data["prefill"] = prefill;
            }
            response(id, true, std::move(data));
            broadcast_sessions();
            broadcast_state();
            continue;
        }
        if (type == rpcmsg::kCmdSessionExport) {
            // 会话导出 + 写盘放到后台线程：大会话导出时其它客户端
            // 的命令照常响应。
            const auto export_client = current_client;
            const nlohmann::json export_reply_id = id;
            spawn_background([&, export_client, export_reply_id]() {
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
                    current = store.current_id();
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
            });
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
                if (was_owner && running.load()) {
                    hand_off_lock(left_label);
                }
                broadcast_state();
                continue;
            }
            if (headless) {
                // 守护进程不因为最后一个客户端说再见而退出。
                if (running.load()) {
                    stop_worker();
                    running.store(false);
                    set_owner(0, std::string());
                }
                broadcast_state();
                continue;
            }
            shutting_down.store(true);
            {
                std::lock_guard lock(approval_mutex);
                if (approval_pending) {
                    approval_decided = true;
                    approval_granted = false;
                }
            }
            approval_cv.notify_all();
            stop_worker();
            break;
        }
        response(id, false, nlohmann::json::object(),
                 "未知 RPC 命令: " + type);
    }
    shutting_down.store(true);
    {
        std::vector<std::thread> pending;
        {
            std::lock_guard lock(background_mutex);
            pending.swap(background_threads);
        }
        for (auto &thread : pending) {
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
    {
        std::lock_guard lock(approval_mutex);
        if (approval_pending) {
            approval_decided = true;
            approval_granted = false;
        }
    }
    approval_cv.notify_all();
    stop_worker();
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
    std::string agency_socket;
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
        if (argument == "--mode" && i + 1 < argc) {
            mode = std::string(argv[++i]);
            continue;
        }
        if (argument == "--rpc") {
            mode = "rpc";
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
                         "[--screenshot PATH] [--max-steps N]\n",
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
        auto probe = jing::SessionStore::open(session_root());
        if (!probe) {
            std::fprintf(stderr, "session store failed: %s\n",
                         probe.error().c_str());
            return 1;
        }
        if (probe->app_setting("remote_connections_enabled")
                .value_or("") != "1") {
            std::fprintf(stderr,
                         "remote connections disabled: 允许远程连接已关闭"
                         "（设置 → 主机）\n");
            return 2;
        }
        remote_ssh_target = resolve_ssh_target(
            probe->app_setting("remote_hosts").value_or(""),
            remote_session_host);
        active_host_name = remote_session_host;
    } else {
        const bool ad_hoc = !unix_socket.empty();
        if (ad_hoc) {
            active_host_name = "ad-hoc";
        } else {
            auto probe = jing::SessionStore::open(session_root());
            if (!probe) {
                std::fprintf(stderr, "session store failed: %s\n",
                             probe.error().c_str());
                return 1;
            }
            remote_hosts = parse_remote_hosts(
                probe->app_setting("remote_hosts").value_or(""));
            std::string wanted = unix_host;
            if (wanted.empty() && mode == "rpc") {
                wanted = probe->app_setting("remote_host_default")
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
                if (probe->app_setting("remote_connections_enabled")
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
    auto theme = Theme::create(libliui::ui::ThemeKind::light);
    if (!theme) {
        std::fprintf(stderr, "theme_create failed\n");
        return 1;
    }

    App app;
    app.application = &*application;
    app.theme_ = &*theme;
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
    (void)initial_store.archive_idle_sessions();
    (void)initial_store.archive_idle_sessions(0, true);
    (void)initial_store.retain_artifacts(
        std::vector<std::string_view>{"image/bgra8", "image/png",
                                      "image/jpeg"},
        2);
    app.session_store =
        std::make_unique<jing::SessionStore>(std::move(initial_store));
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
    (void)jing::prune_state_backups_json(*app.session_store);
    {
        const auto history_config = make_backup_agent_config(
            *app.session_store, settings.workspace_root);
        (void)jing::retain_git_history_json(
            *app.session_store, history_config);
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
    settings.before_tool =
        [&app](std::string_view tool, std::string_view arguments,
               std::string_view call_id) {
        if (!app.session_store) {
            return;
        }
        const auto fallback =
            app.agent ? app.agent->workspace_root()
                      : std::filesystem::path{};
        (void)jing::operation_checkpoint_json(
            *app.session_store,
            make_backup_agent_config(*app.session_store,
                                     fallback),
            tool, arguments, call_id);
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
        agent_settings.timer_load = [&app, tag]() -> std::string {
            if (!app.session_store) {
                return {};
            }
            return app.session_store
                ->app_setting("session_timers:" + tag->id)
                .value_or("");
        };
        agent_settings.timer_save =
            [&app, tag](std::string_view value) -> bool {
            if (!app.session_store) {
                return false;
            }
            return app.session_store->set_app_setting(
                "session_timers:" + tag->id, value);
        };
        agent_settings.native_title = [&app, tag](std::string_view title) {
            if (app.session_store) {
                (void)app.session_store->rename_session(tag->id, title);
            }
        };
        return std::make_unique<jing::Agent>(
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
                app.enqueue_agent_for(tag->id, std::move(event));
            },
            shell_runner,
            [&app, tag](const jing::UserQuestion &question)
                -> std::optional<jing::UserQuestionAnswer> {
                if (!tag->foreground.load()) {
                    return std::nullopt;
                }
                return app.request_question_for(tag, question);
            });
        });
    (void)app.create_foreground_agent();
    (void)app.agent->set_history(app.session_store->agent_history());
    app.apply_session_settings();
    app.start_timer_pump();

    std::optional<libliui::core::Window> window;
    libliui::core::Window::Callbacks callbacks{
        .frame =
            [&](Canvas &canvas) {
                ++app.frame_count;
                app.draw(canvas, *theme);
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
        if (!app.attach_agency(agency_socket, atspi_requested)) {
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
