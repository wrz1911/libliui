#include "app_window.hpp"
#include "core/log.hpp"
#include <sqlite3.h>
#include "rpc_messages.hpp"
#include "app_common.hpp"
#include "app_model_bridge.hpp"
#include "app_remote_client.hpp"
#include "app_rpc_server.hpp"
#include "jing_app_state.hpp"
#include <libliui/core/base64.hpp>
#include <libliui/unix/unix.hpp>
#include <libliui/desktop/desktop.h>
#include <libliui/tray/tray.h>
#include <libliui/ui/markdown.hpp>
#include <libliui/ui/search_field.hpp>
#include <libliui/ui/list.hpp>
#include <libliui/ui/splitter.hpp>
#include <libliui/ui/icon_button.hpp>
#include <libliui/ui/menu_button.hpp>
#include <libliui/ui/markdown_edit.hpp>

namespace jing::app {

namespace {
        // Coalesced by agency_poll_posted_: posts at most one task per event-loop turn.
        struct HumanInputWorldSyncGuard {
            App *app;
            ~HumanInputWorldSyncGuard() {
                if (app != nullptr) app->schedule_agency_world_sync();
            }
        };
} // namespace

App::App() {
        if (auto created = TextEdit::create(true)) {
            input_edit_.emplace(std::move(*created));
        }
        if (auto created = TextEdit::create(false)) {
            search_edit_.emplace(std::move(*created));
        }
        if (auto created = TextEdit::create(false)) {
            terminal_edit_.emplace(std::move(*created));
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

App::~App() {
    lifetime_token_->store(false, std::memory_order_release);
    if (storage_actor_) storage_actor_->stop();
    shutdown();
}

void App::refresh_kimi_key() {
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

void App::set_kimi_api_key(std::string key) {
        kimi_api_key_ = std::move(key);
        if (agent) {
            agent->set_kimi_api_key(kimi_api_key_);
        }
    }

std::string App::current_catalog_cred_key() const {
        return jing::credential_cache_key(
            deepseek_api_key_,
            account ? account->token() : std::string{});
    }

std::vector<std::string> App::available_models() const {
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

bool App::model_supports_image_hint(std::string_view model) const {
        if (!model_catalog) {
            return false;
        }
        return model_catalog
            ->resolve_profile(model, current_catalog_cred_key())
            .supports_image;
    }

void App::maybe_start_catalog_refresh() {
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

void App::apply_model_provider(std::string_view model) {
        if (!agent) {
            return;
        }
        const bool kimi = is_kimi_model(model);
        agent->set_provider(kimi ? "kimi" : "deepseek");
        agent->set_kimi_api_key(kimi_api_key_);
    }

void App::save_kimi_api_key() {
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

std::vector<RemoteHostConfig> App::configured_hosts() const {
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

bool App::remote_connections_enabled() const {
        if (remote_session_) {
            return remote_enabled_cache_;
        }
        if (!session_store) {
            return false;
        }
        return session_store->app_setting("remote_connections_enabled")
                   .value_or("") == "1";
    }

void App::toggle_remote_connections_enabled() {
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

bool App::start_add_remote_host() {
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

bool App::perform_delete_remote_host(const std::string &name) {
        if (remote_session_ || !session_store || name.empty()) {
            return false;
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
        push_toast("已删除主机 " + name, "trash", false);
        world_dirty_ = true;
        request_frame();
        return true;
    }

bool App::delete_remote_host(const std::string &name) {
        if (remote_session_ || !session_store || name.empty()) {
            return false;
        }
        if (view_state_.confirm_dialog.open &&
            view_state_.confirm_dialog.kind == "delete_host" &&
            view_state_.confirm_dialog.target == name) {
            // 兼容旧的“二次触发确认”调用习惯：确认框开着再次触发同主机删除即确认。
            confirm_active_confirm_dialog();
            return true;
        }
        host_delete_pending_.clear();
        std::string restore_id = "jing.settings";
        const auto hosts = configured_hosts();
        for (std::size_t i = 0; i < hosts.size(); ++i) {
            if (hosts[i].name == name) {
                restore_id = "jing.settings.hosts.delete." + std::to_string(i);
                break;
            }
        }
        open_confirm_dialog(
            "delete_host", "删除远程主机",
            "确定要删除主机 " + name + " 吗？\n将从远程主机列表中移除该配置。\n\nEnter 确认删除 · Esc 取消 · Tab 切换按钮",
            "删除主机", name, restore_id);
        return true;
    }

std::string App::active_confirm_kind() const {
        if (delete_session_pending_) {
            return "delete_session";
        }
        return view_state_.confirm_dialog.open ? view_state_.confirm_dialog.kind
                                               : std::string();
    }

void App::open_confirm_dialog(const std::string &kind,
                              const std::string &title,
                              const std::string &detail,
                              const std::string &action_label,
                              const std::string &target,
                              const std::string &restore_focus) {
        view_state_.confirm_dialog.open = true;
        view_state_.confirm_dialog.kind = kind;
        view_state_.confirm_dialog.title = title;
        view_state_.confirm_dialog.detail = detail;
        view_state_.confirm_dialog.action_label = action_label;
        view_state_.confirm_dialog.target = target;
        view_state_.confirm_dialog.restore_focus = restore_focus;
        // 破坏性确认默认聚焦「取消」防误按 Enter 直接删除。
        view_state_.confirm_dialog_focus = 1;
        view_state_.focused_control_id =
            kind == "delete_session"
                ? "jing.session_delete_confirm.cancel"
                : "jing.confirm_dialog.cancel";
        request_frame();
    }

void App::close_active_confirm_dialog(bool cancelled) {
        const std::string restore_focus =
            view_state_.confirm_dialog.restore_focus.empty()
                ? std::string("jing.new_chat")
                : view_state_.confirm_dialog.restore_focus;
        if (delete_session_pending_) {
            delete_session_pending_.reset();
            if (cancelled) {
                status = "已取消删除";
            }
        }
        view_state_.confirm_dialog.open = false;
        view_state_.confirm_dialog.kind.clear();
        view_state_.focused_control_id = restore_focus;
        host_delete_pending_.clear();
        world_dirty_ = true;
        request_frame();
    }

void App::confirm_active_confirm_dialog() {
        const std::string kind = active_confirm_kind();
        if (kind.empty()) {
            return;
        }
        const std::string restore_focus =
            view_state_.confirm_dialog.restore_focus.empty()
                ? std::string("jing.new_chat")
                : view_state_.confirm_dialog.restore_focus;
        if (kind == "delete_session") {
            view_state_.confirm_dialog.open = false;
            (void)confirm_delete_archived_session();
            view_state_.focused_control_id =
                restore_focus.empty() ? std::string("jing.new_chat")
                                      : restore_focus;
            world_dirty_ = true;
            request_frame();
        } else if (kind == "delete_host") {
            const std::string target = view_state_.confirm_dialog.target;
            view_state_.confirm_dialog.open = false;
            view_state_.confirm_dialog.kind.clear();
            (void)perform_delete_remote_host(target);
            view_state_.focused_control_id = restore_focus;
            world_dirty_ = true;
            request_frame();
        } else if (kind == "restore_overwrite") {
            const bool all = (view_state_.confirm_dialog.target == "1");
            view_state_.confirm_dialog.open = false;
            view_state_.confirm_dialog.kind.clear();
            start_recovery_restore(all);
            view_state_.focused_control_id = restore_focus;
            world_dirty_ = true;
            request_frame();
        }
    }

bool App::handle_active_confirm_key(const KeyEvent &event) {
        if (active_confirm_kind().empty()) {
            return false;
        }
        const std::string ok_key = delete_session_pending_
            ? "jing.session_delete_confirm.ok" : "jing.confirm_dialog.ok";
        const std::string cancel_key = delete_session_pending_
            ? "jing.session_delete_confirm.cancel"
            : "jing.confirm_dialog.cancel";
        if (event.keysym == XKB_KEY_Escape) {
            close_active_confirm_dialog(true);
            return true;
        }
        if (event.keysym == XKB_KEY_Tab) {
            view_state_.confirm_dialog_focus =
                view_state_.confirm_dialog_focus == 0 ? 1 : 0;
            view_state_.focused_control_id =
                view_state_.confirm_dialog_focus == 0 ? ok_key : cancel_key;
            request_frame();
            return true;
        }
        if (!event.repeat &&
            (event.keysym == XKB_KEY_Left || event.keysym == XKB_KEY_Right)) {
            view_state_.confirm_dialog_focus =
                event.keysym == XKB_KEY_Left ? 1 : 0;
            view_state_.focused_control_id =
                view_state_.confirm_dialog_focus == 0 ? ok_key : cancel_key;
            request_frame();
            return true;
        }
        if (!event.repeat &&
            (event.keysym == XKB_KEY_Return || event.keysym == XKB_KEY_KP_Enter)) {
            // Enter 与 Space 一致触发当前焦点按钮（不再无视焦点强执确定）。
            if (view_state_.confirm_dialog_focus == 1) {
                close_active_confirm_dialog(true);
            } else {
                confirm_active_confirm_dialog();
            }
            return true;
        }
        if (!event.repeat && event.keysym == XKB_KEY_space) {
            if (view_state_.confirm_dialog_focus == 1) {
                close_active_confirm_dialog(true);
            } else {
                confirm_active_confirm_dialog();
            }
            return true;
        }
        // 焦点陷阱：模态确认框打开期间其它按键一律不传给底层输入或按钮。
        return true;
    }

namespace {
std::string wrap_dialog_detail_lines(const libliui::ui::Canvas &canvas,
                                     std::string_view text, float max_w) {
    std::string out;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t nl = text.find('\n', pos);
        const std::string_view seg = nl == std::string_view::npos
            ? text.substr(pos) : text.substr(pos, nl - pos);
        if (seg.empty()) {
            if (!out.empty()) out.push_back('\n');
        } else {
            std::string cur;
            std::size_t i = 0;
            while (i < seg.size()) {
                const unsigned char ch = static_cast<unsigned char>(seg[i]);
                std::size_t step = ch < 0x80u ? 1u
                    : (ch < 0xE0u ? 2u : (ch < 0xF0u ? 3u : 4u));
                if (i + step > seg.size()) step = seg.size() - i;
                const std::string piece(seg.substr(i, step));
                const std::string next = cur + piece;
                const float w = canvas.measure_text(
                    next, TextRole::label, ThemeColor::text_dim).value_or(0.0f);
                if (!cur.empty() && w > max_w) {
                    const std::size_t sp = cur.find_last_of(' ');
                    if (sp != std::string::npos && sp > 0) {
                        const std::string tail = cur.substr(sp + 1) + piece;
                        if (!out.empty()) out.push_back('\n');
                        out += cur.substr(0, sp);
                        cur = tail;
                    } else {
                        if (!out.empty()) out.push_back('\n');
                        out += cur;
                        cur = piece;
                    }
                } else {
                    cur = next;
                }
                i += step;
            }
            if (!cur.empty()) {
                if (!out.empty()) out.push_back('\n');
                out += cur;
            }
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    return out;
}
} // namespace

void App::draw_active_confirm_dialog(libliui::ui::Canvas &canvas) {
        const std::string kind = active_confirm_kind();
        if (kind.empty()) {
            return;
        }
        libliui::ui::DialogDesc dd;
        std::string action_label = "删除";
        bool is_danger = true;
        if (kind == "delete_session" && delete_session_pending_) {
            const std::string title_line =
                "会话：" + ellipsize_utf8(delete_session_pending_->title, 28);
            const std::string tree_text =
                delete_session_pending_->tree_count > 1
                    ? ("将删除该会话及其 " +
                       std::to_string(delete_session_pending_->tree_count - 1) +
                       " 个分支的全部事件与设置。")
                    : std::string("将删除该会话的全部事件与设置。");
            dd.title = "删除已归档会话";
            view_state_.confirm_dialog.detail =
                title_line + "\n" + tree_text +
                "\n本机备份、状态备份与冷归档存档保持不动。";
            dd.detail = view_state_.confirm_dialog.detail;
            action_label = "删除";
            is_danger = true;
        } else {
            dd.title = view_state_.confirm_dialog.title;
            dd.detail = view_state_.confirm_dialog.detail;
            action_label = view_state_.confirm_dialog.action_label;
            is_danger = (kind == "delete_host");
        }
        dd.action = "";
        dd.cancel = "";
        // 参照 Fluent「Message content never truncates」：长路径/长说明按像素宽度折行而非砍省略号，
        // 面板高度随行数弹性增高（<=4 行时保持 232 默认高不变），底栏按钮与分隔线随高度自动下移。
        const float wrap_w = std::max(
            80.0f, std::min(440.0f, window_width - 40.0f) - 48.0f);
        const std::string wrapped_detail = wrap_dialog_detail_lines(
            canvas, dd.detail, wrap_w);
        const std::size_t line_count = static_cast<std::size_t>(
            std::count(wrapped_detail.begin(), wrapped_detail.end(), '\n')) + 1u;
        float line_h = 20.0f;
        if (const auto st = canvas.text_style(TextRole::label, ThemeColor::text_dim)) {
            if (const auto m = canvas.base().text_metrics(*st)) {
                if (m->line_height > 0.0f) line_h = m->line_height;
            }
        }
        const float needed_h =
            138.0f + static_cast<float>(line_count) * line_h;
        g_confirm_dialog_height = std::max(232.0f, needed_h);
        const Rect dialog = delete_session_dialog_rect();
        dd.detail = wrapped_detail;
        // 模态压暗遮罩：与列表弹层一致的冷青灰 0.38 alpha，保证从其他弹层内二次弹出时层级清晰隔离。
        (void)canvas.base().fill_rect(
            Rect{0.0f, 0.0f, window_width, window_height},
            libliui::core::Color{0.04f, 0.07f, 0.09f, 0.38f}, 0.0f);
        (void)libliui::ui::draw_dialog(canvas, dialog, dd);
        (void)canvas.fill(
            Rect{dialog.x + 1.0f, dialog.y + dialog.height - 72.0f,
                 dialog.width - 2.0f, 1.0f},
            0.0f, ThemeColor::line);

        libliui::ui::ButtonDesc cancel;
        cancel.label = "取消";
        cancel.kind = libliui::ui::ButtonKind::secondary;
        cancel.height = 32.0f;
        if (view_state_.confirm_dialog_focus == 1) {
            cancel.state = libliui::ui::ButtonState::focused;
        }
        const std::string ok_id = kind == "delete_session"
            ? "jing.session_delete_confirm.ok" : "jing.confirm_dialog.ok";
        const std::string cancel_id = kind == "delete_session"
            ? "jing.session_delete_confirm.cancel" : "jing.confirm_dialog.cancel";
        (void)draw_tracked_button(canvas, delete_session_confirm_cancel_rect(),
                                  cancel, cancel_id.c_str());

        libliui::ui::ButtonDesc ok;
        ok.label = action_label;
        ok.kind = is_danger ? libliui::ui::ButtonKind::danger
                           : libliui::ui::ButtonKind::primary;
        ok.height = 32.0f;
        if (view_state_.confirm_dialog_focus == 0) {
            ok.state = libliui::ui::ButtonState::focused;
        }
        (void)draw_tracked_button(canvas, delete_session_confirm_ok_rect(),
                                  ok, ok_id.c_str());
    }

void App::draw_list_dialog_chrome(libliui::ui::Canvas &canvas,
                                  const Rect &panel,
                                  std::string_view title,
                                  std::string_view subtitle,
                                  const Rect &close_rect,
                                  const char *close_action_node) {
        (void)canvas.base().fill_rect(
            Rect{0.0f, 0.0f, window_width, window_height},
            libliui::core::Color{0.04f, 0.07f, 0.09f, 0.38f}, 0.0f);
        (void)canvas.draw_shadow(panel, 14.0f, 24.0f, ThemeColor::shadow);
        (void)canvas.fill(panel, 14.0f, jing_dialog_bg_token(*theme_));
        (void)canvas.stroke(panel, 14.0f, 1.0f, ThemeColor::line);
        (void)canvas.fill(
            Rect{panel.x, panel.y + 86.0f, panel.width, 1.0f},
            0.0f, ThemeColor::line);
        (void)canvas.draw_text(panel.x + 24.0f, panel.y + 42.0f, title,
                               TextRole::title, ThemeColor::text);
        draw_settings_text_in_box(
            canvas,
            Rect{panel.x + 24.0f, panel.y + 52.0f,
                 std::max(60.0f, panel.width - 48.0f), 22.0f},
            subtitle, TextRole::caption, ThemeColor::text_dim);
        libliui::ui::ButtonDesc close;
        close.label = "关闭";
        close.kind = libliui::ui::ButtonKind::secondary;
        close.height = close_rect.height;
        (void)draw_tracked_button(canvas, close_rect, close, close_action_node);
    }

void App::draw_list_dialog_footer(libliui::ui::Canvas &canvas,
                                  const Rect &panel,
                                  std::string_view hint) {
        draw_settings_text_in_box(
            canvas,
            Rect{panel.x + 24.0f, panel.y + panel.height - 35.0f,
                 std::max(60.0f, panel.width - 48.0f), 20.0f},
            hint, TextRole::caption, ThemeColor::text_dim);
    }

void App::draw_list_card_box(libliui::ui::Canvas &canvas,
                             const Rect &card) {
        (void)canvas.fill(card, 10.0f, jing_dialog_card_token(*theme_));
        (void)canvas.stroke(card, 10.0f, 1.0f,
                            jing_dialog_card_edge_token(*theme_));
    }

void App::draw_jobs_dialog_panel(libliui::ui::Canvas &canvas) {
        const std::size_t rows = jobs_row_count();
        const std::size_t shell_rows = jobs_snapshot_.size();
        const std::string sub = rows == 0
            ? std::string("当前没有运行中或排队的任务")
            : "共 " + std::to_string(rows) + " 个任务 · shell 与备份/恢复任务";
        const Rect dialog = jobs_panel_rect(rows);
        draw_list_dialog_chrome(canvas, dialog, "任务中心", sub,
                                jobs_close_rect(rows), "jing.jobs.close");
        const std::size_t clamped =
            std::min(rows == 0 ? std::size_t{1} : rows, jobs_panel_max_rows);
        const float card_h = static_cast<float>(clamped) * 54.0f + 12.0f;
        const Rect card{dialog.x + 24.0f, dialog.y + 108.0f,
                        dialog.width - 48.0f, card_h};
        draw_list_card_box(canvas, card);
        const std::int64_t now_ms = main_now_unix_ms();
        if (rows == 0) {
            const std::string empty = "暂无任务 · 发起 shell 或备份任务后会显示在这里";
            if (const auto tw = canvas.measure_text(empty, TextRole::caption, ThemeColor::text_dim)) {
                (void)canvas.draw_text(card.x + (card.width - *tw) * 0.5f,
                                       card.y + card.height * 0.5f + 4.5f,
                                       empty, TextRole::caption, ThemeColor::text_dim);
            }
        }
        const std::size_t limit = std::min(rows, jobs_panel_max_rows);
        const std::size_t jobs_max_scroll = rows > jobs_panel_max_rows ? rows - jobs_panel_max_rows : 0;
        if (jobs_scroll_ > jobs_max_scroll) jobs_scroll_ = jobs_max_scroll;
        for (std::size_t slot = 0; slot < limit; ++slot) {
            const std::size_t index = jobs_scroll_ + slot;
            const Rect r = jobs_row_box(slot, rows);
            if (slot > 0) {
                (void)canvas.fill(
                    Rect{card.x + 16.0f, r.y - 1.0f, card.width - 32.0f, 1.0f},
                    0.0f, jing_dialog_card_edge_token(*theme_));
            }
            std::string title_line, detail_line;
            bool active = false;
            if (index < shell_rows) {
                const jing::Agent::ShellJobInfo &job = jobs_snapshot_[index];
                std::string state_text = job.finished
                    ? std::string("已结束")
                    : std::string("运行中 · ") +
                          std::to_string(std::max<std::int64_t>(0,
                              (now_ms - job.started_unix_ms) / 1000)) + "s";
                if (job.finished && job.stop_requested) {
                    detail_line = "已结束（手动停止）";
                } else if (job.finished && job.has_exit_code) {
                    state_text += " · exit " + std::to_string(job.exit_code);
                }
                if (job.stop_requested && !job.finished) state_text += " · 正在停止";
                detail_line = (job.finished && job.stop_requested)
                                  ? std::string("已结束（手动停止）")
                                  : state_text;
                if (job.pid > 0 && !(job.finished && job.stop_requested)) {
                    detail_line += " · pid " + std::to_string(job.pid);
                }
                if (job.tty) detail_line += " · tty";
                title_line = job.command.empty() ? job.id : job.command;
                active = !job.finished;
            } else {
                const jing::JobInfo &job = backup_jobs_snapshot_[index - shell_rows];
                active = job.status == "queued" || job.status == "running";
                title_line = job.kind + " · " + job.request;
                // 副行只展示进度/错误等具体信息（状态已由右侧中文 Badge 表达，去掉重复英文 status key）。
                detail_line = !job.error.empty() ? job.error
                            : (!job.progress.empty() ? job.progress
                            : (job.status == "completed" || job.status == "succeeded" ? "已完成"
                            : (job.status == "queued" ? "排队等待中" : (job.status == "running" ? "正在执行" : "处理中"))));
            }
            // 状态 Badge 与右栏终端卡一致：信号色只给状态胶囊，pid/耗时等元数据保持灰阶。
            libliui::ui::BadgeDesc jbd;
            std::string jbd_label;
            jbd.tone = libliui::ui::BadgeTone::neutral;
            bool err_detail = false;
            if (index < shell_rows) {
                const jing::Agent::ShellJobInfo &job = jobs_snapshot_[index];
                if (!job.finished) {
                    jbd_label = job.stop_requested ? "停止中" : "运行中";
                    jbd.tone = libliui::ui::BadgeTone::accent;
                } else if (job.stop_requested) {
                    jbd_label = "已停止";
                    jbd.tone = libliui::ui::BadgeTone::neutral;
                } else if (job.has_exit_code) {
                    jbd_label = "exit " + std::to_string(job.exit_code);
                    jbd.tone = job.exit_code == 0 ? libliui::ui::BadgeTone::neutral
                                                  : libliui::ui::BadgeTone::danger;
                } else {
                    jbd_label = "已结束";
                    jbd.tone = libliui::ui::BadgeTone::neutral;
                }
            } else {
                const jing::JobInfo &job = backup_jobs_snapshot_[index - shell_rows];
                if (job.status == "running") { jbd_label = "运行中"; jbd.tone = libliui::ui::BadgeTone::accent; }
                else if (job.status == "queued") { jbd_label = "排队中"; }
                else if (job.status == "completed" || job.status == "succeeded") { jbd_label = "已完成"; }
                else if (job.status == "failed" || job.status == "error") { jbd_label = "失败"; jbd.tone = libliui::ui::BadgeTone::danger; err_detail = true; }
                else { jbd_label = job.status.empty() ? "任务" : job.status; }
            }
            jbd.label = jbd_label;
            const float row_right = r.x + r.width;
            const float badge_right = active ? (jobs_row_stop_rect(slot, rows).x - 10.0f)
                                             : (row_right - 12.0f);
            float badge_w = 0.0f;
            if (const auto bs = libliui::ui::measure_badge(canvas, jbd)) {
                badge_w = bs->width;
                (void)libliui::ui::draw_badge(
                    canvas, {badge_right - badge_w, r.y + (r.height - bs->height) * 0.5f, badge_w, bs->height}, jbd);
            }
            // settings_row_slot 文字右界 = row.right - 16 - reserve_right，令其精确停在 Badge 左缘左 8px。
            const float reserve_w = std::max(28.0f, (row_right - badge_right) + badge_w + 8.0f - 16.0f);
            draw_settings_row_text(canvas, r, 0, 2, reserve_w,
                                   title_line, TextRole::label, ThemeColor::text);
            draw_settings_row_text(canvas, r, 1, 2, reserve_w,
                                   detail_line, TextRole::caption,
                                   err_detail ? ThemeColor::danger : ThemeColor::text_dim);
            if (active) {
                const bool stopping = index < shell_rows &&
                                      jobs_snapshot_[index].stop_requested;
                libliui::ui::ButtonDesc b;
                b.label = stopping ? "停止中" : (index < shell_rows ? "停止" : "取消");
                b.kind = libliui::ui::ButtonKind::secondary;
                if (stopping) {
                    b.state = libliui::ui::ButtonState::disabled;
                }
                b.height = 30.0f;
                (void)draw_tracked_button(canvas, jobs_row_stop_rect(slot, rows), b,
                                   ("jing.jobs.stop." + std::to_string(index)).c_str());
            }
        }
        draw_list_dialog_footer(
            canvas, dialog,
            rows > jobs_panel_max_rows
                ? "显示第 " + std::to_string(jobs_scroll_ + 1) + "–" +
                      std::to_string(jobs_scroll_ + limit) + " / 共 " + std::to_string(rows) +
                      " 项 · 滚轮翻页 · 点击右侧按钮结束任务"
                : std::string("Esc 关闭 · 点击右侧「停止/取消」结束对应任务"));
    }

void App::draw_archive_dialog_panel(libliui::ui::Canvas &canvas) {
        set_list_dialog_row_hints(archive_sessions_snapshot_.size(),
                                  operations_snapshot_.size());
        const Rect dialog = archive_panel_rect();
        const std::string stats =
            "归档会话 " + std::to_string(archive_stats_.archived_sessions) +
            " · 归档事件 " + std::to_string(archive_stats_.archived_events) +
            " · 归档操作 " + std::to_string(archive_stats_.archived_operations) +
            " · 热库 " + std::to_string(archive_stats_.database_total_bytes / (1024u * 1024u)) + " MiB";
        draw_list_dialog_chrome(canvas, dialog, "冷归档", stats,
                                archive_close_rect(), "jing.archive.close");
        const std::size_t visible = std::min<std::size_t>(
            archive_sessions_snapshot_.size(), archive_panel_rows);
        const float card_h = visible == 0 ? 64.0f : static_cast<float>(visible) * 46.0f + 8.0f;
        const Rect card{dialog.x + 24.0f, dialog.y + 108.0f, dialog.width - 48.0f, card_h};
        draw_list_card_box(canvas, card);
        if (visible == 0) {
            const std::string empty = "当前没有归档会话";
            const auto tw = canvas.measure_text(empty, TextRole::label, ThemeColor::text_dim);
            const float tx = card.x + (card.width - (tw ? *tw : 120.0f)) * 0.5f;
            (void)canvas.draw_text(tx, card.y + card.height * 0.5f + 5.0f,
                                   empty, TextRole::label, ThemeColor::text_dim);
        }
        const std::size_t arc_max_scroll = archive_sessions_snapshot_.size() > archive_panel_rows
            ? archive_sessions_snapshot_.size() - archive_panel_rows : 0;
        if (archive_scroll_ > arc_max_scroll) archive_scroll_ = arc_max_scroll;
        const std::size_t scroll = archive_scroll_;
        for (std::size_t slot = 0; slot < visible; ++slot) {
            const std::size_t index = scroll + slot;
            const auto &session = archive_sessions_snapshot_[index];
            const Rect r = archive_row_box(slot);
            if (slot > 0) {
                (void)canvas.fill(
                    Rect{card.x + 16.0f, r.y - 1.0f, card.width - 32.0f, 1.0f},
                    0.0f, jing_dialog_card_edge_token(*theme_));
            }
            draw_settings_row_text(canvas, r, 0, 2, 112.0f,
                                   session.title.empty() ? "未命名会话" : session.title,
                                   TextRole::label, ThemeColor::text);
            draw_settings_row_text(canvas, r, 1, 2, 112.0f,
                                   std::to_string(session.entry_count) + " 条 · " +
                                       entry_time_label(session.updated_at),
                                   TextRole::caption, ThemeColor::text_dim);
            libliui::ui::ButtonDesc open;
            open.label = "打开";
            open.kind = libliui::ui::ButtonKind::secondary;
            open.height = 30.0f;
            (void)draw_tracked_button(canvas, archive_open_rect(slot), open,
                                   ("jing.archive.open." + std::to_string(index)).c_str());
        }
        draw_list_dialog_footer(
            canvas, dialog,
            archive_sessions_snapshot_.size() > archive_panel_rows
                ? "共 " + std::to_string(archive_sessions_snapshot_.size()) + " 个归档 · 显示第 " +
                      std::to_string(scroll + 1) + "–" + std::to_string(scroll + visible) +
                      " 个 · 滚轮翻页 · Esc 关闭"
                : std::string("打开归档会话会将其事件移回热库 · Esc 关闭"));
    }

void App::draw_operations_dialog_panel(libliui::ui::Canvas &canvas) {
        set_list_dialog_row_hints(archive_sessions_snapshot_.size(),
                                  operations_snapshot_.size());
        const Rect dialog = operations_panel_rect();
        draw_list_dialog_chrome(canvas, dialog, "操作账本",
                                "最近 50 条工具调用 · 仅只读 shell 命令可在右侧重放",
                                operations_close_rect(), "jing.operations.close");
        const std::size_t visible = std::min<std::size_t>(
            operations_snapshot_.size(), operations_panel_rows);
        const float card_h = visible == 0 ? 64.0f : static_cast<float>(visible) * 56.0f + 8.0f;
        const Rect card{dialog.x + 24.0f, dialog.y + 108.0f, dialog.width - 48.0f, card_h};
        draw_list_card_box(canvas, card);
        if (visible == 0) {
            const std::string empty = "当前没有操作记录";
            const auto tw = canvas.measure_text(empty, TextRole::label, ThemeColor::text_dim);
            const float tx = card.x + (card.width - (tw ? *tw : 120.0f)) * 0.5f;
            (void)canvas.draw_text(tx, card.y + card.height * 0.5f + 5.0f,
                                   empty, TextRole::label, ThemeColor::text_dim);
        }
        const std::size_t ops_max_scroll = operations_snapshot_.size() > operations_panel_rows
            ? operations_snapshot_.size() - operations_panel_rows : 0;
        if (operations_scroll_ > ops_max_scroll) operations_scroll_ = ops_max_scroll;
        const std::size_t scroll = operations_scroll_;
        for (std::size_t slot = 0; slot < visible; ++slot) {
            const std::size_t index = scroll + slot;
            const auto &op = operations_snapshot_[index];
            const Rect r = operations_row_box(slot);
            if (slot > 0) {
                (void)canvas.fill(
                    Rect{card.x + 16.0f, r.y - 1.0f, card.width - 32.0f, 1.0f},
                    0.0f, jing_dialog_card_edge_token(*theme_));
            }
            const bool can_replay = op.tool == "shell" &&
                                    jing::shell_command_read_only(op.command);
            const float reserve_w = can_replay ? 112.0f : 20.0f;
            draw_settings_row_text(canvas, r, 0, 2, reserve_w,
                                   op.command.empty() ? op.tool : (op.tool + "  ·  " + op.command),
                                   TextRole::label, ThemeColor::text);
            const std::string path_line =
                op.cwd.empty() || op.cwd == op.workspace_root ? op.workspace_root : op.cwd;
            draw_settings_row_text(canvas, r, 1, 2, reserve_w, path_line,
                                   TextRole::caption, ThemeColor::text_dim);
            if (can_replay) {
                libliui::ui::ButtonDesc replay;
                replay.label = "重放";
                replay.kind = libliui::ui::ButtonKind::secondary;
                replay.height = 30.0f;
                (void)draw_tracked_button(canvas, operations_replay_rect(slot), replay,
                                   ("jing.operations.replay." + std::to_string(index)).c_str());
            }
        }
        draw_list_dialog_footer(
            canvas, dialog,
            operations_snapshot_.size() > operations_panel_rows
                ? "显示第 " + std::to_string(scroll + 1) + "–" + std::to_string(scroll + visible) +
                      " / 共 " + std::to_string(operations_snapshot_.size()) + " 条 · 滚轮翻页 · Esc 关闭"
                : std::string("Esc 关闭 · 非只读命令不显示重放入口"));
    }

void App::draw_memory_dialog_panel(libliui::ui::Canvas &canvas) {
        const Rect panel = memory_panel_rect();
        draw_list_dialog_chrome(canvas, panel, "记忆与待办",
                                "跨会话长期记忆笔记（左栏）与本会话待办事项（右栏）",
                                memory_close_rect(), "jing.memory.close");
        const Rect card_a = memory_notes_card_rect();
        (void)canvas.draw_text(card_a.x + 2.0f, card_a.y - 10.0f, "长期记忆笔记",
                               TextRole::caption, ThemeColor::text_dim);
        draw_list_card_box(canvas, card_a);
        const std::size_t notes_vis = std::min<std::size_t>(
            memory_notes_snapshot_.size(), memory_notes_panel_rows);
        if (notes_vis == 0) {
            const std::string empty = "暂无长期记忆笔记";
            const auto tw = canvas.measure_text(empty, TextRole::label, ThemeColor::text_dim);
            const float tx = card_a.x + (card_a.width - (tw ? *tw : 120.0f)) * 0.5f;
            (void)canvas.draw_text(tx, card_a.y + card_a.height * 0.5f + 5.0f,
                                   empty, TextRole::label, ThemeColor::text_dim);
        }
        const std::size_t notes_max_scroll = memory_notes_snapshot_.size() > memory_notes_panel_rows
            ? memory_notes_snapshot_.size() - memory_notes_panel_rows : 0;
        if (memory_notes_scroll_ > notes_max_scroll) memory_notes_scroll_ = notes_max_scroll;
        const std::size_t notes_scroll = memory_notes_scroll_;
        for (std::size_t slot = 0; slot < notes_vis; ++slot) {
            const std::size_t index = notes_scroll + slot;
            const auto &note = memory_notes_snapshot_[index];
            const Rect r = memory_note_row_box(slot);
            if (slot > 0) {
                (void)canvas.fill(
                    Rect{card_a.x + 12.0f, r.y - 1.0f, card_a.width - 24.0f, 1.0f},
                    0.0f, jing_dialog_card_edge_token(*theme_));
            }
            draw_settings_row_text(canvas, r, 0, 1, 96.0f,
                                   note.text, TextRole::label, ThemeColor::text);
            libliui::ui::ButtonDesc rm;
            rm.label = "删除";
            rm.kind = libliui::ui::ButtonKind::secondary;
            rm.height = memory_note_delete_rect(slot).height;
            (void)draw_tracked_button(canvas, memory_note_delete_rect(slot), rm,
                                   ("jing.memory.delete." + std::to_string(index)).c_str());
        }

        const Rect card_b = memory_todos_card_rect();
        (void)canvas.draw_text(card_b.x + 2.0f, card_b.y - 10.0f, "当前会话待办",
                               TextRole::caption, ThemeColor::text_dim);
        draw_list_card_box(canvas, card_b);
        const std::size_t todo_vis = std::min<std::size_t>(
            todo_snapshot_.size(), memory_todos_panel_rows);
        if (todo_vis == 0) {
            const std::string empty = "当前会话暂无待办事项";
            const auto tw = canvas.measure_text(empty, TextRole::label, ThemeColor::text_dim);
            const float tx = card_b.x + (card_b.width - (tw ? *tw : 120.0f)) * 0.5f;
            (void)canvas.draw_text(tx, card_b.y + card_b.height * 0.5f + 5.0f,
                                   empty, TextRole::label, ThemeColor::text_dim);
        }
        const std::size_t todos_max_scroll = todo_snapshot_.size() > memory_todos_panel_rows
            ? todo_snapshot_.size() - memory_todos_panel_rows : 0;
        if (memory_todos_scroll_ > todos_max_scroll) memory_todos_scroll_ = todos_max_scroll;
        const std::size_t todos_scroll = memory_todos_scroll_;
        for (std::size_t slot = 0; slot < todo_vis; ++slot) {
            const std::size_t index = todos_scroll + slot;
            const auto &todo = todo_snapshot_[index];
            const Rect r = memory_todo_row_box(slot);
            if (slot > 0) {
                (void)canvas.fill(
                    Rect{card_b.x + 12.0f, r.y - 1.0f, card_b.width - 24.0f, 1.0f},
                    0.0f, jing_dialog_card_edge_token(*theme_));
            }
            const bool done = todo.status == "completed";
            // 与第 16 批任务列表一致：完成勾用青瓷 accent，正文弱化 text_dim。
            {
                const Rect box = settings_row_slot(r, 0, 1, 96.0f);
                const std::string mark = done ? "✓" : "○";
                const std::string gap = "  ";
                const float mark_w = canvas.measure_text(mark, TextRole::label, ThemeColor::text) .value_or(12.0f);
                const float gap_w = canvas.measure_text(gap, TextRole::label, ThemeColor::text).value_or(6.0f);
                const std::string body_cut = fit_text_to_width(
                    canvas, todo.content, std::max(20.0f, box.width - mark_w - gap_w), TextRole::label);
                const float base_y = box.y + 15.0f;
                (void)canvas.draw_text(box.x, base_y, mark, TextRole::label,
                                       done ? ThemeColor::accent : ThemeColor::faint);
                (void)canvas.draw_text(box.x + mark_w + gap_w, base_y, body_cut, TextRole::label,
                                       done ? ThemeColor::text_dim : ThemeColor::text);
            }
            libliui::ui::ButtonDesc tg;
            tg.label = done ? "恢复" : "完成";
            tg.kind = libliui::ui::ButtonKind::secondary;
            tg.height = memory_todo_toggle_rect(slot).height;
            (void)draw_tracked_button(canvas, memory_todo_toggle_rect(slot), tg,
                                      ("jing.todo.toggle." + std::to_string(index)).c_str());
        }
        const bool notes_more = memory_notes_snapshot_.size() > memory_notes_panel_rows;
        const bool todos_more = todo_snapshot_.size() > memory_todos_panel_rows;
        std::string mem_hint = "Esc 关闭 · 删除只影响记忆笔记";
        if (notes_more || todos_more) {
            mem_hint = "Esc 关闭 · ";
            if (notes_more) {
                mem_hint += "笔记 " + std::to_string(notes_scroll + 1) + "–" + std::to_string(notes_scroll + notes_vis) +
                            "/" + std::to_string(memory_notes_snapshot_.size());
            }
            if (notes_more && todos_more) mem_hint += " · ";
            if (todos_more) {
                mem_hint += "待办 " + std::to_string(todos_scroll + 1) + "–" + std::to_string(todos_scroll + todo_vis) +
                            "/" + std::to_string(todo_snapshot_.size());
            }
            mem_hint += " · 对应栏滚轮翻页";
        }
        draw_list_dialog_footer(canvas, panel, mem_hint);
    }

void App::request_recovery_restore(bool all) {
        if (recovery_busy_.load() || busy_) {
            return;
        }
        open_confirm_dialog(
            "restore_overwrite", "确认覆盖恢复",
            "将从所选备份恢复文件并覆盖工作区中的同名文件。\n恢复前会自动生成 pre-restore 检查点备份以便回滚。\n\nEnter 确认恢复 · Esc 取消",
            "确认恢复", all ? "1" : "0",
            all ? "jing.settings.recovery.restore_all"
                : "jing.settings.recovery.restore_selected");
    }

void App::notify_window_resized(std::uint32_t width, std::uint32_t height) {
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

void App::notify_window_state(const libliui::core::WindowState &state) {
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

void App::reset_appearance_caches() {
        // Scale changes keep these logical layout caches; core glyph/icon/path
        // mask caches re-rasterize by physical size. A different theme can
        // change style metrics, so drop theme-dependent app caches and the
        // borrowed-theme hit tester.
        conversation_view_cache_.clear();
        system_view_cache_.clear();
        trajectory_view_cache_.clear();
        hit_tester_.reset();
    }

std::string App::session_title_for(std::string_view id) const {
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

float App::background_tasks_strip_height() const {
        const std::size_t rows = background_task_row_count();
        // 每行 30 高、步距 34（行间 4px 净距），最后一行不留多余下边距。
        return rows == 0
                   ? 0.0f
                   : 34.0f * static_cast<float>(rows) - 4.0f;
    }

Rect App::background_tasks_strip_rect() const {
        const float height = background_tasks_strip_height();
        if (height <= 0.0f) {
            return {};
        }
        const Rect base = conversation_rect();
        return Rect{base.x, base.y + base.height - height, base.width,
                    height};
    }

Rect App::background_task_row_rect(std::size_t index) const {
        const Rect strip = background_tasks_strip_rect();
        return Rect{strip.x,
                    strip.y + 34.0f * static_cast<float>(index),
                    strip.width, 30.0f};
    }

bool App::activate_background_task_row(float x, float y) {
        const auto bg_slots = active_background_slots();
        const std::size_t rows =
            std::min<std::size_t>(bg_slots.size(), 3);
        for (std::size_t index = 0; index < rows; ++index) {
            if (contains(background_task_row_rect(index), x, y)) {
                const std::string id =
                    bg_slots[index]->session_id;
                (void)open_conversation(id);
                return true;
            }
        }
        return false;
    }

void App::draw_background_tasks_strip(libliui::ui::Canvas &canvas) {
        const auto bg_slots = active_background_slots();
        const std::size_t rows =
            std::min<std::size_t>(bg_slots.size(), 3);
        if (rows == 0) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        const auto now_s = std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        for (std::size_t index = 0; index < rows; ++index) {
            const BackgroundTurn &turn = *bg_slots[index];
            const Rect row = background_task_row_rect(index);
            // elevated 白卡细边（与工具卡一致的可点按钮质感），替代原先 2px 紧贴的灰条。
            (void)canvas.fill(row, 8.0f, ThemeColor::elevated);
            (void)canvas.stroke(row, 8.0f, 1.0f, ThemeColor::line);

            // 左侧青瓷旋转小 Spinner 表示后台仍在推进。
            libliui::ui::SpinnerDesc sp;
            sp.thickness = 1.8f;
            sp.phase = static_cast<float>(
                std::fmod(now_s * 2.4 + static_cast<double>(index) * 0.25, 1.0));
            (void)libliui::ui::draw_spinner(
                canvas, {row.x + 11.0f, row.y + 8.0f, 14.0f, 14.0f}, sp);

            const std::int64_t elapsed =
                std::chrono::duration_cast<std::chrono::seconds>(
                    now - turn.started_at)
                    .count();
            const std::string title =
                turn.title.empty() ? session_title_for(turn.session_id)
                                   : turn.title;
            std::string label = "后台 · " + title + " · " +
                                std::to_string(std::max<std::int64_t>(
                                    0, elapsed)) + "s";
            if (!turn.activity.empty()) {
                label += " · " + turn.activity;
            }

            // 右侧「切回」小胶囊（accent_soft 浅雾底 + accent 字）。
            const Rect pill{row.x + row.width - 58.0f, row.y + 4.0f, 50.0f, 22.0f};
            if (theme_ != nullptr) {
                (void)canvas.base().fill_rect(
                    pill,
                    jing_theme_custom_color(*theme_, "accent_soft",
                        libliui::core::Color{0.88f, 0.95f, 0.94f, 1.0f}),
                    6.0f);
            } else {
                (void)canvas.fill(pill, 6.0f, ThemeColor::fill);
            }
            const auto pw = canvas.measure_text("切回", TextRole::caption, ThemeColor::accent);
            float p_base = pill.y + 15.0f;
            if (const auto st = canvas.text_style(TextRole::caption, ThemeColor::accent)) {
                if (const auto mt = canvas.base().text_metrics(*st)) {
                    if (mt->line_height > 0.0f) {
                        p_base = pill.y + (pill.height - mt->line_height) * 0.5f + mt->ascent;
                    }
                }
            }
            (void)canvas.draw_text(
                pill.x + std::max(0.0f, (pill.width - (pw ? *pw : 22.0f)) * 0.5f),
                p_base, "切回", TextRole::caption, ThemeColor::accent);

            // 右侧预留总宽度：「切回」胶囊 + 可能的「+N」溢出提示，左侧文案严格按像素省略不压右侧。
            float reserved_right = 68.0f;
            if (background_turns_.size() > rows && index + 1 == rows) {
                const std::string more = "+" +
                    std::to_string(background_turns_.size() - rows) + " 个";
                const auto mw = canvas.measure_text(more, TextRole::caption, ThemeColor::text_dim);
                const float more_w = mw ? *mw : 32.0f;
                (void)canvas.draw_text(pill.x - 8.0f - more_w, p_base,
                                      more, TextRole::caption, ThemeColor::text_dim);
                reserved_right += more_w + 8.0f;
            }

            const float text_x = row.x + 32.0f;
            const float text_avail = std::max(20.0f, row.width - (text_x - row.x) - reserved_right);
            const std::string shown =
                fit_text_to_width(canvas, label, text_avail, TextRole::caption);
            float t_base = row.y + 20.0f;
            if (const auto st = canvas.text_style(TextRole::caption, ThemeColor::text)) {
                if (const auto mt = canvas.base().text_metrics(*st)) {
                    if (mt->line_height > 0.0f) {
                        t_base = row.y + (row.height - mt->line_height) * 0.5f + mt->ascent;
                    }
                }
            }
            (void)canvas.draw_text(text_x, t_base, shown,
                                  TextRole::caption, ThemeColor::text);
        }
        request_frame();
    }

Rect App::conversation_viewport_rect() const {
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

Rect App::goal_strip_rect() const {
        if (!goal_) {
            return {};
        }
        const Rect base = conversation_rect();
        return Rect{base.x, base.y, base.width, goal_strip_height};
    }

Rect App::goal_toggle_rect() const {
        if (!goal_) {
            return {};
        }
        const Rect strip = goal_strip_rect();
        return Rect{strip.x + strip.width - 154.0f,
                    strip.y + (strip.height - 28.0f) * 0.5f, 68.0f, 28.0f};
    }

Rect App::goal_clear_rect() const {
        if (!goal_) {
            return {};
        }
        const Rect strip = goal_strip_rect();
        return Rect{strip.x + strip.width - 78.0f,
                    strip.y + (strip.height - 28.0f) * 0.5f, 66.0f, 28.0f};
    }

const std::vector<SidebarSessionItem> &
    App::cached_sidebar_session_items(const std::shared_ptr<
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

double App::animation_time_seconds() const {
        if (world_ != nullptr) {
            return libliui_agency_world_time(world_) / 1000.0;
        }
        return std::chrono::duration<double>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

bool App::begin_content_pan(float x, float y) {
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

void App::update_content_pan(float y) {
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

void App::end_content_pan() {
        content_pan_target_ = ContentPanTarget::none;
        if (window != nullptr) {
            (void)window->set_cursor(
                libliui::core::Cursor::arrow);
        }
    }

bool App::new_conversation() {
        if (!session_store || !agent_factory) {
            status = "会话存储不可用";
            request_frame();
            return false;
        }
        if (remote_session_mode()) {
            if (remote_link_closed_) {
                status = "远端会话连接已断开";
                push_toast("远端会话连接已断开", "cloud-off", true);
                request_frame();
                return false;
            }
            if (busy_) {
                status = "远端回合运行中，完成后再新建会话";
                request_frame();
                return false;
            }
            nlohmann::json new_cmd = rpcmsg::make_command(rpcmsg::kCmdSessionNew);
            new_cmd["target"] = "host_ui";
            auto reply =
                remote_link_->request(std::move(new_cmd), 15000);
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
        // M4: switching/new chat never blocks on or moves running turns.
        const std::string prev_sid = session_store->current_id();
        if (!busy_ && session_store->has_current() &&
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
        clear_published_messages();
        if (!session_store->create_new()) {
            (void)bind_view_to_session(prev_sid);
            status = "无法创建新会话";
            request_frame();
            return false;
        }
        (void)bind_view_to_session(session_store->current_id());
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

bool App::update_session_workspace_root(std::string_view session_id, std::string_view workspace_root) {
    if (session_id.empty() || workspace_root.empty()) return false;
    const std::filesystem::path root{std::string(workspace_root)};
    bool updated = false;
    if (session_store && session_id == session_store->current_id() && agent) {
        agent->set_workspace_root(root);
        updated = true;
    }
    for (auto &slot : background_turns_) {
        if (slot && slot->session_id == session_id && slot->agent) {
            slot->agent->set_workspace_root(root);
            updated = true;
        }
    }
    request_frame();
    return updated;
}

bool App::fork_session_command(std::string_view source_sid,
                               std::optional<std::uint64_t> entry_seq,
                               bool open_view, std::string &out_new_id,
                               std::string &out_prefill) {
    if (!session_store || !agent) {
        return false;
    }
    const std::string src = source_sid.empty() ? session_store->current_id()
                                               : std::string(source_sid);
    if (!open_view) {
        return session_store->fork_session_at(src, entry_seq, false,
                                             out_new_id, out_prefill);
    }
    if (busy_ && src == session_store->current_id()) {
        status = "当前任务运行中，完成后再创建分支";
        request_frame();
        return false;
    }
    if (!entry_seq.has_value() && src == session_store->current_id() &&
        session_store->newest_entry_id() == 0) {
        status = "当前会话还没有内容可分支";
        request_frame();
        return false;
    }
    join_view_worker_if_done();
    persist_agent_history();
    clear_published_messages();
    std::string new_id;
    std::string prefill;
    if (!session_store->fork_session_at(src, entry_seq, true, new_id, prefill)) {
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
    turn_cancelled_ = false;
    if (!prefill.empty()) {
        set_input_text(prefill);
        out_prefill = std::string(input_text());
    } else {
        out_prefill.clear();
    }
    set_input_focus(true);
    status = entry_seq.has_value() ? "已从消息创建分支；可编辑后发送" : "已创建分支";
    request_frame();
    out_new_id = std::move(new_id);
    return true;
}

bool App::fork_conversation() {
    std::string new_id, prefill;
    return fork_session_command(session_store ? session_store->current_id() : std::string(), std::nullopt, true, new_id, prefill);
}

bool App::fork_conversation_from_entry(std::uint64_t entry_seq, std::string &prefill) {
    std::string new_id;
    return fork_session_command(session_store ? session_store->current_id() : std::string(), entry_seq, true, new_id, prefill);
}

bool App::begin_edit_resend(std::uint64_t entry_seq) {
        if (busy_ || !session_store || !agent) {
            status = busy_ ? "当前任务运行中，完成后再编辑重发"
                           : "会话存储不可用";
            request_frame();
            return false;
        }
        join_view_worker_if_done();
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

bool App::export_entry_by_id(std::uint64_t entry_id) {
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
        push_toast("已导出此条消息", "download", false);
        request_frame();
        return true;
    }

void App::open_rename_session_dialog(const std::string &id) {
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

void App::close_rename_session_dialog() {
        rename_session_dialog_open_ = false;
        if (rename_edit_) {
            (void)rename_edit_->clear_preedit();
        }
        request_frame();
    }

bool App::confirm_rename_session() {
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

bool App::export_conversation(std::string *jsonl_path, 
                             std::string *html_path) {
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
        push_toast("已导出会话 JSONL/HTML", "download", false);
        request_frame();
        return true;
    }

bool App::open_conversation(std::string_view id) {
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
                push_toast("远端会话连接已断开", "cloud-off", true);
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
            nlohmann::json open_cmd = rpcmsg::encode_session_open(wanted);
            open_cmd["target"] = "host_ui";
            auto reply = remote_link_->request(std::move(open_cmd), 15000);
            if (!reply || !reply->value("ok", false)) {
                status = "远端无法打开会话";
                request_frame();
                return false;
            }
        }
        // M4: view subscription switch is immediate and never moves the running Agent.
        const std::string prev_sid = session_store->current_id();
        clear_published_messages();
        if (!session_store->switch_to(id)) {
            (void)bind_view_to_session(prev_sid);
            status = "无法打开会话";
            request_frame();
            return false;
        }
        (void)bind_view_to_session(session_store->current_id());
        apply_session_settings();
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
        if (!busy_) {
            status = "已打开会话";
        }
        set_input_focus(true);
        return true;
    }

bool App::entry_loaded(std::uint64_t seq) const {
        if (!session_store) {
            return false;
        }
        const auto entries = session_store->entries_snapshot();
        return std::any_of(
            entries->begin(), entries->end(),
            [&](const Entry &entry) { return entry.id == seq; });
    }

void App::resolve_trajectory_jump(const std::vector<Entry> &entries) {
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

bool App::load_older_conversation() {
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

void App::enqueue_agent_for(const std::string &session_id, jing::AgentEvent event) {
        {
            std::lock_guard lock(queue_mutex_);
            events_.push_back(QueuedEvent{
                .kind = QueuedEvent::Kind::agent,
                .agent = std::move(event),
                .session_id = session_id});
        }
        wake_ui();
    }

void App::enqueue_agent(jing::AgentEvent event) {
        enqueue_agent_for(
            session_store ? session_store->current_id() : std::string{},
            std::move(event));
    }

namespace {
std::atomic<std::uint64_t> g_gui_modal_seq{1};
std::string next_gui_modal_id() {
    return "gmreq-" + std::to_string(g_gui_modal_seq.fetch_add(1));
}
int gui_modal_ttl_ms() {
    const char *v = std::getenv("JING_MODAL_TTL_MS");
    if (v == nullptr || *v == '\0') return 120000;
    const long n = std::strtol(v, nullptr, 10);
    return n >= 50 ? static_cast<int>(n) : 50;
}
} // namespace

// Called ONLY on UI thread while holding approval_mutex_. Returns true if the displayed item changed.
bool App::sync_approval_queue_display_locked() {
        std::erase_if(approval_queue_, [](const auto &p) {
            return !p || p->decided;
        });
        const std::string cur_sid =
            session_store ? session_store->current_id() : std::string{};
        std::shared_ptr<ApprovalRequestState> pick;
        bool any_remote_pending = false;
        for (const auto &p : approval_queue_) {
            if (!p || p->decided) continue;
            if (p->from_remote) any_remote_pending = true;
            if (pick) continue;
            if (remote_session_mode()) {
                if (p->from_remote) pick = p;
            } else if (!p->from_remote && p->session_id == cur_sid) {
                pick = p;
            }
        }
        const bool changed = (approval_active_ != pick);
        approval_active_ = pick;
        if (pick) {
            approval_command_ = pick->command;
        } else {
            approval_command_.reset();
        }
        remote_approval_pending_ = remote_session_mode() && any_remote_pending;
        return changed;
    }

// Called ONLY on UI thread while holding question_mutex_. Returns true if displayed question changed.
bool App::sync_question_queue_display_locked() {
        std::erase_if(question_queue_, [](const auto &p) {
            return !p || p->answered;
        });
        const std::string cur_sid =
            session_store ? session_store->current_id() : std::string{};
        std::shared_ptr<QuestionRequestState> pick;
        bool any_remote_q = false;
        for (const auto &p : question_queue_) {
            if (!p || p->answered) continue;
            if (p->from_remote) any_remote_q = true;
            if (pick) continue;
            if (remote_session_mode()) {
                if (p->from_remote) pick = p;
            } else if (!p->from_remote && p->session_id == cur_sid) {
                pick = p;
            }
        }
        const bool changed = (question_displayed_ != pick);
        question_active_ = pick;
        question_displayed_ = pick;
        if (pick) {
            if (changed) {
                pending_question_ = pick->question;
            }
        } else {
            pending_question_.reset();
            question_edit_.reset();
        }
        remote_question_pending_ = remote_session_mode() && any_remote_q;
        return changed;
    }

std::size_t App::pending_approval_count_for(const std::string &session_id) {
        if (session_id.empty()) return 0;
        std::lock_guard lock(approval_mutex_);
        std::size_t n = 0;
        for (const auto &p : approval_queue_) {
            if (p && !p->decided && p->session_id == session_id) ++n;
        }
        return n;
    }

bool App::request_approval_for(const std::shared_ptr<SessionTag> &tag, std::string_view command) {
        // M2：后台会话审批不再秒拒！非前台 tag 同样按 request_id 入队，左栏徽标可见、切过去可批。
        if (!tag || shutting_down_.load()) {
            return false;
        }
        jing::Agent *tagged = tag->agent.load();
        const std::string command_text(command);
        auto request = std::make_shared<ApprovalRequestState>();
        request->request_id = next_gui_modal_id();
        request->session_id = tag->id;
        request->command = command_text;
        request->source_label = tag->id;
        if (session_store) {
            for (const auto &s : session_store->sessions()) {
                if (s.id == tag->id) {
                    request->source_label = s.title.empty() ? tag->id : s.title;
                    break;
                }
            }
        }
        {
            std::lock_guard lock(approval_mutex_);
            if (turn_allow_all_approvals_ ||
                trusted_approval_commands_.find(command_text) !=
                    trusted_approval_commands_.end()) {
                return true;
            }
            if (shutting_down_.load() ||
                (tagged && tagged->stop_requested())) {
                return false;
            }
            approval_queue_.push_back(request);
        }
        {
            std::lock_guard lock(queue_mutex_);
            events_.push_back(QueuedEvent{
                .kind = QueuedEvent::Kind::approval,
                .command = request->command,
                .session_id = request->session_id,
                .approval_request = request});
        }
        {
            libliui::log::ContextScope appr_ctx(request->session_id, "", "");
            libliui::log::info_mod("jing.approval",
                                   "approval.pending channel=gui request_id={} background={} command_chars={}",
                                   request->request_id, !(tag->foreground.load()),
                                   request->command.size());
        }
        wake_ui();
        bool timed_out = false;
        bool allowed = false;
        std::string answered_by;
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(gui_modal_ttl_ms());
        {
            std::unique_lock lock(approval_mutex_);
            approval_cv_.wait_until(lock, deadline, [&] {
                return request->decided || shutting_down_.load() ||
                       (tagged && tagged->stop_requested());
            });
            if (!request->decided) {
                if (!shutting_down_.load() &&
                    !(tagged && tagged->stop_requested())) {
                    timed_out = true;
                    request->decided = true;
                    request->granted = false;
                    request->answered_by = "system:timeout";
                }
            }
            std::erase(approval_queue_, request);
            if (!shutting_down_.load() && !(tagged && tagged->stop_requested())) {
                allowed = request->decided && request->granted;
                answered_by = request->answered_by;
            }
        }
        approval_cv_.notify_all();
        if (timed_out) {
            if (session_store) {
                (void)session_store->append_to(
                    request->session_id, Entry::Channel::system,
                    Entry::Kind::process, "审批 · 超时（approval_timeout）",
                    "后台/前台审批超时自动拒绝（TTL " +
                        std::to_string(gui_modal_ttl_ms()) + "ms）：" + command_text);
            }
            libliui::log::warn_mod("jing.approval",
                                   "approval_timeout channel=gui request_id={} allowed=false",
                                   request->request_id);
        } else {
            libliui::log::info_mod("jing.approval",
                                   "approval.resolved channel=gui request_id={} allowed={} answered_by={}",
                                   request->request_id, allowed, answered_by);
        }
        wake_ui();
        return allowed;
    }

void App::reset_turn_approvals() {
        std::lock_guard lock(approval_mutex_);
        turn_allow_all_approvals_ = false;
    }

bool App::resolve_approval_by_id(const std::string &request_id, bool allow,
                                 bool for_turn, bool remember,
                                 const std::string &answered_by) {
        bool found = false;
        bool is_remote = false;
        std::string rid;
        std::string target_sid;
        std::string target_cmd_for_trace;
        bool changed_display = false;
        {
            std::lock_guard lock(approval_mutex_);
            std::shared_ptr<ApprovalRequestState> target;
            if (!request_id.empty()) {
                for (const auto &p : approval_queue_) {
                    if (p && !p->decided && p->request_id == request_id) {
                        target = p;
                        break;
                    }
                }
            } else if (approval_active_ && !approval_active_->decided) {
                target = approval_active_;
            }
            if (target) {
                found = true;
                target->decided = true;
                target->granted = allow;
                target->answered_by = answered_by;
                if (allow && for_turn) {
                    turn_allow_all_approvals_ = true;
                }
                if (allow && remember && !target->command.empty()) {
                    trusted_approval_commands_.insert(target->command);
                }
                is_remote = target->from_remote;
                rid = target->request_id;
                target_sid = target->session_id;
                target_cmd_for_trace = target->command;
                std::erase(approval_queue_, target);
                changed_display = sync_approval_queue_display_locked();
            }
        }
        approval_cv_.notify_all();
        if (found) {
            if (is_remote) {
                send_remote_command(rpcmsg::encode_approval(allow, rid, target_sid));
                remote_approval_pending_ = false;
            }
            if (changed_display) {
                set_approval_expanded(false);
            }
            status = busy_ ? "景正在思考…" : "待命";
            libliui::log::info_mod("jing.approval",
                                   "approval.ui_resolved request_id={} allowed={} answered_by={}",
                                   rid, allow, answered_by);
            const bool external_actor =
                answered_by.rfind("lap_client:", 0) == 0 ||
                answered_by.rfind("rpc_client:", 0) == 0;
            const std::string scope_desc =
                !allow ? "拒绝当前命令（无放权覆盖）"
                : (for_turn ? "允许当前命令并放行本回合后续全部审批命令"
                : (remember ? "允许当前命令并在本会话记住相同命令自动放行"
                            : "仅允许当前这一条命令"));
            std::string detail =
                "command=" + target_cmd_for_trace.substr(0, 300) +
                " allowed=" + (allow ? "true" : "false") +
                " 覆盖范围=" + scope_desc +
                " request_id=" + rid;
            if (external_actor) {
                detail += "（由外部连接代批）";
            }
            record_actor_change("审批 · 结果留痕", answered_by, detail, target_sid);
            if (external_actor) {
                status = "审批已由外部连接代批（" + answered_by + "）";
                push_toast("审批由外部连接代批：" + answered_by, "circle-check");
            }
        }
        request_frame();
        return found;
    }

extern "C" const char *libliui_agency_world_active_caller_session_id(libliui_agency_world *world);

void App::resolve_approval(bool allow, bool for_turn, bool remember,
                           std::string actor) {
        std::string cur_id;
        {
            std::lock_guard lock(approval_mutex_);
            if (approval_active_) cur_id = approval_active_->request_id;
        }
        (void)resolve_approval_by_id(cur_id, allow, for_turn, remember, actor);
    }

std::string App::current_lap_actor() const {
        if (world_ != nullptr) {
            const char *sid = libliui_agency_world_active_caller_session_id(world_);
            if (sid != nullptr && sid[0] != '\0') {
                return std::string("lap_client:") + sid;
            }
        }
        return "human_ui";
    }

bool App::approval_host_only_enabled() const {
        if (!session_store) return false;
        const auto v = session_store->app_setting("approval_host_only");
        return v.has_value() && (*v == "1" || *v == "true");
    }

void App::record_actor_change(const std::string &title,
                              const std::string &actor,
                              const std::string &detail,
                              const std::string &sid) {
        const std::string target_sid =
            !sid.empty() ? sid
                         : (session_store ? session_store->current_id()
                                          : std::string{});
        const std::string text = detail + " | actor=" + actor;
        if (session_store && !target_sid.empty()) {
            if (target_sid == session_store->current_id()) {
                append_entry(Entry::Channel::system, Entry::Kind::process,
                             title, text);
            } else {
                (void)session_store->append_to(
                    target_sid, Entry::Channel::system,
                    Entry::Kind::process, title, text);
            }
        }
        libliui::log::info_mod("jing.audit",
                               "actor.change title={} actor={} detail={}",
                               title, actor, detail);
        world_dirty_ = true;
        request_frame();
    }

void App::poll_agency_hello_authorizations() {
        if (!agency_ask_on_hello_ || host_ == nullptr) return;
        for (;;) {
            libliui_agency_authorization *auth = nullptr;
            if (libliui_agency_host_next_authorization(host_, &auth) !=
                    LIBLIUI_RESULT_OK ||
                auth == nullptr) {
                break;
            }
            PendingAgencyAuth item;
            item.request_id = auth->request_id;
            item.profile = auth->profile;
            item.requested_caps = auth->requested_capabilities;
            item.pid = static_cast<std::int32_t>(auth->peer.pid);
            agency_auth_queue_.push_back(std::move(item));
            libliui_agency_authorization_destroy(auth);
        }
        if (!agency_auth_queue_.empty()) {
            world_dirty_ = true;
            request_frame();
        }
    }

void App::decide_agency_hello(std::uint64_t request_id, bool allow) {
        if (host_ != nullptr) {
            (void)libliui_agency_host_decide_authorization(
                host_, request_id,
                allow ? LIBLIUI_AGENCY_AUTHORIZATION_ALLOW
                      : LIBLIUI_AGENCY_AUTHORIZATION_DENY,
                allow ? ~0u : 0u); // server intersects capabilities with requested set
        }
        std::erase_if(agency_auth_queue_, [&](const PendingAgencyAuth &item) {
            return item.request_id == request_id;
        });
        world_dirty_ = true;
        request_frame();
    }

std::optional<jing::UserQuestionAnswer> App::request_question_for(const std::shared_ptr<SessionTag> &tag, const jing::UserQuestion &question) {
        // M2：后台会话提问同样入队可见，不自动跳过。
        if (!tag || shutting_down_.load()) {
            return std::nullopt;
        }
        jing::Agent *tagged = tag->agent.load();
        auto request = std::make_shared<QuestionRequestState>();
        request->request_id = next_gui_modal_id();
        request->session_id = tag->id;
        request->source_label = tag->id;
        request->question = question;
        {
            std::lock_guard lock(question_mutex_);
            if (shutting_down_.load() ||
                (tagged && tagged->stop_requested())) {
                return std::nullopt;
            }
            question_queue_.push_back(request);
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
        bool timed_out = false;
        bool done_ok = false;
        jing::UserQuestionAnswer ans;
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(gui_modal_ttl_ms());
        {
            std::unique_lock lock(question_mutex_);
            question_cv_.wait_until(lock, deadline, [&] {
                return request->answered || shutting_down_.load() ||
                       (tagged && tagged->stop_requested());
            });
            if (!request->answered && !shutting_down_.load() &&
                !(tagged && tagged->stop_requested())) {
                timed_out = true;
                request->answer = jing::UserQuestionAnswer{};
                request->answer.skipped = true;
                request->answered = true;
            }
            std::erase(question_queue_, request);
            if (request->answered && !shutting_down_.load() &&
                !(tagged && tagged->stop_requested()) && !request->answer.skipped) {
                done_ok = true;
                ans = request->answer;
            }
        }
        question_cv_.notify_all();
        if (timed_out && session_store) {
            (void)session_store->append_to(
                request->session_id, Entry::Channel::system,
                Entry::Kind::process, "提问 · 超时（approval_timeout）",
                "提问超时按跳过处理：" + question.question);
        }
        wake_ui();
        if (!done_ok) return std::nullopt;
        return ans;
    }

void App::resolve_question(bool skipped, std::size_t index,
                          std::string custom) {
        jing::UserQuestion cur_q;
        {
            std::lock_guard lock(question_mutex_);
            if (pending_question_) cur_q = *pending_question_;
            else if (question_displayed_) cur_q = question_displayed_->question;
        }
        jing::UserQuestionAnswer answer;
        if (skipped) {
            answer.skipped = true;
        } else if (!custom.empty() && cur_q.allow_free_text) {
            std::string text = trim_copy(custom);
            if (text.empty()) return;
            answer.text = std::move(text);
        } else if (index < cur_q.options.size()) {
            answer.selected = cur_q.options[index].label;
        } else {
            return;
        }
        bool is_remote = false;
        std::string rid;
        std::string rsid;
        {
            std::lock_guard lock(question_mutex_);
            if (question_displayed_) {
                question_displayed_->answer = answer;
                question_displayed_->answered = true;
                is_remote = question_displayed_->from_remote;
                rid = question_displayed_->request_id;
                rsid = question_displayed_->session_id;
                std::erase(question_queue_, question_displayed_);
            }
            (void)sync_question_queue_display_locked();
        }
        question_cv_.notify_all();
        if (is_remote) {
            send_remote_command(
                rpcmsg::encode_question(skipped, answer.selected, answer.text, rid, rsid));
        } else if (remote_session_mode() && rid.empty()) {
            send_remote_command(
                rpcmsg::encode_question(skipped, answer.selected, answer.text));
        }
        {
            std::lock_guard lock(question_mutex_);
            if (pending_question_ && pending_question_->allow_free_text && !question_edit_) {
                if (auto created = TextEdit::create(false)) {
                    question_edit_.emplace(std::move(*created));
                }
            }
        }
        status = busy_ ? "景正在思考…" : "待命";
        request_frame();
    }

void App::cancel_question() {
        bool is_remote = false;
        std::string rid, rsid;
        {
            std::lock_guard lock(question_mutex_);
            if (question_displayed_) {
                question_displayed_->answer = jing::UserQuestionAnswer{};
                question_displayed_->answer.skipped = true;
                question_displayed_->answered = true;
                is_remote = question_displayed_->from_remote;
                rid = question_displayed_->request_id;
                rsid = question_displayed_->session_id;
                std::erase(question_queue_, question_displayed_);
            }
            (void)sync_question_queue_display_locked();
        }
        question_cv_.notify_all();
        if (is_remote) {
            send_remote_command(
                rpcmsg::encode_question(true, "", "", rid, rsid));
        }
        question_edit_.reset();
        request_frame();
    }

void App::refresh_goal() {
        if (!session_store) {
            goal_.reset();
            return;
        }
        goal_ = jing::read_goal(*session_store);
    }

void App::toggle_goal() {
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

void App::clear_goal() {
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

void App::pause_goal_for_stop() {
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

void App::manual_compact() {
        if (!agent || !session_store) {
            status = "会话不可用，无法压缩上下文";
            request_frame();
            return;
        }
        if (busy_ || view_worker_joinable()) {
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

void App::send_wish() {
        ensure_view_slot_binding();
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
        join_view_worker_if_done();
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
        // M3：人输入与 LAP wish.submit 共用的空闲投递入口——先封装 PromptEnvelope 投入本会话
        // SessionInbox，再由统一取件点弹出执行（单一存储真源）。
        const std::string inbox_sid = session_store ? session_store->current_id() : std::string{};
        auto inbox = gui_inbox_registry_.inbox_for(inbox_sid, 256);
        jing::PromptEnvelope env;
        env.session_id = inbox_sid;
        env.text = std::move(wish);
        env.intent = jing::PromptIntent::NextTurn;
        env.source = "gui.send_wish";
        env.reply_target = "gui";
        (void)inbox->try_push(std::move(env));
        if (auto popped = inbox->pop_next_turn()) {
            launch_worker(std::move(popped->text));
        }
    }

void App::notify_timer_changed() {
    timer_generation_.fetch_add(1, std::memory_order_relaxed);
    timer_pump_cv_.notify_all();
}

void App::finish_foreground_turn_after_join() {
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
                        if (storage_actor_ && session_store) {
                            jing::SessionStore *sp = session_store.get();
                            storage_actor_->post("turn_maintenance", [sp]() {
                                if (!sp) return;
                                (void)sp->archive_idle_sessions();
                                (void)sp->archive_idle_sessions(0, true);
                            });
                        }
                        status = compacted ? "上下文已压缩"
                                           : "上下文压缩失败";
                        request_frame();
                    return;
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
                    if (storage_actor_ && session_store) {
                        // DB-03：回合末冷归档与 btrfs 快照投递到 StorageActor 后台线程，
                        // UI 主线程仅 O(1) 投递不执行 syncfs/btrfs/VACUUM；同 key 自动合并防堆积。
                        jing::SessionStore *sp = session_store.get();
                        storage_actor_->post("turn_maintenance", [sp]() {
                            if (!sp) return;
                            (void)sp->archive_idle_sessions();
                            (void)sp->archive_idle_sessions(0, true);
                            auto snap = sp->automatic_snapshot(7);
                            if (!snap) {
                                std::fprintf(stderr,
                                    "jing: background snapshot failed: %s\n",
                                    snap.error().c_str());
                            }
                        });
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

}

void App::launch_compaction_worker() {
        ensure_view_slot_binding();
        if (!agent) {
            return;
        }
        reset_turn_approvals();
        auto state = std::make_shared<AgentWorkerState>();
        worker_state_ = state;
        agent->set_account_token(account ? account->token() : "");
        jing::Agent *worker_agent = agent.get();
        const std::string compact_sid = worker_agent->current_session_id();
        auto &slot = ensure_session_slot(compact_sid);
        if (slot.worker.joinable()) slot.worker.join();
        slot.agent = agent;
        slot.state = state;
        slot.tag = agent_tag;
        slot.running = true;
        slot.compaction_only = true;
        slot.activity = "压缩上下文…";
        slot.live_text.clear();
        slot.started_at = std::chrono::steady_clock::now();
        busy_ = true;
        slot.worker = std::thread([this, worker_agent, state, compact_sid] {
            auto post_compaction_event = [&](jing::AgentEvent ev) {
                ev.session_id = compact_sid;
                enqueue_agent_for(compact_sid, std::move(ev));
            };
            bool compacted = false;
            bool failed = false;
            try {
                compacted = worker_agent->compact_now();
            } catch (const std::exception &error) {
                failed = true;
                post_compaction_event(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "上下文",
                    .text = std::string("压缩上下文失败: ") +
                            error.what()});
            } catch (...) {
                failed = true;
                post_compaction_event(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "上下文",
                    .text = "压缩上下文失败"});
            }
            if (!compacted && !failed) {
                post_compaction_event(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "上下文",
                    .text = "没有可压缩的历史（需要至少两条消息且能缩小体积）"});
            }
            post_compaction_event(jing::AgentEvent{
                .kind = jing::AgentEventKind::turn_finished,
                .title = "景",
                .text = {}});
            state->finished.store(true);
            wake_ui();
        });
    }

void App::launch_worker(std::string wish) {
        ensure_view_slot_binding();
        if (!agent) {
            return;
        }
        if (!view_state_.pending_next_model.empty()) {
            const std::string m = view_state_.pending_next_model;
            std::string e = view_state_.pending_next_effort.empty()
                                ? "high"
                                : view_state_.pending_next_effort;
            view_state_.pending_next_model.clear();
            view_state_.pending_next_effort.clear();
            if (is_kimi_model(m) && e == "none") e = "low";
            if (session_store) {
                (void)session_store->set_model_settings(m, e);
            }
            agent->set_model(m);
            agent->set_reasoning_effort(e);
            apply_model_provider(m);
        }
        reset_turn_approvals();
        auto state = std::make_shared<AgentWorkerState>();
        worker_state_ = state;
        agent->set_account_token(account ? account->token() : "");
        jing::Agent *worker_agent = agent.get();
        jing::SessionStore *turn_store = session_store.get();
        const std::string turn_sid =
            turn_store ? turn_store->current_id() : std::string{};
        auto &slot = ensure_session_slot(turn_sid);
        if (slot.worker.joinable()) slot.worker.join();
        slot.agent = agent;
        slot.state = state;
        slot.tag = agent_tag;
        slot.running = true;
        slot.compaction_only = false;
        slot.activity = "正在思考…";
        slot.live_text.clear();
        slot.started_at = std::chrono::steady_clock::now();
        busy_ = true;
        slot.worker = std::thread([this, wish = std::move(wish),
                               worker_agent, turn_store, turn_sid, state] {
            try {
                (void)worker_agent->run_turn(wish);
            } catch (const std::exception &error) {
                enqueue_agent_for(turn_sid, jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "景",
                    .text = std::string("内部错误: ") + error.what()});
                enqueue_agent_for(turn_sid, jing::AgentEvent{
                    .kind = jing::AgentEventKind::turn_finished,
                    .title = "景",
                    .text = {}});
            } catch (...) {
                enqueue_agent_for(turn_sid, jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "景",
                    .text = "内部错误"});
                enqueue_agent_for(turn_sid, jing::AgentEvent{
                    .kind = jing::AgentEventKind::turn_finished,
                    .title = "景",
                    .text = {}});
            }
            // R5 DB-03：回合末历史落盘在回合 worker 线程内完成（finished 置位之前），
            // 与 RPC 在 worker 回调落盘同一模式——UI 主线程收到 finished 时历史已落盘，
            // 但 UI 主线程零全量序列化、零压缩、零 SQLite 写事务阻塞。
            if (turn_store != nullptr && !turn_sid.empty()) {
                try {
                    const nlohmann::json snap = worker_agent->history();
                    bool need_resync = false;
                    if (turn_store->save_history_snapshot_for(turn_sid, snap,
                                                              &need_resync)) {
                        state->history_persisted.store(true,
                                                      std::memory_order_release);
                        if (need_resync &&
                            worker_agent->current_session_id() == turn_sid) {
                            (void)worker_agent->set_history(
                                turn_store->stored_history_for(turn_sid));
                        }
                    }
                } catch (...) {
                }
            }
            state->finished.store(true);
            wake_ui();
        });
    }

bool App::create_foreground_agent() {
        if (!session_store || !agent_factory) {
            return false;
        }
        const std::string sid = session_store->current_id();
        if (sid.empty()) return false;
        return bind_view_to_session(sid);
    }

std::size_t App::background_task_row_count() const {
        return std::min<std::size_t>(active_background_slots().size(), 3);
    }

App::BackgroundTurn *App::slot_for(const std::string &session_id) const {
        if (session_id.empty()) return nullptr;
        for (const auto &slot : background_turns_) {
            if (slot && slot->session_id == session_id) {
                return slot.get();
            }
        }
        return nullptr;
    }

App::BackgroundTurn *App::view_slot() const {
        if (bound_slot_sid_.empty()) return nullptr;
        return slot_for(bound_slot_sid_);
    }

App::BackgroundTurn &App::ensure_session_slot(const std::string &session_id) {
        for (auto &slot : background_turns_) {
            if (slot && slot->session_id == session_id) {
                return *slot;
            }
        }
        auto slot = std::make_unique<BackgroundTurn>();
        slot->session_id = session_id;
        slot->title = session_store ? session_store->current_title()
                                    : std::string{};
        slot->started_at = std::chrono::steady_clock::now();
        slot->activity = "空闲";
        auto tag = std::make_shared<SessionTag>();
        tag->id = session_id; // Fixed forever for this slot.
        tag->foreground.store(false);
        {
            std::lock_guard<std::mutex> plock(timer_pump_mutex_);
            auto created = agent_factory ? agent_factory(tag) : nullptr;
            tag->agent.store(created.get());
            slot->agent = std::move(created);
        }
        slot->tag = tag;
        if (slot->agent) {
            slot->agent->set_session_id(session_id);
            if (session_store) {
                const auto hist =
                    session_store->stored_history_for(session_id);
                if (hist.is_array() && !hist.empty()) {
                    (void)slot->agent->set_history(hist);
                }
            }
            slot->initialized = true;
        }
        background_turns_.push_back(std::move(slot));
        return *background_turns_.back();
    }

bool App::bind_view_to_session(const std::string &session_id) {
        if (!session_store || session_id.empty() || !agent_factory) {
            return false;
        }
        auto &slot = ensure_session_slot(session_id);
        for (auto &other : background_turns_) {
            if (other && other->tag) {
                other->tag->foreground.store(
                    other->session_id == session_id);
            }
        }
        agent = slot.agent; // shared_ptr alias to the fixed per-session Agent.
        agent_tag = slot.tag;
        worker_state_ = slot.state;
        busy_ = slot.running;
        bound_slot_sid_ = session_id;
        turn_finish_pending_ = false;
        turn_cancelled_ = false;
        if (slot.running) {
            compaction_only_turn_ = slot.compaction_only;
            live_assistant_ = slot.live_text;
            ++live_assistant_generation_;
            status = slot.activity.empty() ? "景正在思考…" : slot.activity;
        } else {
            if (slot.worker.joinable() &&
                (!slot.state || slot.state->finished.load())) {
                slot.worker.join();
            }
            worker_state_.reset();
            slot.state.reset();
            compaction_only_turn_ = false;
            compaction_only_succeeded_ = false;
            live_assistant_.clear();
            ++live_assistant_generation_;
        }
        world_dirty_ = true;
        return true;
    }

void App::ensure_view_slot_binding() {
        if (!session_store || remote_session_mode()) {
            return;
        }
        const std::string cur = session_store->current_id();
        if (!cur.empty() && cur != bound_slot_sid_) {
            (void)bind_view_to_session(cur);
        }
    }

bool App::view_worker_joinable() const {
        const BackgroundTurn *s = view_slot();
        return s && s->worker.joinable();
    }

void App::join_view_worker_if_done() {
        BackgroundTurn *s = view_slot();
        if (s && s->worker.joinable() && s->state &&
            s->state->finished.load(std::memory_order_acquire)) {
            s->worker.join();
        }
    }

std::vector<App::BackgroundTurn *> App::active_background_slots() const {
        std::vector<BackgroundTurn *> out;
        const std::string cur =
            session_store ? session_store->current_id() : std::string{};
        for (const auto &slot : background_turns_) {
            if (slot && slot->running &&
                slot->session_id != cur) {
                out.push_back(slot.get());
            }
        }
        return out;
    }

bool App::session_slot_is_running(std::string_view session_id) const {
        for (const auto &slot : background_turns_) {
            if (slot && slot->session_id == session_id) {
                return slot->running;
            }
        }
        return false;
    }

bool App::session_is_running_background(std::string_view session_id) const {
        const std::string cur =
            session_store ? session_store->current_id() : std::string{};
        return session_id != cur && session_slot_is_running(session_id);
    }

void App::finish_background_turn(const std::string &session_id) {
        BackgroundTurn *slot = slot_for(session_id);
        if (!slot) {
            return;
        }
        const std::string finished_title =
            slot->title.empty() ? session_title_for(session_id)
                                : slot->title;
        if (slot->worker.joinable()) {
            slot->worker.join();
        }
        slot->running = false;
        slot->compaction_only = false;
        slot->live_text.clear();
        slot->activity = "空闲";
        if (slot->state) {
            slot->state.reset();
        }
        if (session_store && session_store->has_current() &&
            session_id != session_store->current_id()) {
            // Record completion only in the background session's own log;
            // never inject into the current view's conversation stream.
            (void)session_store->append_to(
                session_id, Entry::Channel::system,
                Entry::Kind::process, "后台 · 完成",
                "会话在后台完成了回合；切回该会话可查看结果。");
        }
        if (!last_background_reply_.empty()) {
            if (window_unattended()) {
                notify_desktop("后台会话已完成回合",
                               last_background_reply_);
            }
            last_background_reply_.clear();
        }
        if (!busy_) {
            status = "后台会话「" + ellipsize_utf8(finished_title, 24) +
                     "」已完成回合";
        }
        world_dirty_ = true;
        request_frame();
    }

void App::handle_background_event(const std::string &session_id, const jing::AgentEvent &event) {
        if (!session_store || session_id.empty()) {
            return;
        }
        const auto append = [&](Entry::Channel channel, Entry::Kind kind,
                                std::string title, std::string text) {
            (void)session_store->append_to(
                session_id, channel, kind, std::move(title),
                std::move(text));
            world_dirty_ = true;
        };
        BackgroundTurn *turn = slot_for(session_id);
        if (turn) {
            switch (event.kind) {
                case jing::AgentEventKind::reasoning_delta:
                    turn->activity = "正在思考…";
                    break;
                case jing::AgentEventKind::assistant_delta:
                    append_live_text(turn->live_text, event.text, 32000);
                    turn->activity = "正在回答…";
                    break;
                case jing::AgentEventKind::tool_call_delta:
                    turn->live_text.clear();
                    turn->activity = "正在准备工具…";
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
        }
        switch (event.kind) {
            case jing::AgentEventKind::assistant_message:
                append(Entry::Channel::conversation,
                       Entry::Kind::assistant, "景", event.text);
                if (turn) {
                    turn->activity = "已回复";
                    turn->live_text.clear();
                }
                last_background_reply_ = event.text;
                break;
            case jing::AgentEventKind::tool_call:
                append(Entry::Channel::system, Entry::Kind::process,
                       event.title, event.text);
                if (turn) {
                    turn->live_text.clear();
                    turn->activity =
                        "调用工具 · " +
                        tool_step_label(event.title, event.text);
                }
                break;
            case jing::AgentEventKind::tool_result:
                append(Entry::Channel::system, Entry::Kind::tool,
                       event.title, event.text);
                if (turn) {
                    turn->activity = "处理工具结果…";
                }
                break;
            case jing::AgentEventKind::error:
                append(Entry::Channel::conversation,
                       Entry::Kind::error,
                       error_event_title(event.title, event.text),
                       event.text);
                if (turn) turn->live_text.clear();
                if (window_unattended()) {
                    notify_desktop("后台会话遇到错误", event.text, 2);
                }
                break;
            case jing::AgentEventKind::compaction:
                append(Entry::Channel::system, Entry::Kind::process,
                       "上下文 · 压缩", event.text);
                break;
            case jing::AgentEventKind::tool_output:
                append(Entry::Channel::system, Entry::Kind::tool,
                       event.title == "stderr" ? "shell · stderr"
                                               : "shell · stdout",
                       event.text);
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
                // CC-04（R3）：不在事件到达时阻塞 UI join 未退出 worker；
                // 由 drain 尾部检查 state->finished 后再收尾。
                break;
            default:
                break;
        }
        request_frame();
    }

bool App::start_goal_round(const jing::Goal &goal) {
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

bool App::maybe_continue_goal() {
        if (shutting_down() || busy_ || view_worker_joinable() || !agent ||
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

bool App::maybe_fire_timer() {
        if (!agent || !session_store || busy_ ||
            view_worker_joinable() || shutting_down()) {
            return false;
        }
        auto timer = agent->take_due_timer(main_now_unix_ms());
        if (!timer) {
            return false;
        }
        const std::string timer_sid = timer->session_id.empty()
                                          ? session_store->current_id()
                                          : timer->session_id;
        if (!timer_sid.empty() &&
            timer_sid != session_store->current_id()) {
            // CC-03：非当前会话定时器到期定向写回归属会话事件流，不占前台、不污染当前会话。
            const std::string wish_bg =
                "【定时触发 " + timer->id + "】" + timer->prompt;
            (void)session_store->append_to(
                timer_sid, Entry::Channel::conversation,
                Entry::Kind::process, "定时 · 触发", wish_bg);
            world_dirty_ = true;
            request_frame();
            return true;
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
        {
            auto inbox = gui_inbox_registry_.inbox_for(timer_sid, 256);
            jing::PromptEnvelope env;
            env.session_id = timer_sid;
            env.text = wish;
            env.intent = jing::PromptIntent::NextTurn;
            env.source = "timer";
            (void)inbox->try_push(std::move(env));
            if (auto popped = inbox->pop_next_turn()) {
                launch_worker(std::move(popped->text));
            }
        }
        return true;
    }

void App::start_timer_pump() {
        if (timer_pump_.joinable() || !agent) {
            return;
        }
        timer_pump_ = std::jthread([this](std::stop_token stop) {
            while (!stop.stop_requested() && !shutting_down_.load()) {
                const std::uint64_t gen_at_start =
                    timer_generation_.load(std::memory_order_relaxed);
                std::int64_t wait_ms = 500;
                std::shared_ptr<jing::Agent> pump_agent;
                {
                    std::lock_guard<std::mutex> plock(timer_pump_mutex_);
                    pump_agent = agent;
                }
                if (pump_agent) {
                    const auto due = pump_agent->next_timer_due_unix_ms();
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
                    [&, gen_at_start] {
                        return stop.stop_requested() ||
                               timer_generation_.load(std::memory_order_relaxed) != gen_at_start;
                    });
            }
        });
    }

bool App::cancel_current_turn() {
        if (!agent || !busy_) {
            return false;
        }
        if (remote_session_mode() && remote_link_closed_) {
            status = "远端会话连接已断开";
            push_toast("远端会话连接已断开", "cloud-off", true);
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

void App::shutdown() {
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
        teardown_agency_event_loop();
        if (timer_pump_.joinable()) {
            timer_pump_.request_stop();
            timer_pump_cv_.notify_all();
            timer_pump_.join();
        } else {
            timer_pump_cv_.notify_all();
        }
        scroll_animation_active_.store(false);
        (void)scroll_timer_source_.cancel();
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
        for (auto &slot : background_turns_) {
            if (slot && slot->worker.joinable()) {
                slot->worker.join();
            }
        }
        persist_agent_history();
        frame_snapshot.detach();
        if (host_ != nullptr) {
            libliui_agency_host_destroy(host_);
            host_ = nullptr;
            world_ = nullptr;
        }
    }

void App::handle_window_close() {
        if (tray_ != nullptr && !shutting_down_.load()) {
            hide_window_to_tray(false);
            return;
        }
        shutdown();
        if (application != nullptr) {
            (void)application->stop();
        }
    }

void App::notify_desktop(std::string summary, std::string body, 
                        std::uint8_t urgency) {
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

std::string App::agent_hide_window() {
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

std::string App::agent_restore_window() {
        if (!tray_available_.load()) {
            return agent_window_result_json(
                AgentWindowResult::tray_unavailable);
        }
        return agent_window_result_json(
            request_agent_window_action(AgentWindowAction::restore));
    }

bool App::agent_tool_allowed(std::string_view name) {
        if (name.starts_with("desktop_") &&
            name != "desktop_control_status") {
            return desktop_public_state_.load() ==
                   LIBLIUI_DESKTOP_SESSION_READY;
        }
        return true;
    }

std::string App::agent_tool_result_preview(std::string_view name, std::string_view result) {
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

nlohmann::json App::agent_local_resource_status() {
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

void App::start_directory_picker(PathPickerTarget target) {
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

bool App::set_workspace_root_path(const std::string &path) {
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

void App::apply_path_picker_result(const PathPickerResult &result) {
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

bool App::helper_auth_cache_enabled() const {
        return session_store &&
               session_store
                       ->app_setting(
                           "btrfs_helper_authorization_cache")
                       .value_or("0") == "1";
    }

void App::toggle_helper_auth_cache() {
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

bool App::state_retention_enabled() const {
        return session_store &&
               session_store
                       ->app_setting("state_retention_enabled")
                       .value_or(std::string("1")) != "0";
    }

void App::toggle_state_retention() {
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

std::uint64_t App::filesystem_free_bytes(std::filesystem::path path) {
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

void App::select_permission_mode(jing::PermissionMode mode, std::string actor) {
        if (busy_) {
            permission_menu_open_ = false;
            status = "回合运行中，权限模式请在回合结束后切换";
            request_frame();
            return;
        }
        if (!agent || !session_store) {
            return;
        }
        const jing::PermissionMode before_perm_for_trace = agent->permission_mode();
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
        const std::string prev_key(jing::permission_mode_key(before_perm_for_trace));
        agent->set_permission_mode(mode);
        permission_menu_open_ = false;
        record_actor_change("权限模式 · 变更留痕", actor,
                            "permission_mode: " + prev_key + " -> " + key +
                            "（" + permission_label(before_perm_for_trace) + " -> " + permission_label(mode) + "）");
        status = "权限已切换为 " + permission_label(mode);
        request_frame();
    }

std::string App::permission_label(jing::PermissionMode mode) const {
        const std::string_view key = jing::permission_mode_key(mode);
        for (std::size_t index = 0;
             index < kPermissionKeys.size(); ++index) {
            if (kPermissionKeys[index] == key) {
                return std::string(kPermissionLabels[index]);
            }
        }
        return std::string(key);
    }

std::string App::reasoning_label(std::string_view effort) const {
        for (std::size_t index = 0;
             index < kReasoningEfforts.size(); ++index) {
            if (kReasoningEfforts[index] == effort) {
                return std::string(kReasoningLabels[index]);
            }
        }
        return std::string(effort);
    }

libliui::ui::DocumentHitTester *App::document_hit_tester() {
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

std::uint64_t App::branchable_entry_at(TextContextMenuTarget target, float x, float y) const {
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

void App::set_card_entry_expanded(std::uint64_t entry_id, bool expanded) {
        if (entry_id == 0) {
            return;
        }
        view_state_.card_expanded_map[entry_id] = expanded;
        conversation_view_cache_.invalidate_documents();
        system_view_cache_.invalidate_documents();
        world_dirty_ = true;
    }

bool App::toggle_process_fold(std::uint64_t entry_id) {
        if (!session_store || entry_id == 0) {
            return false;
        }
        const auto entries = session_store->entries_snapshot();
        if (!entries) {
            return false;
        }
        bool found_process = false;
        for (const Entry &e : *entries) {
            if (e.id == entry_id) {
                found_process = (e.kind == Entry::Kind::process &&
                                 e.channel == Entry::Channel::conversation);
                break;
            }
        }
        if (!found_process) {
            return false;
        }
        const bool currently_expanded =
            !collapsed_process_entries_.contains(entry_id) &&
            (!view_state_.reasoning_auto_fold ||
             expanded_process_entries_.contains(entry_id));
        if (currently_expanded) {
            expanded_process_entries_.erase(entry_id);
            collapsed_process_entries_.insert(entry_id);
            status = "已收起思考过程";
        } else {
            expanded_process_entries_.insert(entry_id);
            collapsed_process_entries_.erase(entry_id);
            status = "已展开思考过程";
        }
        conversation_view_cache_.invalidate_documents();
        system_view_cache_.invalidate_documents();
        world_dirty_ = true;
        request_frame();
        return true;
    }

bool App::toggle_entry_at(const PointerEvent &event, Entry::Channel channel) {
        if (!session_store) {
            return false;
        }
        const Rect viewport =
            channel == Entry::Channel::conversation
                ? conversation_viewport_rect()
                : system_rect();
        if (!contains(viewport, event.x, event.y)) {
            if (channel == Entry::Channel::system) {
            }
            return false;
        }
        TextPoint point;
        const bool pos_ok = text_position_at(channel, event.x, event.y, point, false);
        const auto entries = session_store->entries_snapshot();
        if (!entries) {
            return false;
        }
        EntryViewCache &cache =
            channel == Entry::Channel::conversation
                ? conversation_view_cache_
                : system_view_cache_;
        if (!pos_ok || point.entry >= entries->size()) {
            // 折叠卡片交互兜底：点在头部行文字右侧空白处也应视为点击该条目的头部行（block 0），
            // 不要求像素精确落在某个字符上。按槽位垂直区间映射到源 entry 下标。
            const float y_content =
                event.y - viewport.y + 0.0f;
            (void)y_content;
            const float sc = (channel == Entry::Channel::conversation)
                                 ? conversation_scroll_ : system_scroll_;
            const float yc = event.y - viewport.y + sc;
            const std::size_t count = cache.entry_count();
            bool found_slot = false;
            for (std::size_t sl = 0; sl < count; ++sl) {
                float off = 0.0f, h = 0.0f;
                if (!cache.entry_metrics(sl, off, h)) {
                    continue;
                }
                if (yc >= off && yc < off + h) {
                    const auto src_idx = cache.source_index_for_slot(sl);
                    if (src_idx && *src_idx < entries->size()) {
                        point.entry = *src_idx;
                        point.block = (yc - off < 38.0f) ? 0u : 1u;
                        found_slot = true;
                    }
                    break;
                }
            }
            if (!found_slot) {
                return false;
            }
        }
        const Entry &entry = (*entries)[point.entry];
        if (channel == Entry::Channel::system) {
        }
        if (channel == Entry::Channel::conversation &&
            entry.kind == Entry::Kind::process) {
            const bool expanded =
                !collapsed_process_entries_.contains(entry.id) &&
                (!view_state_.reasoning_auto_fold ||
                 expanded_process_entries_.contains(entry.id));
            if (expanded && point.block != 0) {
                return false;
            }
            return toggle_process_fold(entry.id);
        }
        if (tool_entry_collapsible(entry) && entry.id != 0 &&
            (!card_entry_is_expanded(entry.id) || point.block == 0)) {
            const bool next_expanded = !card_entry_is_expanded(entry.id);
            set_card_entry_expanded(entry.id, next_expanded);
            status = next_expanded ? "已展开工具条目" : "已收起工具条目";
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
        if (card_entry_is_expanded(entry.id)) {
            set_card_entry_expanded(entry.id, false);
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
            set_card_entry_expanded(entry.id, true);
            status = "已展开附件全文";
        }
        cache.invalidate_documents();
        world_dirty_ = true;
        request_frame();
        return true;
    }

bool App::copy_entry_by_id(std::uint64_t entry_id, 
                          std::string_view copied_status) {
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
        mark_copy_feedback("entry:" + std::to_string(entry_id));
        status = std::string(copied_status);
        push_toast("已复制到剪贴板", "copy", false);
        request_frame();
        return true;
    }

bool App::activate_document_link(float x, float y) {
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
        const auto link = tester->link_at(
                document.desc,
                entry_doc_layout_width(entry.kind, content_width),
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
                if (card_entry_is_expanded(entry.id) &&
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
            mark_copy_feedback("code:" + std::to_string(entry.id) + ":" + std::string(target));
                push_toast("已复制代码", "copy", false);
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
        constexpr std::string_view export_entry_prefix =
            "jing-export-entry:";
        if (target.starts_with(export_entry_prefix)) {
            std::uint64_t entry_id = 0;
            const std::string_view digits =
                target.substr(export_entry_prefix.size());
            bool valid = !digits.empty();
            for (const char c : digits) {
                if (c < '0' || c > '9') {
                    valid = false;
                    break;
                }
                entry_id = entry_id * 10 +
                           static_cast<std::uint64_t>(c - '0');
            }
            if (valid && session_store) {
                const auto entries = session_store->entries_snapshot();
                bool ok_export = false;
                if (entries) {
                    for (const Entry &e : *entries) {
                        if (e.id == entry_id) {
                            try {
                                const std::string dir =
                                    session_root() + "/exports";
                                std::filesystem::create_directories(dir);
                                const std::string path =
                                    dir + "/message-" +
                                    std::to_string(entry_id) + ".md";
                                std::ofstream out(path, std::ios::binary |
                                                            std::ios::trunc);
                                out << e.text;
                                ok_export = out.good();
                            } catch (...) {
                                ok_export = false;
                            }
                            break;
                        }
                    }
                }
                status = ok_export ? "已导出此条到状态目录 exports/"
                                   : "导出此条失败";
                                   push_toast(status, ok_export ? "download" : "circle-alert",
                           !ok_export);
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
                const bool next_exp =
                    !card_entry_is_expanded(entry_id);
                set_card_entry_expanded(entry_id, next_exp);
                status = next_exp ? "已展开完整输出" : "已收起完整输出";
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

std::uint64_t App::entry_id_at_point(TextContextMenuTarget target, float x, float y) {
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
        bool pos_ok = text_position_at(channel, x, y, point, all_channels);
        const auto entries = session_store->entries_snapshot();
        if (!entries) {
            return 0;
        }
        if (!pos_ok || point.entry >= entries->size()) {
            const bool use_sys = (channel == Entry::Channel::system && !all_channels);
            const Rect viewport = all_channels ? conversation_viewport_rect()
                : (use_sys ? system_rect() : conversation_viewport_rect());
            EntryViewCache &vcache = all_channels ? trajectory_view_cache_
                : (use_sys ? system_view_cache_ : conversation_view_cache_);
            const float sc = all_channels ? trajectory_scroll_
                : (use_sys ? system_scroll_ : conversation_scroll_);
            if (contains(viewport, x, y)) {
                const float yc = y - viewport.y + sc;
                const std::size_t cnt = vcache.entry_count();
                for (std::size_t sl = 0; sl < cnt; ++sl) {
                    float off = 0.0f, h = 0.0f;
                    if (!vcache.entry_metrics(sl, off, h)) continue;
                    if (yc >= off && yc < off + h) {
                        const auto src_idx = vcache.source_index_for_slot(sl);
                        if (src_idx && *src_idx < entries->size()) {
                            return (*entries)[*src_idx].id;
                        }
                        break;
                    }
                }
            }
            return 0;
        }
        return (*entries)[point.entry].id;
    }

bool App::sidebar_session_at(float x, float y, std::string &id, bool &archived) const {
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

std::optional<Rect> App::session_hover_ellipsis_rect() const {
        if (!session_store || search_active() || !view_state_.pointer_inside ||
            model_menu_open_ || permission_menu_open_ ||
            session_context_menu_open_) {
            return std::nullopt;
        }
        const float px = view_state_.pointer_x;
        const float py = view_state_.pointer_y;
        const Rect view = sidebar_session_viewport();
        if (!contains(view, px, py)) {
            return std::nullopt;
        }
        std::string hit_id;
        bool archived = false;
        if (!sidebar_session_at(px, py, hit_id, archived)) {
            return std::nullopt;
        }
        const auto session_snapshot = session_store->sessions_snapshot();
        if (!session_snapshot) {
            return std::nullopt;
        }
        const auto &sessions = *session_snapshot;
        const auto &items = cached_sidebar_session_items(session_snapshot);
        float row_y = view.y - sidebar_scroll_;
        for (const SidebarSessionItem &item : items) {
            if (!item.header && item.session_index < sessions.size() &&
                sessions[item.session_index].id == hit_id) {
                return sidebar_session_ellipsis_rect(view, row_y);
            }
            row_y += item.height;
        }
        return std::nullopt;
    }

bool App::handle_column_splitter_pointer(const PointerEvent &event) {
        const float w = window_width;
        const float h = window_height;
        const auto layout = compute_layout_snapshot(w, h, view_state_);
        const float left_w = layout.sidebar.width;
        const float right_w = layout.right.width;
        const ColumnSplitterSpec left_spec = left_column_splitter_for(
            w, h, left_w, right_w, view_state_.splitter_left_hovered,
            view_state_.splitter_left_dragging);
        const ColumnSplitterSpec right_spec = right_column_splitter_for(
            w, h, left_w, right_w, view_state_.splitter_right_hovered,
            view_state_.splitter_right_dragging);

        if (view_state_.splitter_left_dragging ||
            view_state_.splitter_right_dragging) {
            const bool is_left = view_state_.splitter_left_dragging;
            const ColumnSplitterSpec &spec =
                is_left ? left_spec : right_spec;
            if (event.type == PointerEventType::move && !event.cancelled) {
                const auto ratio =
                    libliui::ui::splitter_drag_ratio(spec.desc, spec.area,
                                                     event.x, event.y);
                if (ratio) {
                    const float first_size =
                        (*ratio) * (spec.area.width - spec.desc.thickness);
                    const float center_offset =
                        first_size + spec.desc.thickness * 0.5f;
                    if (is_left) {
                        float l = left_w, r = right_w;
                        const float desired_l = std::max(0.0f, center_offset);
                        // 只写左偏好，绝不改右偏好；右栏偏好原值传给 pair 计算验证不挤爆中栏。
                        float tmp_r = 0.0f;
                        view_state_.sidebar_width_px =
                            std::clamp(desired_l, 200.0f,
                                       std::max(200.0f, std::min(380.0f, w * 0.34f)));
                        resolve_column_pair_for(w, view_state_.sidebar_width_px,
                                                view_state_.right_width_px,
                                                l, tmp_r);
                        (void)r;
                    } else {
                        const float desired_r = std::max(
                            0.0f, spec.area.width - center_offset);
                        view_state_.right_width_px =
                            std::clamp(desired_r, 280.0f,
                                       std::max(280.0f, std::min(560.0f, w * 0.44f)));
                    }
                }
                if (std::abs(event.x - splitter_drag_start_x_) > 2.0f) {
                    if (is_left) {
                        view_state_.splitter_left_moved = true;
                    } else {
                        view_state_.splitter_right_moved = true;
                    }
                }
                set_column_width_overrides(view_state_.sidebar_width_px,
                                           view_state_.right_width_px);
                if (window) {
                    (void)window->set_cursor(libliui::core::Cursor::e_resize);
                }
                request_frame();
                return true;
            }
            if (event.type == PointerEventType::release ||
                event.type == PointerEventType::leave || event.cancelled) {
                const bool moved = is_left ? view_state_.splitter_left_moved
                                           : view_state_.splitter_right_moved;
                if (is_left) {
                    view_state_.splitter_left_dragging = false;
                    view_state_.splitter_left_moved = false;
                } else {
                    view_state_.splitter_right_dragging = false;
                    view_state_.splitter_right_moved = false;
                }
                // 仅在真实拖拽位移后于拖拽结束时写一次 app_settings，不每帧写 SQLite。
                if (moved && session_store) {
                    const int save_px = static_cast<int>(std::lround(
                        is_left ? view_state_.sidebar_width_px
                                : view_state_.right_width_px));
                    (void)session_store->set_app_setting(
                        is_left ? "sidebar_width" : "right_width",
                        std::to_string(save_px));
                }
                update_column_splitter_hover(event.x, event.y);
                request_frame();
                return true;
            }
            return true;
        }

        if (event.type == PointerEventType::press &&
            event.button == PointerButton::left) {
            const auto left_hit = libliui::ui::hit_splitter(
                left_spec.desc, left_spec.area, event.x, event.y);
            bool right_hit_bool = false;
            if (!view_state_.right_panel_collapsed) {
                const auto rh = libliui::ui::hit_splitter(
                    right_spec.desc, right_spec.area, event.x, event.y);
                right_hit_bool = rh && *rh;
            }
            const bool hit_l = left_hit && *left_hit;
            const bool hit_r = !hit_l && right_hit_bool;
            if (!hit_l && !hit_r) {
                return false;
            }
            const bool is_left = hit_l;
            // 双击分隔条恢复默认栏宽（清除用户覆盖偏好并持久化 "0"）。
            if (event.click_count == 2 || event.double_click) {
                if (is_left) {
                    view_state_.sidebar_width_px = 0.0f;
                } else {
                    view_state_.right_width_px = 0.0f;
                }
                if (session_store) {
                    (void)session_store->set_app_setting(
                        is_left ? "sidebar_width" : "right_width", "0");
                }
                set_column_width_overrides(view_state_.sidebar_width_px,
                                           view_state_.right_width_px);
                update_column_splitter_hover(event.x, event.y);
                status = is_left ? "已恢复左栏默认宽度" : "已恢复右栏默认宽度";
                request_frame();
                return true;
            }
            model_menu_open_ = false;
            permission_menu_open_ = false;
            session_context_menu_open_ = false;
            if (is_left) {
                view_state_.splitter_left_dragging = true;
                view_state_.splitter_left_moved = false;
            } else {
                view_state_.splitter_right_dragging = true;
                view_state_.splitter_right_moved = false;
            }
            splitter_drag_start_x_ = event.x;
            splitter_press_offset_x_ = event.x;
            (void)splitter_press_offset_x_;
            if (window) {
                (void)window->set_cursor(libliui::core::Cursor::e_resize);
            }
            request_frame();
            return true;
        }
        return false;
    }

void App::update_column_splitter_hover(float x, float y) {
        bool lh = false, rh = false;
        if (!model_menu_open_ && !permission_menu_open_ &&
            !session_context_menu_open_ && view_state_.pointer_inside &&
            !view_state_.splitter_left_dragging &&
            !view_state_.splitter_right_dragging) {
            const auto layout = compute_layout_snapshot(
                window_width, window_height, view_state_);
            const ColumnSplitterSpec ls = left_column_splitter_for(
                window_width, window_height, layout.sidebar.width,
                layout.right.width, false, false);
            const ColumnSplitterSpec rs = right_column_splitter_for(
                window_width, window_height, layout.sidebar.width,
                layout.right.width, false, false);
            const auto lhit = libliui::ui::hit_splitter(ls.desc, ls.area, x, y);
            const auto rhit = libliui::ui::hit_splitter(rs.desc, rs.area, x, y);
            lh = lhit && *lhit;
            rh = !lh && rhit && *rhit;
        }
        const bool changed =
            (lh != view_state_.splitter_left_hovered) ||
            (rh != view_state_.splitter_right_hovered);
        view_state_.splitter_left_hovered = lh;
        view_state_.splitter_right_hovered = rh;
        if (lh || rh) {
            if (window) {
                (void)window->set_cursor(libliui::core::Cursor::e_resize);
            }
        } else if (changed && content_pan_target_ == ContentPanTarget::none) {
            if (window) {
                (void)window->set_cursor(libliui::core::Cursor::arrow);
            }
        }
        if (changed) {
            request_frame();
        }
    }

void App::handle_touch(const TouchEvent &event) {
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

void App::handle_pointer(const PointerEvent &event) {
        HumanInputWorldSyncGuard human_sync_guard{this};
        feed_pointer_to_behavior(event);
        if (event.type == PointerEventType::move) {
            view_state_.menu_key_nav = false;
        }
        if (view_state_.splitter_left_dragging ||
            view_state_.splitter_right_dragging) {
            (void)handle_column_splitter_pointer(event);
            return;
        }
        const auto layout = compute_layout_snapshot(
            window_width, window_height, view_state_);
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
        if (!active_confirm_kind().empty()) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(delete_session_confirm_ok_rect(), event.x,
                             event.y)) {
                    confirm_active_confirm_dialog();
                } else if (contains(delete_session_confirm_cancel_rect(),
                                    event.x, event.y)) {
                    close_active_confirm_dialog(true);
                }
            }
            return;
        }
        if (archive_panel_open_ && !pending_question_ &&
            !approval_command_) {
            if (event.type == PointerEventType::scroll) {
                const std::size_t total = archive_sessions_snapshot_.size();
                const std::size_t max_scroll = total > archive_panel_rows ? total - archive_panel_rows : 0;
                if (archive_scroll_ > max_scroll) archive_scroll_ = max_scroll;
                const std::size_t prev_scroll = archive_scroll_;
                if (event.scroll_y > 0.0f && archive_scroll_ < max_scroll) {
                    ++archive_scroll_;
                } else if (event.scroll_y < 0.0f && archive_scroll_ > 0) {
                    --archive_scroll_;
                }
                if (archive_scroll_ != prev_scroll &&
                    view_state_.focused_control_id.rfind("jing.archive.", 0) == 0) {
                    view_state_.focused_control_id.clear();
                    for (auto &kv : button_states_) kv.second.focused = false;
                }
                request_frame();
                return;
            }
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(archive_close_rect(), event.x, event.y)) {
                    archive_panel_open_ = false;
                    request_frame();
                    return;
                }
                const std::size_t total = archive_sessions_snapshot_.size();
                const std::size_t max_scroll = total > archive_panel_rows ? total - archive_panel_rows : 0;
                if (archive_scroll_ > max_scroll) archive_scroll_ = max_scroll;
                const std::size_t visible_rows = std::min<std::size_t>(total, archive_panel_rows);
                for (std::size_t slot = 0; slot < visible_rows; ++slot) {
                    const std::size_t index = archive_scroll_ + slot;
                    if (contains(archive_open_rect(slot), event.x, event.y)) {
                        const std::string id = archive_sessions_snapshot_[index].id;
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
            if (event.type == PointerEventType::scroll) {
                const std::size_t total = operations_snapshot_.size();
                const std::size_t max_scroll = total > operations_panel_rows ? total - operations_panel_rows : 0;
                if (operations_scroll_ > max_scroll) operations_scroll_ = max_scroll;
                const std::size_t prev_scroll = operations_scroll_;
                if (event.scroll_y > 0.0f && operations_scroll_ < max_scroll) {
                    ++operations_scroll_;
                } else if (event.scroll_y < 0.0f && operations_scroll_ > 0) {
                    --operations_scroll_;
                }
                if (operations_scroll_ != prev_scroll &&
                    view_state_.focused_control_id.rfind("jing.operations.", 0) == 0) {
                    view_state_.focused_control_id.clear();
                    for (auto &kv : button_states_) kv.second.focused = false;
                }
                request_frame();
                return;
            }
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(operations_close_rect(), event.x,
                             event.y)) {
                    operations_panel_open_ = false;
                    request_frame();
                    return;
                }
                const std::size_t total = operations_snapshot_.size();
                const std::size_t max_scroll = total > operations_panel_rows ? total - operations_panel_rows : 0;
                if (operations_scroll_ > max_scroll) operations_scroll_ = max_scroll;
                const std::size_t visible_rows = std::min<std::size_t>(total, operations_panel_rows);
                for (std::size_t slot = 0; slot < visible_rows; ++slot) {
                    const std::size_t index = operations_scroll_ + slot;
                    const jing::Operation &operation = operations_snapshot_[index];
                    if (operation.tool == "shell" &&
                        jing::shell_command_read_only(operation.command) &&
                        contains(operations_replay_rect(slot), event.x, event.y)) {
                        if (agent) {
                            const std::string replay =
                                agent->replay_read_only_command(operation.command);
                            status = "重放只读命令: " + ellipsize_utf8(replay, 100);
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
            if (event.type == PointerEventType::scroll) {
                const Rect card_a = memory_notes_card_rect();
                const Rect card_b = memory_todos_card_rect();
                const float mid_x = (card_a.x + card_a.width + card_b.x) * 0.5f;
                if (event.x < mid_x) {
                    const std::size_t total = memory_notes_snapshot_.size();
                    const std::size_t max_scroll = total > memory_notes_panel_rows ? total - memory_notes_panel_rows : 0;
                    if (memory_notes_scroll_ > max_scroll) memory_notes_scroll_ = max_scroll;
                    const std::size_t prev_scroll = memory_notes_scroll_;
                    if (event.scroll_y > 0.0f && memory_notes_scroll_ < max_scroll) {
                        ++memory_notes_scroll_;
                    } else if (event.scroll_y < 0.0f && memory_notes_scroll_ > 0) {
                        --memory_notes_scroll_;
                    }
                    if (memory_notes_scroll_ != prev_scroll &&
                        view_state_.focused_control_id.rfind("jing.memory.", 0) == 0) {
                        view_state_.focused_control_id.clear();
                        for (auto &kv : button_states_) kv.second.focused = false;
                    }
                } else {
                    const std::size_t total = todo_snapshot_.size();
                    const std::size_t max_scroll = total > memory_todos_panel_rows ? total - memory_todos_panel_rows : 0;
                    if (memory_todos_scroll_ > max_scroll) memory_todos_scroll_ = max_scroll;
                    const std::size_t prev_scroll = memory_todos_scroll_;
                    if (event.scroll_y > 0.0f && memory_todos_scroll_ < max_scroll) {
                        ++memory_todos_scroll_;
                    } else if (event.scroll_y < 0.0f && memory_todos_scroll_ > 0) {
                        --memory_todos_scroll_;
                    }
                    if (memory_todos_scroll_ != prev_scroll &&
                        view_state_.focused_control_id.rfind("jing.todo.", 0) == 0) {
                        view_state_.focused_control_id.clear();
                        for (auto &kv : button_states_) kv.second.focused = false;
                    }
                }
                request_frame();
                return;
            }
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(memory_close_rect(), event.x, event.y)) {
                    memory_panel_open_ = false;
                    request_frame();
                    return;
                }
                {
                    const std::size_t total = memory_notes_snapshot_.size();
                    const std::size_t max_scroll = total > memory_notes_panel_rows ? total - memory_notes_panel_rows : 0;
                    if (memory_notes_scroll_ > max_scroll) memory_notes_scroll_ = max_scroll;
                    const std::size_t notes_visible = std::min<std::size_t>(total, memory_notes_panel_rows);
                    for (std::size_t slot = 0; slot < notes_visible; ++slot) {
                        const std::size_t index = memory_notes_scroll_ + slot;
                        if (contains(memory_note_delete_rect(slot), event.x, event.y)) {
                            if (session_store &&
                                session_store->delete_memory_note(memory_notes_snapshot_[index].id)) {
                                status = "已删除记忆笔记 #" + std::to_string(memory_notes_snapshot_[index].id);
                                refresh_memory_snapshot();
                            }
                            request_frame();
                            return;
                        }
                    }
                }
                {
                    const std::size_t total = todo_snapshot_.size();
                    const std::size_t max_scroll = total > memory_todos_panel_rows ? total - memory_todos_panel_rows : 0;
                    if (memory_todos_scroll_ > max_scroll) memory_todos_scroll_ = max_scroll;
                    const std::size_t todo_visible = std::min<std::size_t>(total, memory_todos_panel_rows);
                    for (std::size_t slot = 0; slot < todo_visible; ++slot) {
                        const std::size_t index = memory_todos_scroll_ + slot;
                        if (contains(memory_todo_toggle_rect(slot), event.x, event.y)) {
                            if (session_store && session_store->has_current()) {
                                std::vector<jing::SessionTodoItem> todos = todo_snapshot_;
                                todos[index].status =
                                    todos[index].status == "completed" ? "pending" : "completed";
                                if (session_store->set_session_todos(session_store->current_id(), todos)) {
                                    refresh_memory_snapshot();
                                    status = "已更新待办状态";
                                }
                            }
                            request_frame();
                            return;
                        }
                    }
                }
            }
            return;
        }
        if (jobs_panel_open_ && !pending_question_ && !approval_command_) {
            if (event.type == PointerEventType::scroll) {
                const std::size_t rows = jobs_row_count();
                const std::size_t max_scroll = rows > jobs_panel_max_rows ? rows - jobs_panel_max_rows : 0;
                if (jobs_scroll_ > max_scroll) jobs_scroll_ = max_scroll;
                const std::size_t prev_scroll = jobs_scroll_;
                if (event.scroll_y > 0.0f && jobs_scroll_ < max_scroll) {
                    ++jobs_scroll_;
                } else if (event.scroll_y < 0.0f && jobs_scroll_ > 0) {
                    --jobs_scroll_;
                }
                if (jobs_scroll_ != prev_scroll &&
                    view_state_.focused_control_id.rfind("jing.jobs.", 0) == 0) {
                    view_state_.focused_control_id.clear();
                    for (auto &kv : button_states_) kv.second.focused = false;
                }
                request_frame();
                return;
            }
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                const std::size_t rows = jobs_row_count();
                const std::size_t shell_rows = jobs_snapshot_.size();
                if (contains(jobs_close_rect(rows), event.x, event.y)) {
                    jobs_panel_open_ = false;
                    request_frame();
                    return;
                }
                const std::size_t max_scroll = rows > jobs_panel_max_rows ? rows - jobs_panel_max_rows : 0;
                if (jobs_scroll_ > max_scroll) jobs_scroll_ = max_scroll;
                const std::size_t limit = std::min(rows, jobs_panel_max_rows);
                for (std::size_t slot = 0; slot < limit; ++slot) {
                    const std::size_t index = jobs_scroll_ + slot;
                    if (index < shell_rows) {
                        if (!jobs_snapshot_[index].finished &&
                            !jobs_snapshot_[index].stop_requested &&
                            contains(jobs_row_stop_rect(slot, rows),
                                     event.x, event.y)) {
                            if (agent) {
                                (void)agent->request_stop_job(
                                    jobs_snapshot_[index].id);
                                status = "已请求停止后台任务";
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
                            contains(jobs_row_stop_rect(slot, rows),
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
            if (question_text_dragging_) {
                if (event.type == PointerEventType::move) {
                    if (question_edit_) {
                        const std::size_t pos = question_offset_from_point(event.x, event.y);
                        (void)question_edit_->set_selection(question_edit_->anchor(), pos);
                    }
                    request_frame();
                    return;
                }
                if (event.type == PointerEventType::release) {
                    question_text_dragging_ = false;
                    request_frame();
                    return;
                }
            }
            if (event.type == PointerEventType::scroll) {
                clamp_question_opt_scroll(*pending_question_);
                const std::size_t n = pending_question_->options.size();
                const std::size_t vis = question_visible_option_count(*pending_question_);
                const std::size_t max_s = n > vis ? n - vis : 0;
                if (event.scroll_y > 0.0f && g_question_opt_scroll < max_s) {
                    ++g_question_opt_scroll;
                } else if (event.scroll_y < 0.0f && g_question_opt_scroll > 0) {
                    --g_question_opt_scroll;
                }
                request_frame();
                return;
            }
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                const std::size_t opt_scroll =
                    clamp_question_opt_scroll(*pending_question_);
                const std::size_t vis_n =
                    question_visible_option_count(*pending_question_);
                for (std::size_t slot = 0; slot < vis_n; ++slot) {
                    const std::size_t index = opt_scroll + slot;
                    if (contains(question_option_rect(
                                     *pending_question_, slot),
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
                // 自由文本输入框：点击定位光标（原来直接 return 完全无响应）并支持拖选。
                if (pending_question_->allow_free_text && question_edit_ &&
                    contains(question_text_rect(*pending_question_), event.x, event.y)) {
                    question_focus_index_ = -1;
                    const std::size_t pos = question_offset_from_point(event.x, event.y);
                    const bool extend = (input_modifiers_ & key_mod_shift) != 0;
                    (void)question_edit_->set_selection(
                        extend ? question_edit_->anchor() : pos, pos);
                    question_text_dragging_ = true;
                    request_frame();
                    return;
                }
                question_text_dragging_ = false;
            }
            return;
        }
        if (approval_command_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(approval_expand_rect(), event.x, event.y)) {
                    set_approval_expanded(!approval_expanded_state());
                    request_frame();
                    return;
                }
                if (contains(approval_copy_rect(), event.x, event.y)) {
                    if (window != nullptr) {
                        (void)window->copy_text(*approval_command_);
                    }
                    status = "已复制完整命令";
                    push_toast("已复制完整命令", "copy", false);
                    request_frame();
                    return;
                }
                if (contains(approval_allow_rect(), event.x, event.y)) {
                    resolve_approval(true);
                    return;
                }
                if (contains(approval_allow_turn_rect(), event.x,
                             event.y)) {
                    resolve_approval(true, true);
                    return;
                }
                if (contains(approval_remember_rect(), event.x,
                             event.y)) {
                    resolve_approval(true, false, true);
                    return;
                }
                if (contains(approval_deny_rect(), event.x,
                             event.y)) {
                    resolve_approval(false);
                    return;
                }
                // FE-08 非阻断会话内卡片：点在卡片内空白处只吞掉防误触底层链接，
                // 点在卡片外部则放行（不 return），允许审批时自由滚动/查看聊天流。
                if (contains(approval_panel_rect(), event.x, event.y)) {
                    return;
                }
            } else {
                // move/scroll/release 均不拦截，审批期间也可滚动阅读与按钮 hover。
                if (event.type == PointerEventType::move) {
                    request_frame();
                }
            }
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
                            set_settings_tab(tab);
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
                        event.x >= account_panel_rect().x + kSettingsNavWidth &&
                        !contains(settings_content_viewport_rect(), event.x, event.y)) {
                        // 右侧内容视口外（被裁剪隐藏的按钮热区）不响应点击，也不关闭弹层。
                    } else if (!switched_tab &&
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
                               settings_tab_ == SettingsTab::workspace &&
                               contains(theme_mode_button_rect(0), event.x, event.y)) {
                        (void)settings_action("jing.settings.theme.system");
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::workspace &&
                               contains(theme_mode_button_rect(1), event.x, event.y)) {
                        (void)settings_action("jing.settings.theme.light");
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::workspace &&
                               contains(theme_mode_button_rect(2), event.x, event.y)) {
                        (void)settings_action("jing.settings.theme.dark");
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::workspace &&
                               contains(reasoning_fold_button_rect(0), event.x, event.y)) {
                        (void)settings_action("jing.settings.reasoning.autofold");
                    } else if (!switched_tab &&
                               settings_tab_ == SettingsTab::workspace &&
                               contains(reasoning_fold_button_rect(1), event.x, event.y)) {
                        (void)settings_action("jing.settings.reasoning.keep");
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
                            if (contains(recovery_go_backup_rect(),
                                         event.x, event.y)) {
                                set_settings_tab(SettingsTab::backup);
                            } else {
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
                            request_recovery_restore(false);
                        } else if (contains(
                                       recovery_restore_all_rect(),
                                       event.x, event.y)) {
                            request_recovery_restore(true);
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
            } else if (event.type == PointerEventType::scroll) {
                const float max_content_scroll = settings_content_max_scroll();
                if (max_content_scroll > 0.0f) {
                    const Rect file_card = settings_recovery_file_card();
                    const bool over_recovery_files =
                        settings_tab_ == SettingsTab::recovery &&
                        recovery_backup_ && recovery_files_.size() > 7 &&
                        !recovery_busy_.load() &&
                        contains(file_card, event.x, event.y);
                    if (over_recovery_files) {
                        // 小窗口下鼠标悬停在恢复文件列表卡上时，保留列表内部 7 行翻页。
                        const std::size_t max_file_scroll = recovery_files_.size() - 7;
                        if (event.scroll_y > 0.0f && recovery_scroll_ < max_file_scroll) {
                            ++recovery_scroll_;
                        } else if (event.scroll_y < 0.0f && recovery_scroll_ > 0) {
                            --recovery_scroll_;
                        }
                    } else {
                        clamp_settings_content_scroll();
                        const float prev = g_settings_content_scroll;
                        if (event.scroll_y > 0.0f) {
                            g_settings_content_scroll =
                                std::min(max_content_scroll, g_settings_content_scroll + 32.0f);
                        } else if (event.scroll_y < 0.0f) {
                            g_settings_content_scroll =
                                std::max(0.0f, g_settings_content_scroll - 32.0f);
                        }
                        if (g_settings_content_scroll != prev &&
                            view_state_.focused_control_id.rfind("jing.settings.", 0) == 0) {
                            view_state_.focused_control_id.clear();
                            for (auto &kv : button_states_) kv.second.focused = false;
                        }
                    }
                    request_frame();
                } else if (settings_tab_ == SettingsTab::recovery &&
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
            }
            return;
        }
        if (permission_menu_open_) {
            if (event.type == PointerEventType::move) {
                request_frame();
                return;
            }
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
            if (event.type == PointerEventType::move) {
                request_frame();
                return;
            }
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
                text_context_menu_focus_ = -1;
            }
            if (event.type == PointerEventType::move) {
                // 菜单打开期间鼠标移动只刷新菜单内悬停高亮，不穿透给底层选区/按钮。
                request_frame();
                return;
            }
            if (event.type == PointerEventType::press) {
                if (event.button == PointerButton::left &&
                    contains(text_context_menu_rect(), event.x,
                             event.y)) {
                    const auto slots = text_context_menu_slots();
                    for (int slot = 0;
                         slot < static_cast<int>(slots.size());
                         ++slot) {
                        if (!contains(
                                text_context_menu_item_rect(slot),
                                event.x, event.y)) {
                            continue;
                        }
                        const int action_idx = slots[slot];
                        if (action_idx >= 0 &&
                            text_context_menu_enabled(action_idx)) {
                            text_context_menu_action(action_idx);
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
            if (event.type == PointerEventType::move) {
                request_frame();
                return;
            }
            if (event.type == PointerEventType::press) {
                std::string clicked_node_id;
                if (event.button == PointerButton::left) {
                    const auto menu_entries = build_menu_entries("session");
                    for (int slot = 0;
                         slot < static_cast<int>(menu_entries.size()); ++slot) {
                        if (contains(session_context_menu_item_rect(slot),
                                     event.x, event.y)) {
                            const JingMenuEntry &e = menu_entries[static_cast<std::size_t>(slot)];
                            const bool sep = (static_cast<std::uint32_t>(e.flags) &
                                static_cast<std::uint32_t>(libliui::ui::MenuItemFlag::separator)) != 0;
                            if (!sep && !e.node_id.empty()) {
                                clicked_node_id = e.node_id;
                            }
                            break;
                        }
                    }
                }
                if (!clicked_node_id.empty()) {
                    (void)world_action(this, clicked_node_id.c_str(), "invoke", nullptr);
                    session_context_menu_open_ = false;
                    request_frame();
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
                reset_overlay_menu_keyboard_state();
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
            } else if (contains(layout.input_field, event.x,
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
            // 对话/系统流空白处右键（无文本选区、未命中具体条目）时，菜单唯一剩下的「复制」项也是禁用的，
            // 会弹出只有一项灰色禁用「复制」的空壳菜单且键盘无项可选。桌面惯例此时不弹空菜单（同时把 target 置回 none，
            // 避免隐形菜单状态在键盘 handle_key 中拦截后续按键）。
            if (text_context_menu_target_ != TextContextMenuTarget::none &&
                text_context_menu_target_ != TextContextMenuTarget::input) {
                TextContextMenuTarget t = text_context_menu_target_;
                const bool has_sel_copy = !selected_text_for_target(t).empty();
                const bool has_other_items =
                    text_context_menu_branch_entry_ != 0 || text_context_menu_entry_id_ != 0;
                if (!has_sel_copy && !has_other_items) {
                    text_context_menu_target_ = TextContextMenuTarget::none;
                    text_context_menu_focus_ = -1;
                }
            }
            request_frame();
            return;
        }
        if (event.type == PointerEventType::press &&
            event.button == PointerButton::left &&
            welcome_starter_visible_frame_) {
            for (int i = 0; i < 3; ++i) {
                if (contains(welcome_starter_rects_frame_[static_cast<std::size_t>(i)],
                             event.x, event.y)) {
                    apply_welcome_starter(i);
                    return;
                }
            }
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
        if (input_scrollbar_dragging_) {
            if (event.type == PointerEventType::move) {
                const Rect track =
                    input_scrollbar_track_rect(input_field_rect());
                const float dy = event.y - input_scrollbar_drag_start_y_;
                const float delta_lines =
                    dy / std::max(1.0f, track.height) *
                    static_cast<float>(input_max_scroll_line_);
                const long target = static_cast<long>(std::lround(
                    static_cast<double>(input_scrollbar_drag_start_line_) +
                    static_cast<double>(delta_lines)));
                input_scroll_line_ = static_cast<std::size_t>(std::clamp<long>(
                    target, 0L, static_cast<long>(input_max_scroll_line_)));
                input_wheel_detached_ = true;
                request_frame();
                return;
            }
            if (event.type == PointerEventType::release) {
                input_scrollbar_dragging_ = false;
                request_frame();
                return;
            }
        }
        if (input_dragging_) {
            if (event.type == PointerEventType::move) {
                input_wheel_detached_ = false;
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
        if (event.type == PointerEventType::move) {
            update_column_splitter_hover(event.x, event.y);
        }
        if (event.type == PointerEventType::scroll) {
            if (!view_state_.right_panel_collapsed &&
                view_state_.system_view_mode == 0 &&
                contains(system_rect(), event.x, event.y)) {
                const Rect sv = system_rect();
                const float total_h =
                    terminal_cards_total_height(build_terminal_groups());
                view_state_.terminal_scroll = std::clamp(
                    view_state_.terminal_scroll + event.scroll_y, 0.0f,
                    std::max(0.0f, total_h - sv.height + 8.0f));
                request_frame();
                return;
            }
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
            } else if (contains(layout.input_field, event.x,
                                event.y)) {
                // 标准桌面滚轮步进 3 行并收敛到 [0, max_scroll]；聚焦翻阅时挂起 caret 跟随。
                if (input_max_scroll_line_ > 0) {
                    const long before =
                        static_cast<long>(input_scroll_line_);
                    long next = before;
                    if (event.scroll_y > 0.0f) {
                        next = std::min<long>(
                            static_cast<long>(input_max_scroll_line_),
                            before + 3L);
                    } else if (event.scroll_y < 0.0f) {
                        next = std::max<long>(0L, before - 3L);
                    }
                    if (next != before) {
                        input_scroll_line_ =
                            static_cast<std::size_t>(next);
                        if (input_focused_) {
                            input_wheel_detached_ = true;
                        }
                    }
                }
            }
            request_frame();
            return;
        }
        if (event.type != PointerEventType::press ||
            event.button != PointerButton::left) {
            return;
        }
        if (handle_column_splitter_pointer(event)) {
            return;
        }
        if (contains(right_collapse_button_rect(), event.x, event.y)) {
            toggle_right_panel_collapsed();
            return;
        }
        if (!view_state_.right_panel_collapsed &&
            contains(system_segmented_rect(), event.x, event.y)) {
            const Rect seg = system_segmented_rect();
            const int idx = (event.x - seg.x < seg.width * 0.5f) ? 0 : 1;
            view_state_.system_view_mode = idx;
            if (session_store) {
                (void)session_store->set_app_setting(
                    "system_view_mode", std::to_string(idx));
            }
            if (idx == 1) {
                set_terminal_input_focus("");
            }
            world_dirty_ = true;
            request_frame();
            return;
        }
        if (!view_state_.right_panel_collapsed &&
            view_state_.system_view_mode == 0 &&
            contains(system_rect(), event.x, event.y)) {
            const auto groups = build_terminal_groups();
            const auto layouts = compute_terminal_card_layouts(groups);
            bool handled = false;
            for (const auto &l : layouts) {
                const auto &g = groups[l.group_pos];
                if (l.show_expand && contains(l.expand, event.x, event.y)) {
                    toggle_terminal_expanded(g.key);
                    handled = true;
                    break;
                }
                if (!l.expanded && l.show_expand &&
                    contains(l.expand_hint, event.x, event.y)) {
                    view_state_.terminal_expanded[g.key] = true;
                    request_frame();
                    handled = true;
                    break;
                }
                if (l.has_io && contains(l.stop, event.x, event.y)) {
                    if (agent && !g.stop_requested) {
                        (void)agent->request_stop_job(g.job_id);
                        status = "已请求停止后台任务";
                        refresh_jobs_snapshot();
                    }
                    handled = true;
                    break;
                }
                if (l.has_io && contains(l.input, event.x, event.y)) {
                    set_terminal_input_focus(g.key);
                    handled = true;
                    break;
                }
            }
            if (!handled) {
                set_terminal_input_focus("");
            }
            request_frame();
            return;
        }
        if (contains(layout.search_field, event.x,
                     event.y)) {
            const Rect search_field = sidebar_search_field_rect();
            if (!search_text().empty() &&
                event.x >= search_field.x + search_field.width - 28.0f) {
                if (search_edit_) {
                    (void)search_edit_->clear_preedit();
                    (void)search_edit_->set_text(std::string());
                }
                set_search_focus(true);
                search_refresh();
                request_frame();
                return;
            }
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
        if (contains(layout.archive, event.x, event.y)) {
            archive_panel_open_ = !archive_panel_open_;
            if (archive_panel_open_) {
                archive_scroll_ = 0;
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
        if (contains(layout.operations, event.x, event.y)) {
            operations_panel_open_ = !operations_panel_open_;
            if (operations_panel_open_) {
                operations_scroll_ = 0;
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
        if (contains(layout.memory, event.x, event.y)) {
            memory_panel_open_ = !memory_panel_open_;
            if (memory_panel_open_) {
                memory_notes_scroll_ = 0;
                memory_todos_scroll_ = 0;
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
        if (contains(layout.settings, event.x, event.y)) {
            g_settings_content_scroll = 0.0f;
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
                    jobs_scroll_ = 0;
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
                const auto action_rect = session_hover_ellipsis_rect();
                if (action_rect && contains(*action_rect, event.x, event.y)) {
                    session_context_menu_open_ = true;
                    reset_overlay_menu_keyboard_state();
                    session_context_menu_id_ = id;
                    session_context_menu_archived_ = archived;
                    session_context_menu_x_ = event.x;
                    session_context_menu_y_ = event.y;
                    text_context_menu_target_ = TextContextMenuTarget::none;
                    text_context_menu_branch_entry_ = 0;
                    text_context_menu_entry_id_ = 0;
                    model_menu_open_ = false;
                    permission_menu_open_ = false;
                    request_frame();
                    return;
                }
                (void)open_conversation(id);
            }
            return;
        }
        if (contains(layout.toolbar.send, event.x, event.y)) {
            if (busy_) {
                (void)cancel_current_turn();
            } else {
                send_wish();
            }
            return;
        }
        if (contains(layout.toolbar.desktop_control, event.x, event.y)) {
            toggle_desktop_control();
            return;
        }
        if (contains(layout.toolbar.permission, event.x,
                     event.y)) {
            reset_overlay_menu_keyboard_state();
            permission_menu_open_ = !permission_menu_open_;
            model_menu_open_ = false;
            request_frame();
            return;
        }
        if (contains(layout.toolbar.model, event.x, event.y)) {
            reset_overlay_menu_keyboard_state();
            model_menu_open_ = !model_menu_open_;
            permission_menu_open_ = false;
            request_frame();
            return;
        }
        if (contains(layout.input_field, event.x, event.y)) {
            // 滚动条热区优先：点击跳转到对应比例位置并进入拖拽，不移动文本光标。
            if (input_max_scroll_line_ > 0 &&
                contains(input_scrollbar_hit_rect(layout.input_field),
                         event.x, event.y)) {
                if (!input_focused_) {
                    set_input_focus(true);
                }
                input_wheel_detached_ = true;
                input_scrollbar_dragging_ = true;
                input_dragging_ = false;
                const Rect track =
                    input_scrollbar_track_rect(layout.input_field);
                const float rel = std::clamp(
                    (event.y - track.y) /
                        std::max(1.0f, track.height),
                    0.0f, 1.0f);
                input_scroll_line_ = static_cast<std::size_t>(std::lround(
                    rel * static_cast<float>(input_max_scroll_line_)));
                input_scrollbar_drag_start_y_ = event.y;
                input_scrollbar_drag_start_line_ = input_scroll_line_;
                request_frame();
                return;
            }
            if (!input_focused_) {
                set_input_focus(true);
            }
            input_wheel_detached_ = false;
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
        if (contains(layout.input_panel, event.x, event.y)) {
            if (!input_focused_) {
                set_input_focus(true);
            }
            input_wheel_detached_ = false;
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

void App::handle_key(const KeyEvent &event) {
        HumanInputWorldSyncGuard human_sync_guard{this};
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
        if (!active_confirm_kind().empty()) {
            if (handle_active_confirm_key(event)) {
                return;
            }
        }
        if (pending_question_) {
            if (event.keysym == XKB_KEY_Escape) {
                resolve_question(true, 0);
                return;
            }
            const int q_opts = static_cast<int>(pending_question_->options.size());
            const bool q_free = pending_question_->allow_free_text && question_edit_.has_value();
            const bool q_mod = (event.mods & (key_mod_ctrl | key_mod_alt | key_mod_super)) != 0;
            // 方向键 / Tab 在「选项行」与「自由文本输入框」之间移动焦点（ADR 0124 键盘契约）。
            if (!event.repeat && !q_mod &&
                (event.keysym == XKB_KEY_Up || event.keysym == XKB_KEY_Down ||
                 event.keysym == XKB_KEY_Tab)) {
                const bool forward =
                    event.keysym == XKB_KEY_Down ||
                    (event.keysym == XKB_KEY_Tab && (event.mods & key_mod_shift) == 0);
                if (q_free && question_focus_index_ < 0) {
                    // 当前在输入框：向上/Shift+Tab 进入最后一个选项行；向下保持输入框。
                    if (!forward && q_opts > 0) {
                        question_focus_index_ = q_opts - 1;
                        reveal_question_option_in_window(
                            static_cast<std::size_t>(question_focus_index_),
                            *pending_question_);
                        request_frame();
                    }
                    return;
                }
                // 当前在选项行（含纯选项卡始终 >= 0）。
                int cur = std::clamp(question_focus_index_, 0, std::max(0, q_opts - 1));
                if (forward) {
                    if (cur + 1 < q_opts) {
                        question_focus_index_ = cur + 1;
                    } else if (q_free) {
                        question_focus_index_ = -1;
                    } else if (q_opts > 0) {
                        question_focus_index_ = 0;
                    }
                } else {
                    if (cur > 0) {
                        question_focus_index_ = cur - 1;
                    } else if (q_free) {
                        // 顶部选项向上循环进入输入框末尾（符合 ↑↓ 包含最后一行自由文本的模型）。
                        question_focus_index_ = -1;
                    } else if (q_opts > 0) {
                        question_focus_index_ = q_opts - 1;
                    }
                }
                if (question_focus_index_ >= 0) {
                    reveal_question_option_in_window(
                        static_cast<std::size_t>(question_focus_index_),
                        *pending_question_);
                }
                request_frame();
                return;
            }
            // 数字键直选：纯选项卡始终支持；自由文本卡仅在焦点位于选项行时直选（输入框聚焦时数字键正常输入）。
            if (!event.repeat && !q_mod &&
                event.keysym >= XKB_KEY_1 && event.keysym <= XKB_KEY_9 &&
                (!q_free || question_focus_index_ >= 0)) {
                const std::size_t index = static_cast<std::size_t>(event.keysym - XKB_KEY_1);
                if (index < pending_question_->options.size()) {
                    resolve_question(false, index);
                }
                return;
            }
            // 焦点位于选项行：Enter / Space 选择当前 Active row（明确知道 Enter 落点）。
            if (question_focus_index_ >= 0 && question_focus_index_ < q_opts) {
                if (!event.repeat && !q_mod &&
                    (event.keysym == XKB_KEY_Return || event.keysym == XKB_KEY_KP_Enter ||
                     event.keysym == XKB_KEY_space)) {
                    resolve_question(false, static_cast<std::size_t>(question_focus_index_));
                    return;
                }
                // 用户在选项导航时直接敲可打印字符：自动切回自由文本输入框并送入该字符。
                if (q_free && !q_mod && !event.text.empty()) {
                    question_focus_index_ = -1;
                } else {
                    return;
                }
            }
            if (q_free) {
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
            return;
        }
        if (approval_command_) {
            // 审批卡片是「吸底非阻断卡片」：绝不能因审批存在就吞掉底部 Composer 打字、空格、回车或粘贴，
            // 更不能在用户输入字母 a 时误触「本回合全部允许」（安全级误放权隐患）。
            // 规则：
            // 1) Tab、方向键、PageUp、字母数字、Ctrl+V 等非审批快捷键一律放行给标准焦点/输入/滚动分支；
            // 2) 输入框聚焦（正在打字）时：Enter 发送补充消息、字母 a 正常输入、Esc 仅退出输入框焦点不误拒审批；
            // 3) 输入框未聚焦、无上层弹层/菜单且无按钮焦点时，才响应副标题写明的裸键快捷键：
            //    Enter=允许一次、A/a（无修饰键）=本回合允许、Esc=拒绝；
            // 4) 有按钮键盘焦点（focused_control_id 非空）时：Enter 放行给 handle_tab_focus_or_escape 按
            //    focused_control_id invoke 执行当前高亮按钮（修复焦点环在「拒绝」按 Enter 却执行「允许」的分裂），
            //    Esc 也先清按钮焦点（再按一次 Esc 才拒绝审批）。
            const bool input_typing = input_focused_ || search_focused_ ||
                                      kimi_input_focused_ || host_input_focused_;
            const bool has_upper_overlay =
                model_menu_open_ || permission_menu_open_ ||
                session_context_menu_open_ ||
                text_context_menu_target_ != TextContextMenuTarget::none ||
                account_panel_open_ || jobs_panel_open_ ||
                archive_panel_open_ || memory_panel_open_ ||
                operations_panel_open_;
            const bool has_button_focus = !view_state_.focused_control_id.empty();
            const bool key_mod = (event.mods &
                                  (key_mod_ctrl | key_mod_alt | key_mod_super)) != 0;
            if (!input_typing && !has_upper_overlay && !has_button_focus) {
                if (!event.repeat &&
                    (event.keysym == XKB_KEY_Return ||
                     event.keysym == XKB_KEY_KP_Enter)) {
                    resolve_approval(true);
                    return;
                }
                if (!event.repeat && !key_mod &&
                    (event.keysym == XKB_KEY_a ||
                     event.keysym == XKB_KEY_A)) {
                    resolve_approval(true, true);
                    return;
                }
                if (!event.repeat && event.keysym == XKB_KEY_Escape) {
                    resolve_approval(false);
                    return;
                }
            }
            // 其余按键不 return 吞掉，自然顺流进入 handle_tab_focus_or_escape 与后续标准键盘分发。
        }
        if (handle_tab_focus_or_escape(event)) {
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
        if (const std::string menu_kind = active_overlay_menu_kind();
            !menu_kind.empty()) {
            if (handle_overlay_menu_key(event, menu_kind)) {
                return;
            }
        }
        if (text_context_menu_target_ !=
                TextContextMenuTarget::none) {
            const std::uint32_t nav_mods =
                key_mod_ctrl | key_mod_alt | key_mod_super;
            const bool plain_key = (event.mods & nav_mods) == 0;
            if (event.keysym == XKB_KEY_Escape) {
                text_context_menu_target_ =
                    TextContextMenuTarget::none;
                text_context_menu_focus_ = -1;
                request_frame();
                return;
            }
            if ((plain_key &&
                 (event.keysym == XKB_KEY_Up ||
                  event.keysym == XKB_KEY_Down)) ||
                (event.keysym == XKB_KEY_Tab && (event.mods & key_mod_ctrl) == 0 &&
                 (event.mods & (key_mod_alt | key_mod_super)) == 0)) {
                std::vector<int> avail;
                const auto slots = text_context_menu_slots();
                for (int s = 0; s < static_cast<int>(slots.size()); ++s) {
                    if (slots[s] >= 0 && text_context_menu_enabled(slots[s])) {
                        avail.push_back(s);
                    }
                }
                if (!avail.empty()) {
                    int pos = -1;
                    for (std::size_t k = 0; k < avail.size(); ++k) {
                        if (avail[k] == text_context_menu_focus_) {
                            pos = static_cast<int>(k);
                            break;
                        }
                    }
                    const bool go_down =
                        event.keysym == XKB_KEY_Down ||
                        (event.keysym == XKB_KEY_Tab &&
                         (event.mods & key_mod_shift) == 0);
                    if (go_down) {
                        pos = (pos < 0) ? 0 :
                              (pos + 1) % static_cast<int>(avail.size());
                    } else {
                        pos = (pos < 0)
                                  ? static_cast<int>(avail.size()) - 1
                                  : (pos + static_cast<int>(avail.size()) - 1) %
                                        static_cast<int>(avail.size());
                    }
                    text_context_menu_focus_ = avail[static_cast<std::size_t>(pos)];
                }
                request_frame();
                return;
            }
            if (plain_key &&
                (event.keysym == XKB_KEY_Return ||
                 event.keysym == XKB_KEY_KP_Enter ||
                 event.keysym == XKB_KEY_space)) {
                const auto slots = text_context_menu_slots();
                const int focus_idx = text_context_menu_focus_;
                const bool valid_focus =
                    focus_idx >= 0 &&
                    focus_idx < static_cast<int>(slots.size()) &&
                    slots[focus_idx] >= 0 &&
                    text_context_menu_enabled(slots[focus_idx]);
                const int action_idx = valid_focus ? slots[focus_idx] : -1;
                // 必须先执行 action 再清 target：与鼠标点击分支顺序一致。
                // 第 0 项「复制」内部用 selected_text_for_target(text_context_menu_target_) 取通道选区，
                // 若先清 target 为 none 会导致 selected_text_for_target(none) 恒返回空串，键盘复制选区失效。
                if (action_idx >= 0) {
                    text_context_menu_action(action_idx);
                }
                text_context_menu_target_ =
                    TextContextMenuTarget::none;
                text_context_menu_focus_ = -1;
                // 无论是否执行菜单项都拦截本次回车/空格，绝不穿透触发 Composer 发送。
                request_frame();
                return;
            }
            // 其它任意按键：关闭菜单并消费按键，绝不穿透到被遮挡的输入框做编辑/发送。
            text_context_menu_target_ =
                TextContextMenuTarget::none;
            text_context_menu_focus_ = -1;
            request_frame();
            return;
        }
        if (account_panel_open_) {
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
        if (!view_state_.terminal_focus_job_id.empty()) {
            if (handle_terminal_input_key(event)) {
                return;
            }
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
        // 消息/文档文本选区快捷操作：拖选会失焦输入框，因此不能放在 input_focused_ 分支里。
        // Ctrl+C 复制选区（与右键「复制」同源状态文案「已复制选区」），Esc 清除选区高亮。
        if (!account_panel_open_ && text_selection_.active) {
            const bool ctrl = (event.mods & key_mod_ctrl) != 0;
            const bool other_mod = (event.mods & (key_mod_alt | key_mod_super)) != 0;
            if (!event.repeat && !other_mod && ctrl &&
                (event.keysym == XKB_KEY_c || event.keysym == XKB_KEY_C)) {
                TextContextMenuTarget target = TextContextMenuTarget::conversation;
                if (text_selection_.all_channels) {
                    target = TextContextMenuTarget::trajectory;
                } else if (text_selection_.channel == Entry::Channel::system) {
                    target = TextContextMenuTarget::system;
                }
                const std::string sel_text = selected_text_for_target(target);
                if (!sel_text.empty() && window != nullptr) {
                    (void)window->copy_text(sel_text);
                    status = "已复制选区";
                    request_frame();
                    return;
                }
            }
            if (!input_focused_ && event.keysym == XKB_KEY_Escape) {
                clear_text_selection();
                request_frame();
                return;
            }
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

void App::handle_paste(std::string_view text) {
        HumanInputWorldSyncGuard human_sync_guard{this};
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

void App::draw_tracked_button(libliui::ui::Canvas &canvas,
                              const Rect &rect,
                              libliui::ui::ButtonDesc desc,
                              const char *action_node) {
        const std::string key =
            action_node != nullptr
                ? std::string(action_node)
                : ("r:" + std::to_string(static_cast<int>(rect.x)) + "_" +
                   std::to_string(static_cast<int>(rect.y)) + "_" +
                   std::to_string(static_cast<int>(rect.width)));
        using BS = libliui::ui::ButtonState;
        const bool disabled =
            (static_cast<std::uint32_t>(desc.state) &
             static_cast<std::uint32_t>(BS::disabled)) != 0;
        button_bridge_frame_.push_back(
            ButtonBridgeItem{key, action_node ? std::string(action_node)
                                              : std::string(),
                             rect, disabled});
        auto &st = button_states_[key];
        if (disabled) {
            st.hovered = false;
            st.pressed = false;
            desc.state = BS::disabled;
        } else {
            if (st.hovered) desc.state = desc.state | BS::hovered;
            if (st.pressed) desc.state = desc.state | BS::pressed;
            if (view_state_.focused_control_id == key) {
                desc.state = desc.state | BS::focused;
            }
        }
        (void)libliui::ui::draw_button(canvas, rect, desc);
    }

void App::draw_tracked_menu_button(libliui::ui::Canvas &canvas,
                                    const Rect &rect,
                                    libliui::ui::MenuButtonDesc desc,
                                    const char *action_node,
                                    bool warn_tone) {
        const std::string key =
            action_node != nullptr
                ? std::string(action_node)
                : ("mb:" + std::to_string(static_cast<int>(rect.x)) + "_" +
                   std::to_string(static_cast<int>(rect.y)) + "_" +
                   std::to_string(static_cast<int>(rect.width)));
        using BS = libliui::ui::ButtonState;
        const bool disabled =
            (static_cast<std::uint32_t>(desc.state) &
             static_cast<std::uint32_t>(BS::disabled)) != 0;
        button_bridge_frame_.push_back(
            ButtonBridgeItem{key, action_node ? std::string(action_node)
                                              : std::string(),
                             rect, disabled});
        auto &st = button_states_[key];
        if (disabled) {
            st.hovered = false;
            st.pressed = false;
            desc.state = BS::disabled;
        } else {
            if (st.hovered) desc.state = desc.state | BS::hovered;
            if (st.pressed) desc.state = desc.state | BS::pressed;
            if (view_state_.focused_control_id == key) {
                desc.state = desc.state | BS::focused;
            }
        }
        // 背景与 hover/press/tonal 色完全复用公共 draw_button（传空 label/icon 只画背景与聚焦外框基础）；
        // icon+label 改为左对齐固定内边距绘制（公共 menu_button 全宽居中会向左偏 28px chevron 占位导致左空右挤）。
        if (warn_tone && !disabled) {
            // 持续放权警示态（如完全权限 full_access）：琥珀暖色软底 + 1px 琥珀细边 + 暖琥珀文字图标，
            // 与普通菜单打开 tonal 青高亮明确区分，一眼识别处于免审批放权模式；hover 与键盘焦点环完整保留。
            const bool hov = st.hovered || st.pressed;
            const libliui::core::Color bg_c = jing_theme_custom_color(
                *theme_, hov ? "warn_hover" : "warn_soft",
                libliui::core::Color{0.98f, 0.94f, 0.86f, 1.0f});
            const libliui::core::Color fg_c = jing_theme_custom_color(
                *theme_, "warn_fg",
                libliui::core::Color{0.56f, 0.33f, 0.03f, 1.0f});
            const libliui::core::Color edge_c = jing_theme_custom_color(
                *theme_, "warn_edge",
                libliui::core::Color{0.90f, 0.75f, 0.54f, 1.0f});
            const libliui_color lc{fg_c.r, fg_c.g, fg_c.b, fg_c.a};
            libliui_core_canvas *cc = canvas.base().native_handle();
            (void)libliui_core_canvas_fill_rect(
                cc, libliui_rect{rect.x, rect.y, rect.width, rect.height},
                libliui_color{bg_c.r, bg_c.g, bg_c.b, bg_c.a}, 8.0f);
            (void)libliui_core_canvas_stroke_rect(
                cc, libliui_rect{rect.x, rect.y, rect.width, rect.height},
                libliui_color{edge_c.r, edge_c.g, edge_c.b, edge_c.a}, 8.0f, 1.0f);
            if ((static_cast<std::uint32_t>(desc.state) &
                 static_cast<std::uint32_t>(BS::focused)) != 0) {
                libliui_color fc{};
                if (libliui_ui_theme_color(theme_->native_handle(),
                                           LIBLIUI_UI_THEME_COLOR_FOCUS_RING, &fc) ==
                    LIBLIUI_RESULT_OK) {
                    (void)libliui_core_canvas_stroke_rect(
                        cc, libliui_rect{rect.x - 2.0f, rect.y - 2.0f,
                                         rect.width + 4.0f, rect.height + 4.0f},
                        fc, 9.0f, 1.5f);
                }
            }
            libliui_text_style style{};
            libliui_core_text_metrics tm{};
            tm.struct_size = sizeof(tm);
            if (const auto stp = canvas.text_style(TextRole::label, ThemeColor::text)) {
                style = libliui::core::detail::public_text_style(*stp);
                style.color = lc;
            }
            (void)libliui_core_canvas_text_metrics(cc, &style, &tm);
            const float baseline = (tm.line_height > 0.0f)
                ? (rect.y + (rect.height - tm.line_height) * 0.5f + tm.ascent)
                : (rect.y + rect.height * 0.5f + 4.5f);
            if (!desc.icon.empty()) {
                (void)libliui_core_canvas_draw_icon(
                    cc, desc.icon.data(),
                    static_cast<std::uint32_t>(desc.icon.size()),
                    libliui_rect{rect.x + 12.0f, rect.y + (rect.height - 16.0f) * 0.5f,
                                 16.0f, 16.0f},
                    lc);
            }
            const float text_x = rect.x + (desc.icon.empty() ? 12.0f : 34.0f);
            const float text_max_w = std::max(8.0f, rect.x + rect.width - 34.0f - text_x);
            const std::string shown = fit_text_to_width(
                canvas, desc.label, text_max_w, TextRole::label);
            (void)libliui_core_canvas_draw_text(
                cc, text_x, baseline, shown.data(),
                static_cast<std::uint32_t>(shown.size()), &style);
            (void)libliui_core_canvas_draw_icon(
                cc, "chevron-down", 12,
                libliui_rect{rect.x + rect.width - 26.0f,
                             rect.y + (rect.height - 16.0f) * 0.5f, 16.0f, 16.0f},
                lc);
        } else {
        libliui::ui::ButtonDesc bg_desc;
        bg_desc.label = {};
        bg_desc.icon = {};
        bg_desc.kind = desc.kind;
        bg_desc.state = desc.state;
        bg_desc.height = rect.height;
        (void)libliui::ui::draw_button(canvas, rect, bg_desc);

        libliui_ui_theme_color_token fg_token = LIBLIUI_UI_THEME_COLOR_TEXT;
        if (disabled) {
            fg_token = LIBLIUI_UI_THEME_COLOR_FAINT;
        } else if (desc.kind == libliui::ui::ButtonKind::tonal) {
            fg_token = LIBLIUI_UI_THEME_COLOR_ACCENT;
        }
        libliui_text_style style{};
        libliui_core_text_metrics tm{};
        tm.struct_size = sizeof(tm);
        const bool st_ok =
            libliui_ui_canvas_text_style(theme_->native_handle(),
                                         LIBLIUI_UI_TEXT_LABEL, fg_token,
                                         &style) == LIBLIUI_RESULT_OK &&
            libliui_core_canvas_text_metrics(canvas.base().native_handle(),
                                             &style, &tm) ==
                LIBLIUI_RESULT_OK;
        const float baseline = st_ok
            ? (rect.y + (rect.height - tm.line_height) * 0.5f + tm.ascent)
            : (rect.y + rect.height * 0.5f + 4.5f);
        if (!desc.icon.empty()) {
            (void)libliui_ui_canvas_draw_icon(
                canvas.native_handle(), desc.icon.data(),
                static_cast<std::uint32_t>(desc.icon.size()),
                libliui_rect{rect.x + 12.0f, rect.y + (rect.height - 16.0f) * 0.5f,
                             16.0f, 16.0f},
                fg_token);
        }
        const float text_x = rect.x + (desc.icon.empty() ? 12.0f : 34.0f);
        const float text_max_w = std::max(8.0f, rect.x + rect.width - 34.0f - text_x);
        const std::string shown = fit_text_to_width(
            canvas, desc.label, text_max_w, TextRole::label);
        (void)libliui_ui_canvas_draw_text(
            canvas.native_handle(), text_x, baseline, shown.data(),
            static_cast<std::uint32_t>(shown.size()), LIBLIUI_UI_TEXT_LABEL,
            fg_token);
        const libliui_ui_theme_color_token chev_color =
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
            : (desc.kind == libliui::ui::ButtonKind::tonal)
                ? LIBLIUI_UI_THEME_COLOR_ACCENT
                : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        (void)libliui_ui_canvas_draw_icon(
            canvas.native_handle(), "chevron-down", 12,
            libliui_rect{rect.x + rect.width - 26.0f,
                         rect.y + (rect.height - 16.0f) * 0.5f, 16.0f, 16.0f},
            chev_color);
        }
    }

void App::feed_pointer_to_behavior(const PointerEvent &event) {
        view_state_.pointer_x = event.x;
        view_state_.pointer_y = event.y;
        if (event.type == PointerEventType::leave) {
            view_state_.pointer_inside = false;
        } else if (event.type == PointerEventType::move ||
                   event.type == PointerEventType::enter ||
                   event.type == PointerEventType::press) {
            view_state_.pointer_inside = true;
        }
        if (event.type == PointerEventType::press) {
            view_state_.pointer_down = true;
        } else if (event.type == PointerEventType::release) {
            view_state_.pointer_down = false;
        }

        libliui_core_pointer_event pe{};
        pe.struct_size = sizeof(pe);
        pe.type = static_cast<std::uint32_t>(event.type);
        pe.button = static_cast<std::uint32_t>(event.button);
        pe.x = event.x;
        pe.y = event.y;
        libliui_ui_event uev{};
        uev.struct_size = sizeof(uev);
        uev.type = LIBLIUI_UI_EVENT_POINTER;
        uev.pointer = &pe;

        bool visual_changed = false;
        for (const auto &item : button_bridge_frame_) {
            libliui::ui::BehaviorDesc desc;
            desc.kind = libliui::ui::BehaviorKind::button;
            desc.bounds = item.rect;
            desc.disabled = item.disabled;
            auto &st = button_states_[item.key];
            const bool old_h = st.hovered;
            const bool old_p = st.pressed;
            (void)libliui::ui::reduce_behavior(desc, uev, st);
            if (st.hovered != old_h || st.pressed != old_p) {
                visual_changed = true;
            }
        }
        if (visual_changed) {
            request_frame();
        }
    }

bool App::handle_tab_focus_or_escape(const KeyEvent &event) {
        if (event.repeat) {
            return false;
        }
        if (event.keysym == XKB_KEY_Escape) {
            if (model_menu_open_) {
                model_menu_open_ = false;
                request_frame();
                return true;
            }
            if (permission_menu_open_) {
                permission_menu_open_ = false;
                request_frame();
                return true;
            }
            if (session_context_menu_open_) {
                session_context_menu_open_ = false;
                request_frame();
                return true;
            }
            if (text_context_menu_target_ != TextContextMenuTarget::none) {
                // 文本右键菜单的 Esc 由后面的专属分支处理。
                return false;
            }
            if (account_panel_open_ && !kimi_input_focused_ &&
                !host_input_focused_) {
                account_panel_open_ = false;
                request_frame();
                return true;
            }
            if (!view_state_.focused_control_id.empty()) {
                // 清除按钮键盘焦点并把焦点归还输入框（键盘闭环：Esc 回输入框，Tab 去按钮）。
                view_state_.focused_control_id.clear();
                for (auto &kv : button_states_) {
                    kv.second.focused = false;
                }
                if (!approval_command_.has_value() && !pending_question_) {
                    set_input_focus(true);
                }
                request_frame();
                return true;
            }
            return false;
        }

        // 弹层/菜单打开时不允许背景按钮残留焦点或响应 Enter/Space（遵循模态背景惰性原则）。
        const bool modal_panel_open =
            jobs_panel_open_ || archive_panel_open_ || memory_panel_open_ ||
            operations_panel_open_ || account_panel_open_;
        const std::string overlay_menu = active_overlay_menu_kind();
        const bool text_menu_open =
            text_context_menu_target_ != TextContextMenuTarget::none;

        // 按当前实际打开的弹层精确匹配作用域（不再跨弹层共用前缀白名单，避免 A 弹层开着时焦点串到 B 弹层节点）。
        // 记忆弹层同时包含笔记按钮 jing.memory.* 与待办切换按钮 jing.todo.toggle.*。
        const auto in_active_panel_scope = [&](const std::string &node_id) -> bool {
            if (!modal_panel_open) return true;
            if (jobs_panel_open_) return node_id.rfind("jing.jobs.", 0) == 0;
            if (archive_panel_open_) return node_id.rfind("jing.archive.", 0) == 0;
            if (operations_panel_open_) return node_id.rfind("jing.operations.", 0) == 0;
            if (memory_panel_open_) {
                return node_id.rfind("jing.memory.", 0) == 0 ||
                       node_id.rfind("jing.todo.", 0) == 0;
            }
            if (account_panel_open_) return node_id.rfind("jing.settings.", 0) == 0;
            return true;
        };

        // 弹层文本输入框聚焦期间，Enter/Space 归输入框自身键盘分支处理（回车保存/添加、空格输入空格），
        // 绝不因残留 focused_control_id 被劫持成触发按钮。Tab 移出输入框时会同步清掉输入框焦点。
        if ((event.keysym == XKB_KEY_Return ||
             event.keysym == XKB_KEY_KP_Enter ||
             event.keysym == XKB_KEY_space) &&
            !kimi_input_focused_ && !host_input_focused_ &&
            !view_state_.focused_control_id.empty()) {
            if (modal_panel_open &&
                !in_active_panel_scope(view_state_.focused_control_id)) {
                // 弹层打开期间若焦点不在弹层内节点，拒绝触发背景按钮。
                view_state_.focused_control_id.clear();
                return true;
            }
            if (overlay_menu.empty() && !text_menu_open) {
                (void)world_action(this, view_state_.focused_control_id.c_str(),
                                   "invoke", nullptr);
            }
            return true;
        }

        if (event.keysym != XKB_KEY_Tab) {
            return false;
        }

        // 菜单/文本菜单打开时把 Tab 交给菜单自身的循环选择（下面各自键盘分支处理 Tab）。
        if (!overlay_menu.empty() || text_menu_open) {
            return false;
        }

        const bool shift = (event.mods & key_mod_shift) != 0;
        const bool ctrl_or_alt =
            (event.mods & (key_mod_ctrl | key_mod_alt | key_mod_super)) != 0;
        if (ctrl_or_alt) {
            return false;
        }

        // 弹层打开时 Tab 只在弹层内部候选间循环（视觉从上到下、从左到右），按当前焦点游标推进，
        // 绝不进入背景按钮。原实现每次先 clear 再直接取 front/back，导致连续按 Tab 永远卡在首项、
        // Shift+Tab 永远卡在末项，第 2 个及之后的弹层控件键盘完全走不到。
        if (modal_panel_open) {
            if (input_focused_) set_input_focus(false);
            if (search_focused_) set_search_focus(false);
            // 统一候选：本弹层内的已绑定 World 动作按钮 + 当前设置页可见的文本输入框。
            // kind: 0=按钮, 1=Kimi API key 输入框（内部 Tab 游标标识，不进 World）, 2=主机地址输入框。
            struct ModalTabCandidate {
                Rect rect;
                std::string id;
                int kind = 0;
            };
            const std::string kimi_tab_id = "jing.settings.kimi_input";
            const std::string host_tab_id = "jing.settings.hosts.input";
            std::vector<ModalTabCandidate> cands;
            for (const auto &item : button_bridge_frame_) {
                if (item.disabled || item.action_node.empty() ||
                    !in_active_panel_scope(item.action_node)) {
                    continue;
                }
                cands.push_back(ModalTabCandidate{item.rect, item.action_node, 0});
            }
            if (account_panel_open_ && settings_tab_ == SettingsTab::account) {
                cands.push_back(ModalTabCandidate{kimi_key_field_rect(), kimi_tab_id, 1});
            }
            if (account_panel_open_ && settings_tab_ == SettingsTab::hosts &&
                !remote_session_) {
                cands.push_back(ModalTabCandidate{host_input_rect(), host_tab_id, 2});
            }
            std::stable_sort(cands.begin(), cands.end(),
                             [](const ModalTabCandidate &a, const ModalTabCandidate &b) {
                                 const float ba = std::floor(a.rect.y / 24.0f);
                                 const float bb = std::floor(b.rect.y / 24.0f);
                                 if (ba != bb) return ba < bb;
                                 return a.rect.x < b.rect.x;
                             });
            std::vector<ModalTabCandidate> scoped;
            for (const auto &c : cands) {
                bool dup = false;
                for (const auto &s : scoped) {
                    if (s.id == c.id) { dup = true; break; }
                }
                if (!dup) scoped.push_back(c);
            }
            // 输入框聚焦时 focused_control_id 为空（保持输入框键盘路由优先），游标从输入框自身键继续。
            std::string prev_focus = view_state_.focused_control_id;
            if (kimi_input_focused_ && account_panel_open_ &&
                settings_tab_ == SettingsTab::account) {
                prev_focus = kimi_tab_id;
            } else if (host_input_focused_ && account_panel_open_ &&
                       settings_tab_ == SettingsTab::hosts) {
                prev_focus = host_tab_id;
            }
            view_state_.focused_control_id.clear();
            for (auto &kv : button_states_) {
                kv.second.focused = false;
            }
            if (!scoped.empty()) {
                const int n = static_cast<int>(scoped.size());
                int cur_idx = -1;
                for (int i = 0; i < n; ++i) {
                    if (scoped[i].id == prev_focus) { cur_idx = i; break; }
                }
                const int next_idx = (cur_idx < 0)
                    ? (shift ? (n - 1) : 0)
                    : ((cur_idx + (shift ? -1 : 1) + n) % n);
                const ModalTabCandidate &next = scoped[static_cast<std::size_t>(next_idx)];
                if (next.kind == 1) {
                    // set_kimi_input_focus(true) 内部互斥关闭 host/input/search 焦点并同步 IME。
                    set_kimi_input_focus(true);
                } else if (next.kind == 2) {
                    if (kimi_input_focused_) set_kimi_input_focus(false);
                    if (!host_input_focused_) {
                        host_input_focused_ = true;
                        sync_text_input_state();
                    }
                } else {
                    if (kimi_input_focused_) set_kimi_input_focus(false);
                    if (host_input_focused_) {
                        host_input_focused_ = false;
                        if (host_edit_) (void)host_edit_->clear_preedit();
                        sync_text_input_state();
                    }
                    view_state_.focused_control_id = next.id;
                    button_states_[next.id].focused = true;
                }
                if (account_panel_open_) {
                    clamp_settings_content_scroll();
                    const Rect vp = settings_content_viewport_rect();
                    if (next.rect.y < vp.y + 2.0f) {
                        g_settings_content_scroll -= (vp.y + 8.0f - next.rect.y);
                    } else if (next.rect.y + next.rect.height > vp.y + vp.height - 2.0f) {
                        g_settings_content_scroll +=
                            (next.rect.y + next.rect.height - (vp.y + vp.height - 8.0f));
                    }
                    clamp_settings_content_scroll();
                }
            }
            request_frame();
            return true;
        }

        // 普通主界面：允许从 Composer 输入框或搜索框按 Tab 移焦到工具行按钮。
        // 审批卡片不是文本输入框：审批期间允许 Tab 在主界面可见按钮（含审批卡 6 个按钮）间循环，
        // 配合键盘 Enter/Space 按 focused_control_id 执行高亮按钮，真正实现非阻断键盘可达。
        const bool other_text_input = kimi_input_focused_ || host_input_focused_;
        if (other_text_input) {
            return false;
        }
        const bool from_input = input_focused_ || search_focused_;
        if (from_input) {
            if (input_focused_) set_input_focus(false);
            if (search_focused_) set_search_focus(false);
        }

        std::vector<const ButtonBridgeItem *> items;
        for (const auto &item : button_bridge_frame_) {
            if (item.disabled || item.action_node.empty()) continue;
            items.push_back(&item);
        }
        // 去重（按 action_node）并按视觉行列排序（先上后下、同行从左到右），使 Tab 顺序符合视觉直觉。
        std::stable_sort(items.begin(), items.end(),
                         [](const ButtonBridgeItem *a, const ButtonBridgeItem *b) {
                             const float bucket_a = std::floor(a->rect.y / 24.0f);
                             const float bucket_b = std::floor(b->rect.y / 24.0f);
                             if (bucket_a != bucket_b) return bucket_a < bucket_b;
                             return a->rect.x < b->rect.x;
                         });
        std::vector<std::string> candidates;
        for (const auto *it : items) {
            if (std::find(candidates.begin(), candidates.end(), it->action_node) ==
                candidates.end()) {
                candidates.push_back(it->action_node);
            }
        }
        if (candidates.empty()) {
            if (from_input) {
                // 没有可移焦按钮时恢复原输入焦点，避免焦点凭空丢失。
                set_input_focus(true);
                request_frame();
                return true;
            }
            return false;
        }
        const int n = static_cast<int>(candidates.size());
        int idx = -1;
        for (int i = 0; i < n; ++i) {
            if (candidates[i] == view_state_.focused_control_id) {
                idx = i;
                break;
            }
        }
        if (from_input) {
            // 从输入框移出时优先落到正下方 Composer 工具行最左/最右按钮（若存在），否则首尾候选。
            int first_toolbar = -1, last_toolbar = -1;
            for (int i = 0; i < n; ++i) {
                const std::string &id = candidates[i];
                if (id == "jing.desktop_control" || id == "jing.permission" ||
                    id == "jing.model" || id == "jing.send") {
                    if (first_toolbar < 0) first_toolbar = i;
                    last_toolbar = i;
                }
            }
            idx = shift ? (last_toolbar >= 0 ? last_toolbar : n - 1)
                        : (first_toolbar >= 0 ? first_toolbar : 0);
        } else if (idx < 0) {
            idx = shift ? (n - 1) : 0;
        } else {
            idx = (idx + (shift ? -1 : 1) + n) % n;
        }
        for (auto &kv : button_states_) kv.second.focused = false;
        view_state_.focused_control_id = candidates[static_cast<std::size_t>(idx)];
        button_states_[view_state_.focused_control_id].focused = true;
        request_frame();
        return true;
    }

void App::set_active_theme(const libliui::ui::Theme &theme) {
        theme_ = &theme;
        cache_theme_ = nullptr;
        reset_appearance_caches();
        request_frame();
    }

void App::prepare_frame_data() {
        // FE-01 帧前 update 边界：统一同步绘制所需派生状态与数据快照（draw 内不再触发业务刷新）。
        if (!column_widths_loaded_) {
            column_widths_loaded_ = true;
            if (session_store) {
                const auto parse_pref = [](const std::optional<std::string> &v) -> float {
                    if (!v || v->empty()) {
                        return 0.0f;
                    }
                    try {
                        const float parsed = std::stof(*v);
                        return (std::isfinite(parsed) && parsed > 0.0f) ? parsed : 0.0f;
                    } catch (...) {
                        return 0.0f;
                    }
                };
                view_state_.sidebar_width_px =
                    parse_pref(session_store->app_setting("sidebar_width"));
                view_state_.right_width_px =
                    parse_pref(session_store->app_setting("right_width"));
            }
        }
        if (!reasoning_pref_loaded_) {
            reasoning_pref_loaded_ = true;
            if (session_store) {
                view_state_.reasoning_auto_fold =
                    session_store->app_setting("reasoning_auto_fold")
                        .value_or("1") != "0";
            }
        }
        entry_render_context_.reasoning_auto_fold =
            view_state_.reasoning_auto_fold;
        entry_render_context_.collapsed_process =
            &collapsed_process_entries_;
        entry_render_context_.card_expanded =
            &view_state_.card_expanded_map;
        if (!right_pref_loaded_) {
            right_pref_loaded_ = true;
            if (session_store) {
                view_state_.right_panel_collapsed =
                    session_store->app_setting("right_collapsed")
                        .value_or("0") == "1";
                view_state_.system_view_mode =
                    session_store->app_setting("system_view_mode")
                        .value_or("0") == "1" ? 1 : 0;
            }
        }
        set_right_panel_collapsed(view_state_.right_panel_collapsed);
        set_column_width_overrides(view_state_.sidebar_width_px,
                                   view_state_.right_width_px);
        sync_composer_metrics();
        search_highlight_query_ = trim_copy(search_text());
        entry_render_context_.image_store = session_store.get();
        current_session_id_cache_ =
            session_store ? session_store->current_id() : std::string();

        const auto now_ms = static_cast<std::int64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
        const bool tick_due =
            now_ms - view_state_.last_data_refresh_ms >= 500;
        const bool mem_opened = memory_panel_open_ &&
                                !view_state_.prev_memory_open;
        const bool ops_opened = operations_panel_open_ &&
                                !view_state_.prev_operations_open;
        const bool arc_opened = archive_panel_open_ &&
                                !view_state_.prev_archive_open;
        view_state_.prev_memory_open = memory_panel_open_;
        view_state_.prev_operations_open = operations_panel_open_;
        view_state_.prev_archive_open = archive_panel_open_;

        // 目标与作业包含定时器/后台进程动态变化，在帧前边界按脏位或短间隔同步。
        if ((view_state_.data_dirty_mask & kUiDirtyGoal) != 0 || tick_due) {
            refresh_goal();
            view_state_.data_dirty_mask &= ~kUiDirtyGoal;
        }
        if ((view_state_.data_dirty_mask & kUiDirtyJobs) != 0 || tick_due) {
            refresh_jobs_snapshot();
            view_state_.data_dirty_mask &= ~kUiDirtyJobs;
        }
        if (memory_panel_open_ &&
            ((view_state_.data_dirty_mask & kUiDirtyMemory) != 0 ||
             mem_opened || tick_due)) {
            refresh_memory_snapshot();
            view_state_.data_dirty_mask &= ~kUiDirtyMemory;
        }
        if (operations_panel_open_ &&
            ((view_state_.data_dirty_mask & kUiDirtyOperations) != 0 ||
             ops_opened || tick_due)) {
            refresh_operations_snapshot();
            view_state_.data_dirty_mask &= ~kUiDirtyOperations;
        }
        if (archive_panel_open_ &&
            ((view_state_.data_dirty_mask & kUiDirtyArchive) != 0 ||
             arc_opened || tick_due)) {
            refresh_archive_snapshot();
            view_state_.data_dirty_mask &= ~kUiDirtyArchive;
        }
        if (tick_due) {
            view_state_.last_data_refresh_ms = now_ms;
        }
    }

void App::register_sidebar_row_focus(libliui::ui::Canvas &canvas,
                                     const Rect &vis_rect,
                                     const std::string &action_node) {
        if (action_node.empty() || vis_rect.width <= 4.0f || vis_rect.height <= 4.0f) {
            return;
        }
        // 会话行/搜索结果行由 draw_sidebar_row 纯绘制（非 draw_tracked_button），但 World 已发布同名按钮节点与 invoke。
        // 此处把与视觉卡片完全一致的 vis 矩形注册进按钮 bridge，使主界面 Tab/Shift+Tab 按视觉顺序遍历会话列表，
        // Enter/Space 走 handle_tab_focus_or_escape -> world_action(invoke) 调 open_conversation / open_search_hit，
        // 鼠标点击与 row.selected / row.hovered 视觉仍走原分支完全不变。
        button_bridge_frame_.push_back(ButtonBridgeItem{action_node, action_node, vis_rect, false});
        if (view_state_.focused_control_id == action_node) {
            (void)canvas.stroke(Rect{vis_rect.x - 1.5f, vis_rect.y - 1.5f,
                                    vis_rect.width + 3.0f, vis_rect.height + 3.0f},
                                9.5f, 1.5f, ThemeColor::focus_ring);
        }
    }

void App::draw(Canvas &base, const Theme &theme) {
        {
            {
                std::lock_guard lock(approval_mutex_);
                (void)sync_approval_queue_display_locked();
            }
            {
                std::lock_guard lock(question_mutex_);
                (void)sync_question_queue_display_locked();
            }
        }
        const auto size = base.size();
        if (!size) {
            return;
        }
        window_width = size->width;
        window_height = size->height;
        if (cache_theme_ != &theme) {
            cache_theme_ = &theme;
            reset_appearance_caches();
        }
        theme_ = &theme;
        frame_core_canvas_ = base.native_handle();
        button_bridge_frame_.clear();
        tooltip_targets_frame_.clear();
        conversation_view_cache_.doc_rebuild_this_frame = 0;
        system_view_cache_.doc_rebuild_this_frame = 0;
        sync_composer_metrics();
        const auto layout = compute_layout_snapshot(
            size->width, size->height, view_state_);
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
        const Rect sidebar = layout.sidebar;
        const Rect center = layout.center;
        const Rect right = layout.right;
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
            Rect{sidebar.x, sidebar.y + 72.0f,
                 sidebar.width, 1.0f},
            0.0f, ThemeColor::line);
        (void)canvas.fill(
            Rect{right.x + 14.0f, right.y + 72.0f, right.width - 28.0f,
                 1.0f},
            0.0f, ThemeColor::line);

        (void)canvas.draw_text(sidebar.x + 16.0f, sidebar.y + 42.0f,
                               "景", TextRole::display, ThemeColor::text);
        (void)canvas.draw_text(sidebar.x + 16.0f, sidebar.y + 60.0f,
                               "实现愿望的窗口", TextRole::caption,
                               ThemeColor::text_dim);
        libliui::ui::ButtonDesc new_chat;
        new_chat.label = "新对话";
        new_chat.icon = "plus";
        new_chat.kind = libliui::ui::ButtonKind::primary;
        new_chat.state = libliui::ui::ButtonState::none;
        new_chat.height = 38.0f;
        (void)draw_tracked_button(canvas, layout.new_chat,
                                       new_chat, "jing.new_chat");
        const std::string sidebar_heading =
            search_active() ? std::string("搜索") : std::string("会话");
        float heading_baseline = sidebar_export_rect().y + 18.0f;
        if (const auto hs = canvas.text_style(TextRole::label,
                                              ThemeColor::text_dim)) {
            if (const auto hm = canvas.base().text_metrics(*hs)) {
                const float lh = hm->line_height > 0.0f ? hm->line_height
                                                        : 19.0f;
                // 与 button.cpp 内部 label 基线公式一致，确保与右侧导出/分支共线。
                heading_baseline = sidebar_export_rect().y +
                    (sidebar_export_rect().height - lh) * 0.5f + hm->ascent;
            }
        }
        (void)canvas.draw_text(sidebar.x + 14.0f, heading_baseline,
                               sidebar_heading, TextRole::label,
                               ThemeColor::text_dim);
        {
            libliui::ui::ButtonDesc export_button;
            export_button.label = "导出";
            export_button.kind = libliui::ui::ButtonKind::ghost;
            export_button.height = sidebar_export_rect().height;
            export_button.state =
                (busy_ || !session_store)
                    ? libliui::ui::ButtonState::disabled
                    : libliui::ui::ButtonState::none;
            (void)draw_tracked_button(
                canvas, sidebar_export_rect(), export_button);
        }
        {
            libliui::ui::ButtonDesc fork_button;
            fork_button.label = "分支";
            fork_button.kind = libliui::ui::ButtonKind::ghost;
            fork_button.height = sidebar_fork_rect().height;
            fork_button.state =
                (busy_ || !session_store || entries.empty())
                    ? libliui::ui::ButtonState::disabled
                    : libliui::ui::ButtonState::none;
            (void)draw_tracked_button(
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
            const Rect field = layout.search_field;
            libliui::ui::SearchFieldDesc search_desc;
            search_desc.value = shown;
            search_desc.placeholder = "搜索会话…";
            libliui::ui::SearchFieldState sf_state =
                libliui::ui::SearchFieldState::none;
            if (search_focused_) {
                sf_state = sf_state | libliui::ui::SearchFieldState::focused;
            }
            if (view_state_.pointer_inside &&
                contains(field, view_state_.pointer_x,
                         view_state_.pointer_y)) {
                sf_state = sf_state | libliui::ui::SearchFieldState::hovered;
            }
            search_desc.state = sf_state;
            search_desc.width = field.width;
            (void)canvas.base().push_clip(field);
            (void)libliui::ui::draw_search_field(canvas, field, search_desc);
            (void)canvas.base().pop_clip();
            if (search_focused_) {
                // SearchField 内部 text_x = field.x + 12 + 16 + 8 = field.x + 36。
                const float pad = 36.0f;
                const std::size_t caret_bytes = std::min(
                    cursor + preedit.size(), shown.size());
                const auto width = canvas.measure_text(
                    shown.substr(0, caret_bytes), TextRole::label,
                    ThemeColor::text);
                const float caret_x = std::min(
                    field.x + pad + (width ? *width : 0.0f),
                    field.x + field.width - 34.0f);
                search_caret_rect_ =
                    Rect{caret_x, field.y + 8.0f, 2.0f,
                         field.height - 16.0f};
                (void)canvas.fill(
                    Rect{caret_x, field.y + 8.0f, 2.0f,
                         field.height - 16.0f},
                    0.0f, ThemeColor::accent);
            } else {
                search_caret_rect_ = Rect{};
            }
            const Rect scope = sidebar_search_scope_rect();
            const std::string scope_label =
                search_current_only_ ? "当前" : "全部";
            // 与搜索框等高 34px 的圆角细边按钮：idle 浅底细边、悬停 hover 底、选中 accent_soft 底，不再像框外飘字。
            const bool scope_hover = view_state_.pointer_inside &&
                contains(scope, view_state_.pointer_x, view_state_.pointer_y);
            if (search_current_only_) {
                (void)canvas.base().fill_rect(
                    scope, jing_theme_custom_color(
                               theme, "accent_soft",
                               libliui::core::Color{0.88f, 0.95f, 0.94f, 1.0f}),
                    8.0f);
            } else {
                (void)canvas.fill(scope, 8.0f,
                                  scope_hover ? ThemeColor::hover
                                              : ThemeColor::elevated);
                (void)canvas.stroke(scope, 8.0f, 1.0f, ThemeColor::line);
            }
            const ThemeColor scope_color =
                search_current_only_ ? ThemeColor::accent
                                     : ThemeColor::text_dim;
            const auto scope_w =
                canvas.measure_text(scope_label, TextRole::caption,
                                    scope_color);
            const float sx = scope.x + std::max(
                0.0f, (scope.width - (scope_w ? *scope_w : 24.0f)) * 0.5f);
            float sb_base = scope.y + 22.0f;
            if (const auto sst = canvas.text_style(TextRole::caption, scope_color)) {
                if (const auto sm = canvas.base().text_metrics(*sst)) {
                    if (sm->line_height > 0.0f) {
                        sb_base = scope.y + (scope.height - sm->line_height) * 0.5f +
                                  sm->ascent;
                    }
                }
            }
            (void)canvas.draw_text(sx, sb_base, scope_label,
                                   TextRole::caption, scope_color);
        }

        const Rect session_view = layout.session_viewport;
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
                empty.role = TextRole::label;
                empty.color = ThemeColor::text_dim;
                empty.align = libliui::ui::LabelAlign::center;
                (void)libliui::ui::draw_label(
                    canvas,
                    {session_view.x + 12.0f, session_view.y + 112.0f,
                    session_view.width - 24.0f, 24.0f},
                    empty);
                const float cx = session_view.x + session_view.width * 0.5f;
                const Rect sb{cx - 19.0f, session_view.y + 58.0f, 38.0f, 38.0f};
                (void)canvas.fill(sb, 10.0f, ThemeColor::fill);
                (void)canvas.draw_icon("search",
                    {sb.x + 10.0f, sb.y + 10.0f, 18.0f, 18.0f}, ThemeColor::text_dim);
                const std::string tip = fit_text_to_width(
                    canvas, "换个关键词或切换搜索范围试试",
                    session_view.width - 24.0f, TextRole::caption);
                const auto tw = canvas.measure_text(tip, TextRole::caption, ThemeColor::faint);
                (void)canvas.draw_text(
                    cx - (tw ? *tw : 140.0f) * 0.5f, session_view.y + 150.0f,
                    tip, TextRole::caption, ThemeColor::faint);
            } else {
                const float pitch = search_result_height;
                const int total = static_cast<int>(search_hits_.size());
                const int first = std::clamp(
                    static_cast<int>(std::floor(sidebar_scroll_ / pitch)),
                    0, std::max(0, total - 1));
                const int last = std::clamp(
                    static_cast<int>(std::ceil(
                        (sidebar_scroll_ + session_view.height) / pitch)) + 1,
                    first, total);
                if (last > first) {
                    const float ptr_y = view_state_.pointer_y;
                    const bool ptr_in = view_state_.pointer_inside &&
                        contains(session_view, view_state_.pointer_x, ptr_y);
                    for (int i = first; i < last; ++i) {
                        const jing::SessionSearchHit &hit =
                            search_hits_[static_cast<std::size_t>(i)];
                        const std::string session_title =
                            session_title_for(hit.session_id);
                        const std::string event_title =
                            hit.title.empty()
                                ? (hit.channel == "system" ? "控制流"
                                                          : "聊天")
                                : hit.title;
                        const std::string time =
                            entry_time_label(hit.timestamp);
                        // 第二行直接展示匹配上下文 snippet（仅用 HH:MM 短时间前缀，去掉占满整行的长日期与重复「聊天」字样）。
                        const std::size_t sp = time.find_last_of(' ');
                        const std::string hms = time.substr(sp == std::string::npos ? 0 : sp + 1);
                        const std::string hhmm = hms.size() >= 5 ? hms.substr(0, 5) : hms;
                        std::string snippet_flat = hit.snippet;
                        for (char &ch : snippet_flat) {
                            if (ch == 10 || ch == 13 || ch == 9) ch = 32;
                        }
                        snippet_flat = trim_copy(snippet_flat);
                        std::string meta = hhmm;
                        if (!snippet_flat.empty()) {
                            if (!meta.empty()) meta += "  ";
                            meta += snippet_flat;
                        }
                        const bool current =
                            session_store &&
                            hit.session_id == session_store->current_id();
                        const float row_screen_y =
                            session_view.y - sidebar_scroll_ +
                            static_cast<float>(i) * pitch;
                        SidebarRowStyleInput row_in;
                        row_in.label = session_title + " · " + event_title;
                        row_in.detail = std::move(meta);
                        row_in.icon = hit.channel == "system" ? "keyboard" : "message-square";
                        row_in.selected = current;
                        row_in.hovered = ptr_in && ptr_y >= row_screen_y &&
                            ptr_y < row_screen_y + pitch;
                        draw_sidebar_row(canvas, theme, session_view,
                                         row_screen_y, row_in);
                        register_sidebar_row_focus(
                            canvas,
                            sidebar_session_row_visual_rect(session_view, row_screen_y),
                            "jing.search_result." + hit.session_id + "." +
                                std::to_string(hit.seq));
                    }
                }
            }
        } else {
            // 扁平分组渲染：分组标题 30px、会话逻辑步距 48px（与 sidebar_session_at / World bounds 一致）。
            float cursor_y = session_view.y - sidebar_scroll_;
            std::size_t pos = 0;
            while (pos < session_items.size()) {
                if (session_items[pos].header) {
                    const float header_top = cursor_y;
                    if (header_top + session_items[pos].height >=
                            session_view.y &&
                        header_top <=
                            session_view.y + session_view.height) {
                        libliui::ui::LabelDesc header;
                        header.text = session_items[pos].label;
                        header.role = TextRole::caption;
                        header.color = ThemeColor::faint;
                        (void)libliui::ui::draw_label(
                            canvas,
                            {session_view.x + 16.0f, header_top + 4.0f,
                             session_view.width - 32.0f, 22.0f},
                            header);
                    }
                    cursor_y += session_items[pos].height;
                    ++pos;
                    continue;
                }
                while (pos < session_items.size() &&
                       !session_items[pos].header) {
                    const SidebarSessionItem &item = session_items[pos];
                    const float row_h = item.height;
                    const float row_top = cursor_y;
                    cursor_y += row_h;
                    ++pos;
                    if (row_top + row_h < session_view.y ||
                        row_top > session_view.y + session_view.height) {
                        continue;
                    }
                    if (item.session_index >= sessions.size()) {
                        continue;
                    }
                    const jing::SessionSummary &summary =
                        sessions[item.session_index];
                    SidebarRowStyleInput row_in;
                    row_in.label = summary.title.empty()
                        ? std::string("新对话") : summary.title;
                    row_in.detail =
                        (summary.parent_id.empty()
                             ? std::string()
                             : std::string("分支 · ")) +
                        std::to_string(summary.entry_count) + " 条 · " +
                        session_time_label(summary.updated_at);
                    const bool slot_running_for_row =
                        session_slot_is_running(summary.id);
                    if (slot_running_for_row) {
                        row_in.detail += " · 运行中";
                    }
                    const std::size_t pending_appr_for_row =
                        pending_approval_count_for(summary.id);
                    if (pending_appr_for_row > 0) {
                        row_in.detail += " · 待审批(" +
                            std::to_string(pending_appr_for_row) + ")";
                    } else if (!slot_running_for_row) {
                        row_in.detail += " · 空闲";
                    }
                    row_in.icon = summary.parent_id.empty()
                        ? "message-square" : "corner-down-right";
                    row_in.selected = session_store &&
                        summary.id == session_store->current_id();
                    row_in.hovered = view_state_.pointer_inside &&
                        contains(session_view, view_state_.pointer_x,
                                 view_state_.pointer_y) &&
                        view_state_.pointer_y >= row_top &&
                        view_state_.pointer_y < row_top + row_h;
                    row_in.depth = item.depth;
                    row_in.reserve_trailing = row_in.hovered;
                    draw_sidebar_row(canvas, theme, session_view,
                                     row_top, row_in);
                    register_sidebar_row_focus(
                        canvas, sidebar_session_row_visual_rect(session_view, row_top),
                        "jing.session." + summary.id);
                    // 仅当标题实际超宽被截断时才提供「完整标题」悬停 Tooltip（完整可见标题不弹冗余 Tip）。
                    {
                        const Rect vis = sidebar_session_row_visual_rect(session_view, row_top);
                        const int sd = std::clamp(row_in.depth, 0, 4);
                        const float tx = vis.x + 12.0f + static_cast<float>(sd) * 14.0f + 25.0f;
                        const float re = row_in.reserve_trailing
                            ? (vis.x + vis.width - 34.0f) : (vis.x + vis.width - 12.0f);
                        const float mw = std::max(24.0f, re - tx);
                        if (fit_text_to_width(canvas, row_in.label, mw, TextRole::label) != row_in.label) {
                            tooltip_targets_frame_.emplace_back(
                                Rect{tx - 4.0f, vis.y, mw + 8.0f, vis.height},
                                std::string("session_title:") + summary.id, row_in.label);
                        }
                    }
                }
            }
        }
        (void)canvas.base().pop_clip();

        if (const auto action_rect = session_hover_ellipsis_rect()) {
            libliui::ui::IconButtonDesc ib;
            ib.icon = "ellipsis";
            ib.size = action_rect->width;
            ib.icon_size = 13.0f;
            if (view_state_.pointer_inside &&
                contains(*action_rect, view_state_.pointer_x,
                         view_state_.pointer_y)) {
                ib.state = libliui::ui::IconButtonState::hovered;
            }
            (void)libliui::ui::draw_icon_button(canvas, *action_rect, ib);
            tooltip_targets_frame_.emplace_back(*action_rect,
                std::string("sess_ellipsis"), std::string("会话操作菜单"));
        }

        // FE-04 左栏底部 2x2 ghost 导航按钮网格（带内置图标，接入行为桥与稳定节点 id）。
        libliui::ui::ButtonDesc archive_button;
        archive_button.label = "冷归档";
        archive_button.icon = "folder";
        archive_button.kind = libliui::ui::ButtonKind::ghost;
        archive_button.height = 34.0f;
        (void)draw_tracked_button(canvas, layout.archive,
                                  archive_button, "jing.archive");
        libliui::ui::ButtonDesc operations_button;
        operations_button.label = "账本";
        operations_button.icon = "list-ordered";
        operations_button.kind = libliui::ui::ButtonKind::ghost;
        operations_button.height = 34.0f;
        (void)draw_tracked_button(canvas, layout.operations,
                                  operations_button, "jing.operations");
        libliui::ui::ButtonDesc memory_button;
        memory_button.label = "记忆";
        memory_button.icon = "sparkles";
        memory_button.kind = libliui::ui::ButtonKind::ghost;
        memory_button.height = 34.0f;
        (void)draw_tracked_button(canvas, layout.memory,
                                  memory_button, "jing.memory");
        libliui::ui::ButtonDesc settings_button;
        settings_button.label = "设置";
        settings_button.icon = "settings";
        settings_button.kind = libliui::ui::ButtonKind::ghost;
        settings_button.height = 34.0f;
        (void)draw_tracked_button(canvas, layout.settings,
                                  settings_button, "jing.settings");

        // FE-04 三栏 Splitter 把手绘制（hover/dragging 变色，弹层在其后绘制自然覆盖把手）。
        {
            const ColumnSplitterSpec ls = left_column_splitter_for(
                size->width, size->height, layout.sidebar.width,
                layout.right.width, view_state_.splitter_left_hovered,
                view_state_.splitter_left_dragging);
            const ColumnSplitterSpec rs = right_column_splitter_for(
                size->width, size->height, layout.sidebar.width,
                layout.right.width, view_state_.splitter_right_hovered,
                view_state_.splitter_right_dragging);
            (void)libliui::ui::draw_splitter(canvas, ls.area, ls.desc);
            (void)libliui::ui::draw_splitter(canvas, rs.area, rs.desc);
        }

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
        if (!status.empty() || busy_) {
            // 顶栏状态去重与分级：「模型 xxx · …」前缀与底部工具行模型按钮重复，顶栏只显示真正的状态部分；
            // 「未配置」凭据提示用正文深色 + info 小图标提示，区别于普通「待命」灰字。
            std::string_view top_status_view(status);
            const std::string model_sep = " · ";
            if (top_status_view.starts_with("模型 ")) {
                const std::size_t sep_pos = top_status_view.find(model_sep);
                if (sep_pos != std::string_view::npos) {
                    top_status_view = top_status_view.substr(sep_pos + model_sep.size());
                }
            }
            const bool credential_hint =
                top_status_view.find("未配置") != std::string_view::npos;
            libliui::ui::LabelDesc status_desc;
            status_desc.text = top_status_view;
            status_desc.role = TextRole::caption;
            status_desc.color = credential_hint ? ThemeColor::text : ThemeColor::text_dim;
            status_desc.align = libliui::ui::LabelAlign::right;
            (void)libliui::ui::draw_label(
                canvas,
                layout.status_label,
                status_desc);
            float status_text_w = 0.0f;
            if (!top_status_view.empty()) {
                if (const auto m = canvas.measure_text(top_status_view, TextRole::caption, status_desc.color)) {
                    status_text_w = *m;
                }
            }
            if (credential_hint && !busy_) {
                const float text_left =
                    layout.status_label.x + layout.status_label.width - status_text_w;
                const float icon_x = std::max(layout.status_label.x - 16.0f, text_left - 19.0f);
                (void)canvas.draw_icon(
                    "info",
                    {icon_x, layout.status_label.y + (layout.status_label.height - 13.0f) * 0.5f, 13.0f, 13.0f},
                    ThemeColor::accent);
            }
            if (busy_) {
                // 顶栏状态文字左侧青瓷 Spinner：指示回合进行中，零遮挡消息流且全忙碌阶段一致。
                const float sw = status_text_w > 0.0f ? status_text_w : 84.0f;
                const float text_left = layout.status_label.x + layout.status_label.width - sw;
                const float sp_x = std::max(layout.status_label.x, text_left - 22.0f);
                const auto now_s = std::chrono::duration<double>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                libliui::ui::SpinnerDesc sp;
                sp.thickness = 2.0f;
                sp.phase = static_cast<float>(std::fmod(now_s * 2.4, 1.0));
                (void)libliui::ui::draw_spinner(
                    canvas, {sp_x, layout.status_label.y + 5.0f, 14.0f, 14.0f}, sp);
                request_frame();
            }
        }
        refresh_live_conversation_entries();
        const std::string current_session =
            session_store ? session_store->current_id() : std::string{};
        if (goal_) {
            const jing::Goal &goal = *goal_;
            const Rect strip = goal_strip_rect();
            (void)canvas.fill(strip, 10.0f, ThemeColor::elevated);
            (void)canvas.stroke(strip, 10.0f, 1.0f, ThemeColor::line);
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
            const bool is_active = (goal.status == "active");
            const bool is_blocked = (goal.status == "blocked");
            // 标题行（左侧小状态点 + 「目标」正文色 label + 状态 Badge + 弱色轮次 caption）
            const ThemeColor dot_color =
                is_blocked ? ThemeColor::danger
                           : (is_active ? ThemeColor::accent : ThemeColor::text_dim);
            (void)canvas.fill(Rect{strip.x + 14.0f, strip.y + 18.5f, 7.0f, 7.0f},
                              3.5f, dot_color);
            const float title_baseline = strip.y + 26.0f;
            (void)canvas.draw_text(strip.x + 28.0f, title_baseline, "目标",
                                   TextRole::label, ThemeColor::text);
            float cursor_x = strip.x + 28.0f;
            if (const auto tw_goal = canvas.measure_text("目标", TextRole::label, ThemeColor::text)) {
                cursor_x += *tw_goal + 8.0f;
            } else {
                cursor_x += 34.0f;
            }
            libliui::ui::BadgeDesc gbd;
            gbd.label = status_text;
            gbd.tone = is_blocked ? libliui::ui::BadgeTone::danger
                       : (is_active ? libliui::ui::BadgeTone::accent
                                    : libliui::ui::BadgeTone::neutral);
            if (const auto bsz = libliui::ui::measure_badge(canvas, gbd)) {
                const float by = (title_baseline - 4.0f) - bsz->height * 0.5f;
                (void)libliui::ui::draw_badge(
                    canvas, Rect{cursor_x, by, bsz->width, bsz->height}, gbd);
                cursor_x += bsz->width + 10.0f;
            }
            const std::string round_text =
                "第 " + std::to_string(goal.round) + "/" +
                std::to_string(goal.max_rounds) + " 轮";
            (void)canvas.draw_text(cursor_x, title_baseline, round_text,
                                   TextRole::caption, ThemeColor::text_dim);
            const bool show_toggle = (goal.status != "completed");
            const float right_buttons_left =
                show_toggle ? goal_toggle_rect().x : goal_clear_rect().x;
            if (is_blocked && !goal.blocked_reason.empty()) {
                if (const auto rw = canvas.measure_text(round_text, TextRole::caption, ThemeColor::text_dim)) {
                    cursor_x += *rw + 4.0f;
                }
                const float reason_max_w = right_buttons_left - 14.0f - cursor_x;
                if (reason_max_w > 60.0f) {
                    const std::string reason_shown = fit_text_to_width(
                        canvas, goal.blocked_reason, reason_max_w, TextRole::caption);
                    (void)canvas.draw_text(cursor_x, title_baseline, reason_shown,
                                           TextRole::caption, ThemeColor::danger);
                }
            }
            // 副标题：按可用像素宽截断的 caption 目标描述（避让右侧按钮，不再硬切 40 码点）
            const float desc_max_w = std::max(
                40.0f, right_buttons_left - 14.0f - (strip.x + 28.0f));
            const std::string desc_shown = fit_text_to_width(
                canvas, goal.objective, desc_max_w, TextRole::caption);
            (void)canvas.draw_text(strip.x + 28.0f, strip.y + 45.0f, desc_shown,
                                   TextRole::caption, ThemeColor::text_dim);
            // 长目标仅截断时悬停弹出完整目标（CherryHQ #25785：目标内容必须可见，不弹冗余 Tip）。
            if (desc_shown != goal.objective) {
                tooltip_targets_frame_.emplace_back(
                    Rect{strip.x + 24.0f, strip.y + 30.0f,
                         std::min(desc_max_w + 16.0f, right_buttons_left - 10.0f - (strip.x + 24.0f)), 22.0f},
                    std::string("goal_objective_tip"), goal.objective);
            }
            if (show_toggle) {
                libliui::ui::ButtonDesc toggle;
                toggle.label = goal.status == "active" ? "暂停" : "继续";
                toggle.kind = libliui::ui::ButtonKind::secondary;
                toggle.height = goal_toggle_rect().height;
                (void)draw_tracked_button(
                    canvas, goal_toggle_rect(), toggle, "jing.goal.toggle");
            }
            libliui::ui::ButtonDesc clear;
            clear.label = "清除";
            clear.kind = libliui::ui::ButtonKind::ghost;
            clear.height = goal_clear_rect().height;
            (void)draw_tracked_button(
                canvas, goal_clear_rect(), clear, "jing.goal.clear");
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
        draw_welcome_starter_overlay(canvas);
        draw_background_tasks_strip(canvas);
        if (!agency_auth_queue_.empty()) {
            const Rect card{layout.input_panel.x + 20.0f,
                            std::max(48.0f, layout.input_panel.y - 150.0f),
                            380.0f, 136.0f};
            (void)canvas.fill(card, 12.0f, ThemeColor::elevated);
            (void)canvas.stroke(card, 12.0f, 1.3f, ThemeColor::accent);
            libliui::ui::ButtonDesc b1, b2;
            b1.label = "允许接入";
            b1.kind = libliui::ui::ButtonKind::primary;
            b1.height = 32.0f;
            b2.label = "拒绝接入";
            b2.kind = libliui::ui::ButtonKind::secondary;
            b2.height = 32.0f;
            (void)draw_tracked_button(canvas,
                                      Rect{card.x + 16.0f, card.y + 88.0f, 140.0f, 34.0f},
                                      b1, "jing.agency_auth.allow");
            (void)draw_tracked_button(canvas,
                                      Rect{card.x + 172.0f, card.y + 88.0f, 140.0f, 34.0f},
                                      b2, "jing.agency_auth.deny");
        }

        // FE-05 圆角 Composer 卡片容器：12px 青瓷微圆角，整张卡片承载聚焦描边，内嵌无框多行输入 + 底部紧凑工具行。
        const Rect panel = layout.input_panel;
        const Rect text_field = layout.input_field;
        const Rect toolbar_model = layout.toolbar.model;
        const Rect toolbar_perm = layout.toolbar.permission;
        const Rect toolbar_dc = layout.toolbar.desktop_control;
        const Rect toolbar_send = layout.toolbar.send;
        (void)canvas.fill(panel, 12.0f, ThemeColor::elevated);
        (void)canvas.stroke(panel, 12.0f, 1.0f,
                            input_focused_ ? ThemeColor::accent
                                           : ThemeColor::line);
        draw_input_editor(canvas, theme, text_field);

        const std::string open_menu_kind = active_overlay_menu_kind();

        // 权限 menu_button（ghost 单色图标文字，菜单打开或完全权限放权态用 tonal 轻高亮）
        libliui::ui::MenuButtonDesc permission_mb;
        const auto perm_mode =
            agent ? agent->permission_mode()
                  : jing::PermissionMode::workspace_write;
        const std::string permission_label_shown = fit_text_to_width(
            canvas, permission_label(perm_mode),
            std::max(20.0f, toolbar_perm.width - 68.0f), TextRole::label);
        permission_mb.label = permission_label_shown;
        permission_mb.icon =
            perm_mode == jing::PermissionMode::read_only ? "lock" : "lock-open";
        permission_mb.kind =
            (open_menu_kind == "permission" ||
             perm_mode == jing::PermissionMode::full_access)
                ? libliui::ui::ButtonKind::tonal
                : libliui::ui::ButtonKind::ghost;
        permission_mb.height = toolbar_perm.height;
        const bool perm_warn = (perm_mode == jing::PermissionMode::full_access);
        (void)draw_tracked_menu_button(canvas, toolbar_perm, permission_mb,
                                       "jing.permission", perm_warn);

        // 桌面控制紧凑按钮（ghost 与工具行统一，激活/开启中切 tonal 高亮）
        libliui::ui::ButtonDesc desktop_button;
        desktop_button.label = "控制";
        desktop_button.icon = "keyboard";
        desktop_button.kind = (desktop_control_ready() || desktop_control_opening())
                                  ? libliui::ui::ButtonKind::tonal
                                  : libliui::ui::ButtonKind::ghost;
        desktop_button.state =
            desktop_control_opening()
                ? libliui::ui::ButtonState::disabled
                : libliui::ui::ButtonState::none;
        desktop_button.height = toolbar_dc.height;
        (void)draw_tracked_button(
            canvas, toolbar_dc, desktop_button, "jing.desktop_control");
        if (desktop_control_ready()) {
            constexpr float dot_size = 5.0f;
            (void)canvas.base().fill_rect(
                Rect{toolbar_dc.x + toolbar_dc.width - 9.0f,
                     toolbar_dc.y + 5.0f, dot_size, dot_size},
                libliui::core::Color{0.16f, 0.72f, 0.34f, 1.0f},
                dot_size * 0.5f);
        }

        // 模型 menu_button（ghost 单色文字图标，菜单打开时 tonal 轻高亮）
        const std::string model_name =
            agent ? agent->model() : default_model;
        const std::string effort_name =
            agent ? agent->reasoning_effort()
                  : default_reasoning_effort;
        libliui::ui::MenuButtonDesc model_mb;
        const std::string model_label_shown = fit_text_to_width(
            canvas, model_name + " · " + reasoning_label(effort_name),
            std::max(20.0f, toolbar_model.width - 68.0f), TextRole::label);
        model_mb.label = model_label_shown;
        model_mb.icon = "sparkles";
        model_mb.kind = open_menu_kind == "model"
                            ? libliui::ui::ButtonKind::tonal
                            : libliui::ui::ButtonKind::ghost;
        model_mb.height = toolbar_model.height;
        (void)draw_tracked_menu_button(canvas, toolbar_model, model_mb,
                                       "jing.model");

        // 发送/停止统一规格主按钮（紧凑 30px 高，busy 切换不改变宽高）
        libliui::ui::ButtonDesc send;
        send.label = busy_ ? "停止" : "发送";
        send.icon = busy_ ? "square" : "send";
        send.kind = busy_ ? libliui::ui::ButtonKind::danger
                          : libliui::ui::ButtonKind::primary;
        send.state = (!busy_ && !has_non_space(input_text()))
                         ? libliui::ui::ButtonState::disabled
                         : libliui::ui::ButtonState::none;
        send.height = toolbar_send.height;
        (void)draw_tracked_button(canvas, toolbar_send, send, "jing.send");

        // 底部页脚精简：只保留当前必要的按键提示（权限说明由工具行权限按钮自身表达，不再重复长句）。
        const std::string footer =
            (session_store && session_store->has_older_entries()
                 ? "PageUp 加载更早 · "
                 : std::string{}) +
            (busy_ ? "Enter 追加排队 · Shift+Enter 换行"
                   : "Enter 发送 · Shift+Enter 换行");
        const float footer_baseline = panel.y + panel.height + 20.0f;
        (void)canvas.draw_text(panel.x + 6.0f, footer_baseline, footer,
                               TextRole::caption, ThemeColor::faint);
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
                                   : ThemeColor::faint;
            const auto measured =
                libliui::ui::measure_label(canvas, usage_desc);
            const auto left_w = canvas.measure_text(
                footer, TextRole::caption, ThemeColor::faint);
            if (measured &&
                measured->width < panel.width - 24.0f) {
                const float text_x =
                    panel.x + panel.width - measured->width - 6.0f;
                const float left_edge =
                    panel.x + (left_w ? *left_w : 0.0f);
                // 文字左侧放 48x4 进度条，与文字视觉中心对齐；空间不足时只画文字。
                const float bar_x = text_x - 8.0f - 48.0f;
                if (bar_x > left_edge + 16.0f) {
                    libliui::ui::ProgressDesc pd;
                    pd.value = static_cast<float>(std::clamp(ratio, 0.0, 1.0));
                    pd.width = 48.0f;
                    pd.height = 4.0f;
                    (void)libliui::ui::draw_progress(
                        canvas, {bar_x, footer_baseline - 7.5f, 48.0f, 4.0f},
                        pd);
                }
                (void)canvas.draw_text(
                    text_x, footer_baseline, usage,
                    TextRole::caption, usage_desc.color);
            }
        }

        if (!view_state_.right_panel_collapsed) {
            libliui::ui::LabelDesc sys_title;
            sys_title.text = "系统";
            sys_title.role = TextRole::title;
            sys_title.color = ThemeColor::text;
            (void)libliui::ui::draw_label(
                canvas, {right.x + 16.0f, right.y + 22.0f, 140.0f, 32.0f},
                sys_title);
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
            const std::string jobs_label =
                running_jobs > 0
                    ? "作业 " + std::to_string(running_jobs)
                    : std::string("作业");
            libliui::ui::ButtonDesc jobs_button;
            jobs_button.label = jobs_label;
            jobs_button.kind = jobs_panel_open_
                                   ? libliui::ui::ButtonKind::tonal
                                   : libliui::ui::ButtonKind::ghost;
            jobs_button.state =
                (jobs_row_count() == 0 && !jobs_panel_open_)
                    ? libliui::ui::ButtonState::disabled
                    : libliui::ui::ButtonState::none;
            jobs_button.height = jobs_button_rect().height;
            (void)draw_tracked_button(canvas, jobs_button_rect(),
                                           jobs_button);
            if (busy_ && agent) {
                libliui::ui::ButtonDesc stop;
                stop.label = "停止";
                stop.kind = libliui::ui::ButtonKind::secondary;
                stop.height = system_action_rect().height;
                (void)draw_tracked_button(canvas, system_action_rect(),
                                               stop);
            }
        }
        if (!view_state_.right_panel_collapsed) {
            static const std::array<std::string_view, 2> kSysSegLabels{
                "终端卡片", "实时流"};
            libliui::ui::SegmentedDesc seg;
            seg.labels = kSysSegLabels;
            seg.selected = view_state_.system_view_mode;
            seg.hovered = -1;
            seg.proportional = false;
            seg.height = 30.0f;
            if (view_state_.pointer_inside &&
                contains(system_segmented_rect(), view_state_.pointer_x,
                         view_state_.pointer_y)) {
                const Rect sr = system_segmented_rect();
                seg.hovered =
                    (view_state_.pointer_x - sr.x < sr.width * 0.5f) ? 0 : 1;
            }
            (void)libliui::ui::draw_segmented(
                canvas, system_segmented_rect(), seg);
            if (view_state_.system_view_mode == 0) {
                draw_terminal_cards_view(canvas);
            } else {
                draw_entries_view(canvas, entries_snapshot, system_view_cache_,
                                  document_tester,
                                  Entry::Channel::system,
                                  system_rect(),
                                  "系统调用、shell 命令和输入输出会显示在这里。",
                                  system_scroll_, system_scroll_to_bottom_,
                                  current_session, &text_selection_,
                                  &system_scroll_target_, false, false, nullptr,
                                  0, &App::draw_entry_image_overlay, this);
            }
        }
        {
            libliui::ui::IconButtonDesc cb;
            cb.icon = view_state_.right_panel_collapsed ? "chevron-left"
                                                       : "chevron-right";
            cb.size = view_state_.right_panel_collapsed ? 30.0f : 28.0f;
            cb.icon_size = 14.0f;
            cb.active = view_state_.right_panel_collapsed;
            (void)libliui::ui::draw_icon_button(
                canvas, right_collapse_button_rect(), cb);
            tooltip_targets_frame_.emplace_back(
                right_collapse_button_rect(), std::string("right_collapse"),
                std::string(view_state_.right_panel_collapsed
                                ? "展开系统 I/O 面板" : "折叠系统 I/O 面板"));
        }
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

        if (is_any_copy_feedback_active()) {
            request_frame();
        }
        if (rename_session_dialog_open_) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.38f}, 0.0f);
            const Rect dialog = rename_session_dialog_rect();
            (void)libliui_ui_canvas_draw_shadow(
                canvas.native_handle(),
                libliui_rect{dialog.x, dialog.y + 8.0f, dialog.width, dialog.height},
                14.0f, 28.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
            (void)libliui_ui_canvas_draw_shadow(
                canvas.native_handle(),
                libliui_rect{dialog.x, dialog.y + 2.0f, dialog.width, dialog.height},
                14.0f, 6.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
            (void)canvas.fill(dialog, 14.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 14.0f, 1.0f, ThemeColor::line);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 34.0f,
                                   "重命名会话", TextRole::title, ThemeColor::text);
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
            field_desc.state = libliui::ui::TextFieldState::focused;
            field_desc.height = field.height;
            (void)libliui::ui::draw_text_field(canvas, field, field_desc);
            float field_pad = 14.0f;
            if (theme_ != nullptr) {
                if (const auto m = theme_->metric(
                        libliui::ui::ThemeMetric::field_pad_x)) {
                    field_pad = *m;
                }
            }
            const std::size_t caret_bytes = std::min(
                cursor + preedit.size(), shown.size());
            const auto width = canvas.measure_text(
                shown.substr(0, caret_bytes), TextRole::label, ThemeColor::text);
            const float caret_x = std::min(
                field.x + field_pad + (width ? *width : 0.0f),
                field.x + field.width - 6.0f);
            rename_caret_rect_ =
                Rect{caret_x, field.y + 9.0f, 2.0f, field.height - 18.0f};
            (void)canvas.fill(rename_caret_rect_, 1.0f, ThemeColor::accent);

            // 底部独立按钮栏（与确认框家族一致：64px 高、顶部 1px 分隔线、32px 按钮垂直居中）
            (void)canvas.fill(
                Rect{dialog.x + 1.0f, dialog.y + dialog.height - 64.0f,
                     dialog.width - 2.0f, 1.0f},
                0.0f, ThemeColor::line);
            const Rect cancel_rect = rename_session_cancel_rect();
            libliui::ui::ButtonDesc cancel;
            cancel.label = "取消";
            cancel.kind = libliui::ui::ButtonKind::secondary;
            cancel.height = cancel_rect.height;
            (void)draw_tracked_button(canvas, cancel_rect, cancel);
            const Rect ok_rect = rename_session_ok_rect();
            libliui::ui::ButtonDesc ok;
            ok.label = "保存";
            ok.kind = libliui::ui::ButtonKind::primary;
            ok.height = ok_rect.height;
            (void)draw_tracked_button(canvas, ok_rect, ok);
            const std::string hint = "Enter 保存 · Esc 取消";
            const auto hint_w = canvas.measure_text(
                hint, TextRole::caption, ThemeColor::text_dim);
            if (!hint_w || *hint_w < cancel_rect.x - dialog.x - 40.0f) {
                (void)canvas.draw_text(dialog.x + 24.0f,
                                       dialog.y + dialog.height - 28.0f,
                                       hint, TextRole::caption,
                                       ThemeColor::text_dim);
            }
        }
        if (approval_command_) {
            // 吸底审批卡：白卡细边 + 左侧主题色状态竖条 + 等宽命令主体 + 底部按钮栏分隔线。
            if (approval_expanded_state()) {
                // 展开高度按命令实测折行高度计算（封顶 476），避免短命令展开后撑出大片空白灰底。
                const Rect panel_r = input_panel_rect();
                const Rect c_r = center_rect();
                const float w_est = std::min(
                    680.0f, std::min(std::max(360.0f, panel_r.width - 8.0f),
                                     std::max(320.0f, c_r.width - 24.0f)));
                const float text_w = std::max(80.0f, w_est - 40.0f - 24.0f);
                DocumentBuilder tmp_b;
                DocumentRun cr;
                cr.text = *approval_command_;
                cr.role = TextRole::caption;
                cr.color = ThemeColor::text;
                cr.mono = true;
                tmp_b.add_owned_runs(std::vector<DocumentRun>{std::move(cr)}, 0.0f, 0.0f);
                std::vector<libliui::ui::DocumentBlock> tmp_blocks;
                const auto doc_d = tmp_b.make(tmp_blocks);
                if (const auto m = libliui::ui::measure_document(canvas, doc_d, text_w)) {
                    const float need_h = static_cast<float>(m->height) + 24.0f + 24.0f + 140.0f;
                    set_approval_expand_pref_height(need_h);
                }
            }
            const Rect dialog = approval_panel_rect();
            (void)canvas.fill(dialog, 14.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 14.0f, 1.0f, ThemeColor::border);
            (void)canvas.fill(
                Rect{dialog.x + 4.0f, dialog.y + 18.0f, 3.0f, dialog.height - 36.0f},
                1.5f, ThemeColor::accent);
            (void)canvas.draw_icon(
                "triangle-alert",
                {dialog.x + 18.0f, dialog.y + 20.0f, 18.0f, 18.0f},
                ThemeColor::accent);
            (void)canvas.draw_text(dialog.x + 44.0f, dialog.y + 35.0f,
                               "需要你的确认", TextRole::title,
                               ThemeColor::text);
            {
                std::string src_label;
                std::size_t total_q = 0;
                {
                    std::lock_guard lock(approval_mutex_);
                    total_q = approval_queue_.size();
                    if (approval_active_) src_label = approval_active_->source_label;
                }
                if (!src_label.empty()) {
                    std::string src_text = "来源：" + src_label;
                    if (total_q > 1) {
                        src_text += "（共 " + std::to_string(total_q) + " 条待批）";
                    }
                    (void)canvas.draw_text(dialog.x + 200.0f, dialog.y + 34.0f,
                                           src_text, TextRole::caption,
                                           ThemeColor::text_dim);
                }
            }
            libliui::ui::BadgeDesc ab;
            ab.label = "待确认";
            ab.tone = libliui::ui::BadgeTone::accent;
            if (const auto bs = libliui::ui::measure_badge(canvas, ab)) {
                (void)libliui::ui::draw_badge(
                    canvas,
                    {dialog.x + dialog.width - bs->width - 18.0f,
                     dialog.y + 20.0f, bs->width, bs->height},
                    ab);
            }
            // 副标题与标题文字列左对齐（x+44），快捷键用正文深色突出以便扫读（文案内容保持原句）。
            {
                float sub_x = dialog.x + 44.0f;
                const float sub_baseline = dialog.y + 57.0f;
                const auto draw_seg = [&](std::string_view s, ThemeColor col) {
                    if (s.empty()) return;
                    (void)canvas.draw_text(sub_x, sub_baseline, s, TextRole::caption, col);
                    const auto w = canvas.measure_text(s, TextRole::caption, col);
                    sub_x += w ? *w : static_cast<float>(s.size()) * 6.0f;
                };
                draw_seg("景请求执行以下系统操作   ", ThemeColor::text_dim);
                // 快捷键提示与实际键盘行为严格同源：输入框聚焦时快捷键挂起（Enter 发补充消息、Tab 选按钮），
                // 退出输入态后才激活 Enter/A/Esc 裸键审批，避免提示写着 Enter 允许实际却发了消息。
                const bool input_typing_now =
                    input_focused_ || search_focused_ ||
                    kimi_input_focused_ || host_input_focused_;
                if (input_typing_now) {
                    draw_seg("输入中 ", ThemeColor::text_dim);
                    draw_seg("Enter", ThemeColor::text);
                    draw_seg(" 发消息", ThemeColor::text_dim);
                    draw_seg("  ·  ", ThemeColor::faint);
                    draw_seg("Tab", ThemeColor::text);
                    draw_seg(" 选按钮", ThemeColor::text_dim);
                } else {
                    draw_seg("Enter", ThemeColor::text);
                    draw_seg(" 允许", ThemeColor::text_dim);
                    draw_seg("  ·  ", ThemeColor::faint);
                    draw_seg("A", ThemeColor::text);
                    draw_seg(" 本回合允许", ThemeColor::text_dim);
                    draw_seg("  ·  ", ThemeColor::faint);
                    draw_seg("Esc", ThemeColor::text);
                    draw_seg(" 拒绝", ThemeColor::text_dim);
                }
            }
            // 标题行右侧「待确认」Badge 旁：展开/收起与复制完整命令辅助按钮（矩形与点击同源）。
            {
                const bool narrow = dialog.width < 450.0f;
                libliui::ui::ButtonDesc eb;
                eb.label = approval_expanded_state()
                    ? "收起"
                    : (narrow ? "展开" : "展开全部");
                eb.kind = libliui::ui::ButtonKind::ghost;
                eb.height = approval_expand_rect().height;
                (void)draw_tracked_button(canvas, approval_expand_rect(), eb,
                                      "jing.approval.expand");
                libliui::ui::ButtonDesc cb;
                cb.label = narrow ? "复制" : "复制命令";
                cb.kind = libliui::ui::ButtonKind::ghost;
                cb.height = approval_copy_rect().height;
                (void)draw_tracked_button(canvas, approval_copy_rect(), cb,
                                      "jing.approval.copy");
            }
            const Rect cmd_box{dialog.x + 20.0f, dialog.y + 68.0f,
                           std::max(1.0f, dialog.width - 40.0f),
                           std::max(40.0f, dialog.height - 68.0f - 72.0f)};
            const auto code_bg_c = theme_
                ? jing_theme_custom_color(*theme_, "code_bg",
                      libliui::core::Color{0.94f, 0.96f, 0.97f, 1.0f})
                : libliui::core::Color{0.94f, 0.96f, 0.97f, 1.0f};
            (void)canvas.base().fill_rect(cmd_box, code_bg_c, 8.0f);
            (void)canvas.stroke(cmd_box, 8.0f, 1.0f, ThemeColor::line);
            const std::string command_preview =
                approval_command_display_preview(*approval_command_, cmd_box.height);
            DocumentBuilder command_builder;
            DocumentRun crun;
            crun.text = command_preview;
            crun.role = TextRole::caption;
            crun.color = ThemeColor::text;
            crun.mono = true;
            command_builder.add_owned_runs(
                std::vector<DocumentRun>{std::move(crun)}, 0.0f, 0.0f);
            std::vector<libliui::ui::DocumentBlock> command_blocks;
            const libliui::ui::DocumentDesc command_document =
                command_builder.make(command_blocks);
            (void)canvas.base().push_clip(
                {cmd_box.x + 4.0f, cmd_box.y + 4.0f, cmd_box.width - 8.0f,
                 cmd_box.height - 8.0f});
            (void)libliui::ui::draw_document(
                canvas,
                {cmd_box.x + 12.0f, cmd_box.y + 8.0f,
                 cmd_box.width - 24.0f, cmd_box.height - 16.0f},
                command_document);
            (void)canvas.base().pop_clip();
            (void)canvas.fill(
                Rect{dialog.x + 1.0f, dialog.y + dialog.height - 64.0f,
                     dialog.width - 2.0f, 1.0f},
                0.0f, ThemeColor::line);
            libliui::ui::ButtonDesc remember;
            const std::string rem_txt = fit_text_to_width(
                canvas, "本会话记住",
                std::max(20.0f, approval_remember_rect().width - 14.0f),
                TextRole::label);
            remember.label = rem_txt;
            remember.kind = libliui::ui::ButtonKind::secondary;
            remember.height = approval_remember_rect().height;
            (void)draw_tracked_button(
                canvas, approval_remember_rect(), remember,
                "jing.approval.remember");
            libliui::ui::ButtonDesc allow_turn;
            const std::string turn_txt = fit_text_to_width(
                canvas, "本回合全部允许",
                std::max(20.0f, approval_allow_turn_rect().width - 14.0f),
                TextRole::label);
            allow_turn.label = turn_txt;
            allow_turn.kind = libliui::ui::ButtonKind::secondary;
            allow_turn.height = approval_allow_turn_rect().height;
            (void)draw_tracked_button(
                canvas, approval_allow_turn_rect(), allow_turn,
                "jing.approval.allow_turn");
            libliui::ui::ButtonDesc deny;
            deny.label = "拒绝";
            deny.kind = libliui::ui::ButtonKind::secondary;
            deny.height = approval_deny_rect().height;
            (void)draw_tracked_button(
                canvas, approval_deny_rect(), deny, "jing.approval.deny");
            libliui::ui::ButtonDesc allow;
            allow.label = "允许执行";
            allow.kind = libliui::ui::ButtonKind::primary;
            allow.height = approval_allow_rect().height;
            (void)draw_tracked_button(
                canvas, approval_allow_rect(), allow, "jing.approval.allow");
        }
        if (pending_question_) {
            const jing::UserQuestion &question = *pending_question_;
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.38f}, 0.0f);
            const Rect dialog = question_panel_rect(question);
            (void)libliui_ui_canvas_draw_shadow(
                canvas.native_handle(),
                libliui_rect{dialog.x, dialog.y + 8.0f, dialog.width, dialog.height},
                14.0f, 28.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
            (void)libliui_ui_canvas_draw_shadow(
                canvas.native_handle(),
                libliui_rect{dialog.x, dialog.y + 2.0f, dialog.width, dialog.height},
                14.0f, 6.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
            (void)canvas.fill(dialog, 14.0f, jing_dialog_bg_token(*theme_));
            (void)canvas.stroke(dialog, 14.0f, 1.0f, ThemeColor::line);
            const std::string header_text = question.header.empty()
                ? "需要你的选择" : question.header;
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + 34.0f,
                fit_text_to_width(canvas, header_text, dialog.width - 48.0f, TextRole::title),
                TextRole::title, ThemeColor::text);
            DocumentBuilder question_builder;
            add_display_text(question_builder, question.question,
                             TextRole::body, ThemeColor::text_dim,
                             0.0f, false);
            std::vector<libliui::ui::DocumentBlock> question_blocks;
            const libliui::ui::DocumentDesc question_document =
                question_builder.make(question_blocks);
            (void)canvas.base().push_clip(
                Rect{dialog.x + 20.0f, dialog.y + 42.0f,
                     dialog.width - 40.0f, 64.0f});
            (void)libliui::ui::draw_document(
                canvas,
                Rect{dialog.x + 24.0f, dialog.y + 46.0f,
                     dialog.width - 48.0f, 60.0f},
                question_document);
            (void)canvas.base().pop_clip();

            bool has_desc = false;
            for (const auto &opt : question.options) {
                if (!opt.description.empty()) {
                    has_desc = true;
                    break;
                }
            }
            const std::size_t opt_scroll = clamp_question_opt_scroll(question);
            const std::size_t vis_n = question_visible_option_count(question);
            for (std::size_t slot = 0; slot < vis_n; ++slot) {
                const std::size_t index = opt_scroll + slot;
                const Rect row = question_option_rect(question, slot);
                const bool hovered = view_state_.pointer_inside &&
                    contains(row, view_state_.pointer_x, view_state_.pointer_y);
                const bool is_active = (question_focus_index_ == static_cast<int>(index));
                // Active row：青瓷浅底 + 青瓷描边 + 实心序号块 + 右侧 → 箭头（明示 Enter 落点，Claude Anatomy）。
                if (is_active) {
                    (void)canvas.base().fill_rect(
                        row, jing_theme_custom_color(
                            *theme_, "accent_soft",
                            libliui::core::Color{0.88f, 0.95f, 0.94f, 1.0f}), 8.0f);
                } else {
                    (void)canvas.fill(row, 8.0f,
                                      hovered ? ThemeColor::hover : jing_dialog_card_token(*theme_));
                }
                (void)canvas.stroke(row, 8.0f, 1.0f,
                                    is_active ? ThemeColor::accent
                                              : (hovered ? ThemeColor::border : jing_dialog_card_edge_token(*theme_)));
                const float num_box_h = 22.0f;
                const float num_box_y =
                    row.y + (row.height - num_box_h) * 0.5f;
                (void)canvas.fill(
                    Rect{row.x + 12.0f, num_box_y, num_box_h, num_box_h},
                    6.0f, is_active ? ThemeColor::accent : jing_dialog_bg_token(*theme_));
                const std::string num_str = std::to_string(index + 1);
                if (const auto nw = canvas.measure_text(
                        num_str, TextRole::caption, is_active ? ThemeColor::on_accent : ThemeColor::text_dim)) {
                    (void)canvas.draw_text(
                        row.x + 12.0f + (num_box_h - *nw) * 0.5f,
                        num_box_y + 15.5f, num_str,
                        TextRole::caption, is_active ? ThemeColor::on_accent : ThemeColor::text_dim);
                }
                if (is_active) {
                    if (const auto aw = canvas.measure_text("→", TextRole::label, ThemeColor::accent)) {
                        (void)canvas.draw_text(
                            row.x + row.width - 14.0f - *aw,
                            row.y + row.height * 0.5f + 4.5f, "→",
                            TextRole::label, ThemeColor::accent);
                    }
                }
                const float text_max_w = std::max(24.0f, row.width - 62.0f - (is_active ? 20.0f : 0.0f));
                const std::string option_label = fit_text_to_width(
                    canvas, question.options[index].label,
                    text_max_w, TextRole::label);
                const bool two_line =
                    has_desc && row.height >= 46.0f &&
                    !question.options[index].description.empty();
                const float title_baseline = two_line
                    ? (row.y + std::min(24.0f, row.height - 28.0f))
                    : (row.y + row.height * 0.5f + 4.5f);
                (void)canvas.draw_text(row.x + 46.0f, title_baseline,
                                       option_label, TextRole::label,
                                       ThemeColor::text);
                if (two_line) {
                    const float desc_baseline =
                        std::min(row.y + 45.0f, row.y + row.height - 10.0f);
                    const std::string desc_shown = fit_text_to_width(
                        canvas, question.options[index].description,
                        text_max_w, TextRole::caption);
                    (void)canvas.draw_text(
                        row.x + 46.0f, desc_baseline, desc_shown,
                        TextRole::caption, ThemeColor::text_dim);
                }
            }
            if (question.allow_free_text) {
                const Rect field = question_text_rect(question);
                std::string shown =
                    question_edit_ ?
                        std::string(question_edit_->text()) : std::string();
                const std::string_view preedit =
                    question_edit_ ? question_edit_->preedit()
                                   : std::string_view{};
                const std::size_t cursor =
                    question_edit_ ? question_edit_->cursor() : 0;
                if (!preedit.empty()) {
                    shown.insert(std::min(cursor, shown.size()), preedit);
                }
                libliui::ui::TextFieldDesc field_desc;
                field_desc.value = shown;
                field_desc.placeholder = "其他回答（可选）";
                field_desc.state = question_focus_index_ < 0
                    ? libliui::ui::TextFieldState::focused
                    : libliui::ui::TextFieldState::none;
                field_desc.height = field.height;
                (void)libliui::ui::draw_text_field(canvas, field, field_desc);
                if (question_focus_index_ < 0 && question_edit_) {
                    float field_pad = 14.0f;
                    if (theme_ != nullptr) {
                        if (const auto m = theme_->metric(
                                libliui::ui::ThemeMetric::field_pad_x)) {
                            field_pad = *m;
                        }
                    }
                    const std::size_t cb = std::min(cursor + preedit.size(), shown.size());
                    const auto tw = canvas.measure_text(
                        shown.substr(0, cb), TextRole::label, ThemeColor::text);
                    const float cx = std::min(
                        field.x + field_pad + (tw ? *tw : 0.0f),
                        field.x + field.width - 6.0f);
                    (void)canvas.fill(
                        Rect{cx, field.y + 9.0f, 2.0f, field.height - 18.0f},
                        1.0f, ThemeColor::accent);
                }
                const Rect submit_rect = question_submit_rect(question);
                libliui::ui::ButtonDesc submit;
                submit.label = "使用此回答";
                submit.kind = libliui::ui::ButtonKind::primary;
                submit.state =
                    !question_edit_ ||
                            trim_copy(question_edit_->text()).empty()
                        ? libliui::ui::ButtonState::disabled
                        : libliui::ui::ButtonState::none;
                submit.height = submit_rect.height;
                (void)draw_tracked_button(canvas, submit_rect, submit,
                                          "jing.question.submit");
            }
            // 底部按钮栏（52px 高独立底栏、1px 分隔线、32px 跳过按钮右对齐）
            (void)canvas.fill(
                Rect{dialog.x + 1.0f, dialog.y + dialog.height - 52.0f,
                     dialog.width - 2.0f, 1.0f},
                0.0f, ThemeColor::line);
            const Rect skip_rect = question_skip_rect(question);
            libliui::ui::ButtonDesc skip;
            skip.label = "跳过";
            skip.kind = libliui::ui::ButtonKind::secondary;
            skip.height = skip_rect.height;
            (void)draw_tracked_button(canvas, skip_rect, skip,
                                      "jing.question.skip");
            const std::string q_hint = (question.options.size() > vis_n)
                ? ("滚轮/↑↓ 翻看 · 第 " + std::to_string(opt_scroll + 1) + "–" +
                   std::to_string(opt_scroll + vis_n) + "/" +
                   std::to_string(question.options.size()) + " 项 · Enter 确认")
                : ((question.allow_free_text && question_focus_index_ < 0)
                       ? "输入后 Enter 提交 · ↑ 选择选项 · Esc 跳过"
                       : "↑↓ 选择 · 数字键直选 · Enter 确认 · Esc 跳过");
            const auto qhw = canvas.measure_text(
                q_hint, TextRole::caption, ThemeColor::text_dim);
            if (!qhw || *qhw < skip_rect.x - dialog.x - 40.0f) {
                (void)canvas.draw_text(
                    dialog.x + 24.0f, skip_rect.y + 21.0f,
                    q_hint, TextRole::caption, ThemeColor::text_dim);
            }
        }
        if (jobs_panel_open_ && !pending_question_ && !approval_command_) {
            draw_jobs_dialog_panel(canvas);
        }
        if (archive_panel_open_ && !pending_question_ && !approval_command_ &&
            !account_panel_open_) {
            draw_archive_dialog_panel(canvas);
        }
        if (operations_panel_open_ && !pending_question_ && !approval_command_ &&
            !account_panel_open_) {
            draw_operations_dialog_panel(canvas);
        }
        if (memory_panel_open_ && !pending_question_ && !approval_command_ &&
            !account_panel_open_) {
            draw_memory_dialog_panel(canvas);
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
        // 二次确认框必须绘制在所有业务弹层（设置/归档/记忆/任务中心等）之上、Toast/Tooltip 之下，
        // 与 handle_pointer 最前端拦截、World 顶层节点的模态层级保持一致。
        draw_active_confirm_dialog(canvas);
        view_state_.last_frame_doc_rebuilds =
            static_cast<int>(conversation_view_cache_.doc_rebuild_this_frame);
        draw_toast_overlay(canvas);
        draw_tooltip_overlay(canvas);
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

void App::configure_remote_session(std::string host, std::shared_ptr<RemoteSessionLink> link, 
                                  bool local_daemon) {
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
        // remote_hosts 与 remote_connections_enabled 是本机客户端配置（不是远端 server 的配置！）。
        // 用 SQLITE_OPEN_READONLY + query_only 纯只读本地 app_settings：不触发写者 flock、绝不写库。
        const auto read_local_ro = [](const char *key) -> std::optional<std::string> {
            const std::string dbp = session_root() + "/jing.sqlite3";
            if (!std::filesystem::exists(dbp)) return std::nullopt;
            sqlite3 *db = nullptr;
            if (sqlite3_open_v2(dbp.c_str(), &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) {
                if (db) sqlite3_close(db);
                return std::nullopt;
            }
            (void)sqlite3_exec(db, "PRAGMA query_only=ON;", nullptr, nullptr, nullptr);
            sqlite3_stmt *st = nullptr;
            std::optional<std::string> out;
            if (sqlite3_prepare_v2(db, "SELECT value FROM app_settings WHERE key = ?", -1, &st, nullptr) == SQLITE_OK) {
                sqlite3_bind_text(st, 1, key, -1, SQLITE_TRANSIENT);
                if (sqlite3_step(st) == SQLITE_ROW) {
                    const unsigned char *t = sqlite3_column_text(st, 0);
                    if (t != nullptr) out = std::string(reinterpret_cast<const char *>(t));
                }
            }
            if (st) sqlite3_finalize(st);
            sqlite3_close(db);
            return out;
        };
        remote_hosts_cache_ = parse_remote_hosts(read_local_ro("remote_hosts").value_or(""));
        remote_enabled_cache_ = read_local_ro("remote_connections_enabled").value_or("") == "1";
    }

void App::enqueue_remote_event(nlohmann::json value) {
        {
            std::lock_guard lock(remote_events_mutex_);
            remote_events_.push_back(std::move(value));
        }
        wake_ui();
    }

void App::send_remote_command(const nlohmann::json &command) {
        if (remote_link_closed_) {
            status = "远端会话连接已断开";
            push_toast("远端会话连接已断开", "cloud-off", true);
            request_frame();
            return;
        }
        if (remote_link_ && !remote_link_->send(command)) {
            remote_link_closed_ = true;
            status = "远端会话连接已断开";
            push_toast("远端会话连接已断开", "cloud-off", true);
            request_frame();
        }
    }

bool App::apply_remote_session_switch(const std::string &next_current) {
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

long long App::request_remote_artifact(const std::string &artifact_id, std::uint64_t max_bytes) {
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

bool App::mirror_remote_entries(const std::string &session_id) {
        if (!remote_link_ || remote_link_closed_ || !session_store ||
            session_id.empty()) {
            return false;
        }
        const std::string current = session_store->current_id();
        std::uint64_t after_seq = 0;
        int page_guard = 0;
        for (;;) {
            if (++page_guard > 64) {
                return false; // R11 AG-07：多页拉取硬上限防无限循环
            }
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

std::uint64_t App::append_entry(Entry::Channel channel, Entry::Kind kind, std::string title, std::string text) {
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

void App::record_operation_start(const jing::AgentEvent &event, std::uint64_t entry_seq) {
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
        const std::string op_sid = !event.session_id.empty()
                                       ? event.session_id
                                       : (agent ? agent->current_session_id()
                                                : std::string{});
        if (op_sid.empty()) {
            return;
        }
        (void)session_store->begin_operation_for(
            op_sid, event.call_id, event.title,
            operation_command_from_arguments(event.text), event.text,
            workspace, cwd_error ? std::string{} : cwd.string(),
            entry_seq,
            agent ? agent->exec_host() : jing::ExecHostInfo{});
    }

void App::record_operation_end(const jing::AgentEvent &event, std::uint64_t result_seq) {
        if (!session_store || event.call_id.empty() ||
            result_seq == 0) {
            return;
        }
        const std::string op_sid = !event.session_id.empty()
                                       ? event.session_id
                                       : (agent ? agent->current_session_id()
                                                : std::string{});
        if (op_sid.empty()) {
            return;
        }
        (void)session_store->finish_operation_for(
            op_sid, event.call_id, result_seq,
            operation_pid_from_text(event.text));
    }

std::string App::turn_process_title() const {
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

bool App::live_refresh_due_now() const {
        const std::size_t bytes =
            turn_process_log_.size() + live_assistant_.size();
        const auto now = std::chrono::steady_clock::now();
        return live_refresh_bytes_ == 0 || bytes < live_refresh_bytes_ ||
               bytes >= live_refresh_bytes_ + live_refresh_growth_bytes ||
               !live_refresh_ready_ ||
               now - live_refresh_at_ >=
                   std::chrono::milliseconds(live_refresh_interval_ms);
    }

void App::refresh_live_conversation_entries() {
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

void App::clear_live_stream_state() {
        live_assistant_.clear();
        live_conversation_entries_.clear();
        ++live_assistant_generation_;
        ++live_entries_generation_;
        live_refresh_ready_ = false;
        live_refresh_bytes_ = 0;
    }

void App::flush_turn_process() {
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

void App::persist_agent_history() {
        if (worker_state_ &&
            worker_state_->history_persisted.load(std::memory_order_acquire)) {
            return;
        }
        const std::string sid = agent ? agent->current_session_id() : std::string{};
        if (session_store && agent && !sid.empty()) {
            if (session_store->save_agent_history_for(sid, agent->history()) &&
                session_store->last_history_save_forked()) {
                (void)agent->set_history(session_store->stored_history_for(sid));
            }
        } else if (agent && sid.empty()) {
            libliui::log::warn_mod("jing.store",
                                   "persist_agent_history skipped: empty agent session_id");
        }
    }

void App::clear_published_messages() {
        clear_text_selection();
        if (world_ != nullptr && !published_message_ids_.empty()) {
            std::vector<const char *> ptrs;
            ptrs.reserve(published_message_ids_.size());
            for (const std::string &id : published_message_ids_) {
                ptrs.push_back(id.c_str());
            }
            (void)libliui_agency_world_remove_nodes_batch(
                world_, ptrs.data(), static_cast<std::uint32_t>(ptrs.size()));
        }
        published_message_ids_.clear();
        published_entry_count_ = 0;
        world_dirty_ = true;
    }

void LIBLIUI_CALL App::tick_task(void *userdata) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || app->host_ == nullptr ||
            app->shutting_down_.load()) {
            return;
        }
        (void)libliui_agency_host_tick(app->host_);
        app->poll_agency_hello_authorizations();
    }

bool App::has_unsettled_scroll_target() const {
        return std::abs(conversation_scroll_target_ - conversation_scroll_) > 0.35f ||
               std::abs(system_scroll_target_ - system_scroll_) > 0.35f ||
               std::abs(sidebar_scroll_target_ - sidebar_scroll_) > 0.35f ||
               std::abs(trajectory_scroll_target_ - trajectory_scroll_) > 0.35f;
    }

void App::sync_world_clock_timer() {
        if (host_ == nullptr || world_ == nullptr || application == nullptr) {
            if (world_clock_timer_running_) {
                (void)world_clock_timer_.cancel();
                world_clock_timer_running_ = false;
            }
            return;
        }
        // Pause => zero periodic wakeups; Resume => smooth 50ms advance based on steady_clock deltas.
        const bool paused = libliui_agency_world_is_paused(world_) != 0;
        if (paused) {
            if (world_clock_timer_running_) {
                (void)world_clock_timer_.cancel();
                world_clock_timer_running_ = false;
            }
            return;
        }
        if (!world_clock_timer_running_) {
            auto t = application->add_timer(
                std::chrono::milliseconds(50), std::chrono::milliseconds(50),
                [this] {
                    if (shutting_down_.load() || host_ == nullptr ||
                        world_ == nullptr) {
                        return;
                    }
                    if (libliui_agency_world_is_paused(world_)) {
                        (void)world_clock_timer_.cancel();
                        world_clock_timer_running_ = false;
                        return;
                    }
                    const double t_before =
                        libliui_agency_world_time(world_);
                    (void)libliui_agency_host_tick(host_);
                    poll_agency_hello_authorizations();
                    const double t_after =
                        libliui_agency_world_time(world_);
                    if (t_after > t_before &&
                        has_unsettled_scroll_target() &&
                        !scroll_animation_active_.load()) {
                        start_scroll_animation();
                        scroll_animation_last_seconds_ = t_before / 1000.0;
                    }
                    if (libliui_agency_world_is_paused(world_)) {
                        (void)world_clock_timer_.cancel();
                        world_clock_timer_running_ = false;
                    }
                });
            if (t.has_value()) {
                world_clock_timer_ = std::move(*t);
                world_clock_timer_running_ = true;
            }
        }
    }

void App::wake_ui() {
        if (application == nullptr || shutting_down_.load()) {
            return;
        }
        if (!wake_drain_posted_.exchange(true, std::memory_order_acq_rel)) {
            if (!(application->post(&App::drain_task, this)).has_value()) {
                wake_drain_posted_.store(false, std::memory_order_release);
            }
        }
    }

void App::drain_events() {
        ensure_view_slot_binding();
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
                    const std::string r_frame_sid =
                        json_string_field(value, "session_id");
                    request->session_id = r_frame_sid.empty() ? current : r_frame_sid;
                    request->source_label = request->session_id;
                    request->request_id = json_string_field(value, "request_id");
                    if (request->request_id.empty()) request->request_id = next_gui_modal_id();
                    request->from_remote = true;
                    request->command = remote_command;
                    {
                        std::lock_guard lock(approval_mutex_);
                        bool dup = false;
                        for (const auto &p : approval_queue_) {
                            if (p && !p->decided && p->request_id == request->request_id) {
                                dup = true;
                                break;
                            }
                        }
                        if (!dup) {
                            approval_queue_.push_back(request);
                        }
                    }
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
                    const std::string q_frame_sid =
                        json_string_field(value, "session_id");
                    request->session_id = q_frame_sid.empty() ? current : q_frame_sid;
                    request->request_id = json_string_field(value, "request_id");
                    if (request->request_id.empty()) request->request_id = next_gui_modal_id();
                    request->from_remote = true;
                    request->question = question;
                    {
                        std::lock_guard lock(question_mutex_);
                        bool dup = false;
                        for (const auto &p : question_queue_) {
                            if (p && !p->answered && p->request_id == request->request_id) {
                                dup = true;
                                break;
                            }
                        }
                        if (!dup) question_queue_.push_back(request);
                    }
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
                    push_toast("远端会话连接已断开", "cloud-off", true);
                    append_entry(
                        Entry::Channel::conversation,
                        Entry::Kind::error, "连接已断开",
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
                                view_state_.card_expanded_map[entry_id] = true;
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
                const std::string frame_sid = json_string_field(value, "session_id");
                queued.session_id = frame_sid.empty() ? current : frame_sid;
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
                      jing::AgentEventKind::assistant_delta &&
                  queued.agent.kind !=
                      jing::AgentEventKind::tool_call_delta))) {
                delta_only_batch = false;
            }
            if (!queued.session_id.empty() && session_store &&
                queued.session_id != session_store->current_id()) {
                // M2/M4: background approval/question stay queued, badge shown on sidebar, never auto-rejected.
                if (queued.kind == QueuedEvent::Kind::approval ||
                    queued.kind == QueuedEvent::Kind::question) {
                    request_frame();
                    world_dirty_ = true;
                    continue;
                }
                if (queued.kind == QueuedEvent::Kind::agent) {
                    handle_background_event(queued.session_id, queued.agent);
                }
                request_frame();
                continue;
            }
            if (queued.kind == QueuedEvent::Kind::approval) {
                bool changed = false;
                bool still_pending = false;
                {
                    std::lock_guard lock(approval_mutex_);
                    changed = sync_approval_queue_display_locked();
                    still_pending = approval_active_ != nullptr &&
                                    !approval_active_->decided;
                }
                if (!still_pending) {
                    continue;
                }
                if (changed) {
                    set_approval_expanded(false);
                    if (search_focused_) {
                        set_search_focus(false);
                    }
                    status = "等待你的确认";
                    set_input_focus(false);
                    if (window_unattended() && approval_command_) {
                        notify_desktop(
                            "景等待你的确认",
                            "需要批准的命令：" + *approval_command_, 2);
                    }
                }
                request_frame();
                continue;
            }
            if (queued.kind == QueuedEvent::Kind::question) {
                bool changed = false;
                bool active_q = false;
                {
                    std::lock_guard lock(question_mutex_);
                    changed = sync_question_queue_display_locked();
                    active_q = question_displayed_ != nullptr &&
                               !question_displayed_->answered;
                }
                if (active_q) {
                    if (changed) {
                        if (search_focused_) {
                            set_search_focus(false);
                        }
                        model_menu_open_ = false;
                        permission_menu_open_ = false;
                        session_context_menu_open_ = false;
                        account_panel_open_ = false;
                        host_input_focused_ = false;
                        if (pending_question_ && pending_question_->allow_free_text) {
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
                    }
                    request_frame();
                }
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
                            {
                                // NT-05：摘要/merge 增量计入回合累计口径（不加 turn_requests_，不改 context_tokens_）。
                                const auto read_nn = [&](const char *k) -> std::int64_t {
                                    if (usage.contains(k) && usage[k].is_number_integer()) {
                                        return std::max<std::int64_t>(
                                            0, usage[k].get<std::int64_t>());
                                    }
                                    return 0;
                                };
                                const std::int64_t sp = read_nn("summary_prompt_tokens");
                                const std::int64_t sc = read_nn("summary_completion_tokens");
                                const std::int64_t sh = read_nn("summary_cached_tokens");
                                if (sp > 0 || sc > 0) {
                                    turn_prompt_tokens_ += sp;
                                    turn_completion_tokens_ += sc;
                                    if (sh > 0) {
                                        turn_cache_reported_ = true;
                                        turn_cached_tokens_ += sh;
                                    }
                                    turn_cache_miss_reported_ = true;
                                    turn_cache_miss_tokens_ += sp > sh ? (sp - sh) : 0;
                                }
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
                                    (void)session_store->run_write_batch([&]() -> bool {
                                        (void)session_store->set_prompt_tokens(
                                            static_cast<std::uint64_t>(prompt));
                                        if (agent) {
                                            (void)session_store->set_context_window_cursor(
                                                agent->context_prefix_start(),
                                                agent->context_bytes_per_token());
                                        }
                                        return true;
                                    });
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
                        (void)session_store->run_write_batch([&]() -> bool {
                            (void)session_store->set_prompt_tokens(0);
                            (void)session_store->set_context_window_cursor(
                                0, agent ? agent->context_bytes_per_token() : 0.0);
                            return true;
                        });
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
                    if (BackgroundTurn *vs = view_slot(); vs) {
                        append_live_text(vs->live_text, event.text, 32000);
                    }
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
                                 Entry::Kind::error,
                                 error_event_title(event.title, event.text),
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
                    // CC-04（R3）：仅记录回合业务事件到达，busy_/持久化/退回排队消息
                    // 统一在 drain 尾部确认 worker_state_->finished 并 join 后执行。
                    turn_finish_pending_ = true;
                    break;
                    break;
                }
            }
        }
        // M4: collect finished fixed slots; view slot runs foreground finish,
        // non-view slots only update their own state/badge (never touch live_assistant_).
        std::vector<std::string> finished_sids;
        for (const auto &slot : background_turns_) {
            if (slot && slot->running && slot->worker.joinable() &&
                slot->state && slot->state->finished.load()) {
                finished_sids.push_back(slot->session_id);
            }
        }
        for (const std::string &fsid : finished_sids) {
            BackgroundTurn *slot = slot_for(fsid);
            if (!slot || !slot->worker.joinable()) {
                continue;
            }
            const bool is_view_slot =
                session_store && fsid == session_store->current_id() &&
                bound_slot_sid_ == fsid;
            if (is_view_slot) {
                slot->worker.join();
                slot->running = false;
                slot->live_text.clear();
                slot->compaction_only = false;
                slot->activity = "空闲";
                worker_state_.reset();
                slot->state.reset();
                turn_finish_pending_ = false;
                finish_foreground_turn_after_join();
            } else {
                finish_background_turn(fsid);
            }
        }
        if (!busy_ && !view_worker_joinable() && !shutting_down() && agent) {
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

void App::request_frame() {
        world_dirty_ = true;
        schedule_agency_world_sync();
        if (window != nullptr) {
            (void)window->request_frame();
        }
    }

void App::begin_turn_timing() {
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

void App::append_turn_stats() {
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
            // 与 DSH TokenUsage 互斥口径对齐：prompt_tokens 本身包含缓存命中，
            // 未命中净输入须从总 prompt 中扣除（优先用精确 miss 累加，缺失时用 total - cached 回退），
            // 避免把「含命中的总输入」与「缓存命中」并列重复计数误导用户。
            std::int64_t cache_denom = turn_prompt_tokens_;
            std::int64_t uncached_tokens = turn_prompt_tokens_;
            if (turn_cache_miss_reported_) {
                cache_denom =
                    std::max<std::int64_t>(0, turn_cached_tokens_) +
                    std::max<std::int64_t>(0, turn_cache_miss_tokens_);
                uncached_tokens = std::min<std::int64_t>(
                    turn_prompt_tokens_,
                    std::max<std::int64_t>(0, turn_cache_miss_tokens_));
            } else if (turn_cache_reported_) {
                uncached_tokens = std::max<std::int64_t>(
                    0, turn_prompt_tokens_ -
                           std::max<std::int64_t>(0, turn_cached_tokens_));
            }
            stats += " · 未命中输入 " +
                     format_token_count(static_cast<std::uint64_t>(
                         std::max<std::int64_t>(0, uncached_tokens)));
            if (turn_cache_reported_) {
                // 百分比保留 1 位小数（四舍五入到千分位），避免 0.8% 被整数除法抹成 0%。
                const std::int64_t permille =
                    cache_denom > 0
                        ? std::clamp<std::int64_t>(
                              (std::max<std::int64_t>(0, turn_cached_tokens_) * 1000 +
                               cache_denom / 2) / cache_denom,
                              0, 1000)
                        : 0;
                stats += " · 缓存命中 " +
                         format_token_count(static_cast<std::uint64_t>(
                             std::max<std::int64_t>(
                                 0, turn_cached_tokens_))) +
                         " (" + std::to_string(permille / 10) + "." +
                         std::to_string(permille % 10) + "%)";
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

App::DecodedImage *App::decoded_image_for(const ImageThumbInfo &info) {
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

void App::draw_entry_image_overlay(void *userdata, libliui::ui::Canvas &canvas, const Rect &entry_rect, const EntryViewCache::CachedDocument &document, float caption_line_height) {
        auto *app = static_cast<App *>(userdata);
        (void)caption_line_height;
        if (app == nullptr || !document.image_thumb) {
            return;
        }
        const ImageThumbInfo &info = *document.image_thumb;

        // 与 append_image_thumb 末尾 spacer 完全同参构造单块描述并实测其精确总高，
        // 由文档总高反推 spacer 顶部位置（不依赖估算行高或 QUOTE 块偏移）。
        DocumentBuilder sb;
        DocumentRun spacer;
        spacer.text = " ";
        spacer.role = TextRole::caption;
        spacer.color = ThemeColor::faint;
        sb.add_owned_runs(std::vector<DocumentRun>{std::move(spacer)},
                          kImageThumbFrameH, kImageThumbAfter,
                          kImageThumbIndent);
        std::vector<libliui::ui::DocumentBlock> blocks;
        const auto spacer_desc = sb.make(blocks);
        float spacer_total_h = kImageThumbFrameH + kImageThumbAfter + 16.0f;
        if (const auto measured = libliui::ui::measure_document(
                canvas, spacer_desc, std::max(40.0f, entry_rect.width))) {
            spacer_total_h = measured->height;
        }

        const float max_w =
            std::max(48.0f, entry_rect.width - kImageThumbIndent - 16.0f);
        float draw_width = 0.0f;
        float draw_height = 0.0f;
        image_thumb_fit_size(
            static_cast<float>(info.width), static_cast<float>(info.height),
            max_w, kImageThumbFrameH - 4.0f, draw_width, draw_height);
        const float spacer_top = entry_rect.y + entry_rect.height - spacer_total_h;
        const Rect rect{
            entry_rect.x + kImageThumbIndent,
            spacer_top + (kImageThumbFrameH - draw_height) * 0.5f,
            draw_width, draw_height};

        libliui::core::Canvas &base = canvas.base();
        const DecodedImage *image = app->decoded_image_for(info);
        libliui::core::Texture *texture =
            (image != nullptr && image->width > 0 && image->height > 0)
                ? app->texture_for(base, info, *image)
                : nullptr;
        (void)canvas.fill(rect, 8.0f, ThemeColor::fill);
        (void)canvas.stroke(rect, 8.0f, 1.0f, ThemeColor::line);
        if (texture != nullptr) {
            const auto drawn = base.draw_texture(
                rect, *texture,
                libliui::core::Color{1.0f, 1.0f, 1.0f, 1.0f}, 8.0f,
                0.0f);
            if (!drawn) {
                app->image_texture_cache_.erase(info.artifact_id);
            }
        } else {
            // 图片尚未解码完成（如远端异步拉取中）时显示居中 image 占位图标。
            (void)canvas.draw_icon(
                "image",
                {rect.x + (rect.width - 20.0f) * 0.5f,
                 rect.y + (rect.height - 20.0f) * 0.5f, 20.0f, 20.0f},
                ThemeColor::text_dim);
        }
    }

} // namespace jing::app
