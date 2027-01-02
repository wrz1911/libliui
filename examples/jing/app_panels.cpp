#include "app_window.hpp"
#include <algorithm>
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
#include <libliui/ui/markdown_edit.hpp>

namespace jing::app {

void App::apply_session_settings() {
        // Every session switch/fork/archive path ends here; keep the
        // foreground Agent's event tag on the visible session so its events
        // are not mistaken for a background session's.
        if (agent_tag && session_store) {
            agent_tag->id = session_store->current_id();
        }
        if (!agent || !session_store) {
            return;
        }
        agent->set_session_id(session_store->current_id());
        agent->set_session_inbox(gui_inbox_registry_.inbox_for(
            session_store->current_id(), 256));
        agent->reload_timers(session_store->current_id());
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
        agent->restore_context_window_cursor(
            session_store->context_prefix_start_setting(),
            session_store->context_bytes_per_token_setting());
    }

std::string App::host_input_text() const {
        if (!host_edit_) {
            return {};
        }
        return std::string(host_edit_->text());
    }

bool App::open_host_window(const std::string &name) {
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

bool App::archive_conversation(std::string_view id, bool archived) {
        if (busy_ || !session_store || !agent) {
            status = busy_ ? "当前任务运行中，完成后再归档"
                           : "会话存储不可用";
            request_frame();
            return false;
        }
        if (id.empty()) {
            return false;
        }
        if (BackgroundTurn *vs = view_slot();
            vs && vs->worker.joinable()) {
            if (vs->agent) vs->agent->request_abort();
            vs->worker.join();
            vs->running = false;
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

void LIBLIUI_CALL App::desktop_state_callback(void *userdata, uint32_t state, uint32_t granted) {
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

std::string App::desktop_control_state_text() const {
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

bool App::desktop_control_opening() const {
        return desktop_session_ != nullptr &&
               libliui_desktop_session_get_state(desktop_session_) ==
                   LIBLIUI_DESKTOP_SESSION_OPENING;
    }

bool App::desktop_control_ready() const {
        return desktop_session_ != nullptr &&
               libliui_desktop_session_get_state(desktop_session_) ==
                   LIBLIUI_DESKTOP_SESSION_READY;
    }

std::uint32_t App::desktop_data_plane_capabilities() const {
        std::lock_guard<std::recursive_mutex> lock(
            desktop_session_mutex_);
        if (desktop_session_ == nullptr) {
            return 0u;
        }
        return libliui_desktop_session_data_plane_capabilities(
            desktop_session_);
    }

std::string App::desktop_control_description() const {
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

void App::sync_desktop_control_state() {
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

void App::stop_desktop_control(bool update_status) {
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

void App::start_desktop_control() {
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

void App::toggle_desktop_control() {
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

void LIBLIUI_CALL App::tray_activate_callback(void *userdata) {
        auto *app = static_cast<App *>(userdata);
        if (app != nullptr && !app->shutting_down_.load()) {
            app->tray_restore_requested_.store(true);
            app->wake_ui();
        }
    }

void LIBLIUI_CALL App::tray_menu_callback(void *userdata, std::uint32_t item_id) {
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

void App::update_tray_menu() {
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

void App::update_tray_icon() {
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

void App::initialize_tray() {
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

bool App::desktop_notify_enabled() const {
        const char *setting = std::getenv("JING_DESKTOP_NOTIFY");
        if (setting == nullptr) {
            return true;
        }
        const std::string_view value(setting);
        return !(value == "0" || value == "off" || value == "false" ||
                 value == "no");
    }

void App::notify_tray_background_once() {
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

void App::hide_window_to_tray(bool by_agent,  bool notify) {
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

void App::restore_window_from_tray() {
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

std::string App::desktop_capabilities_report_json() const {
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

std::string App::desktop_control_status_json() const {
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

std::string App::agent_desktop_windows() {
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

std::string App::agent_desktop_activate_window(std::string_view arguments) {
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

std::string App::agent_desktop_observe(std::string_view arguments) {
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

std::string App::agent_desktop_input(std::string_view arguments) {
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

void App::start_account_login() {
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

void App::start_account_logout() {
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

bool App::set_git_backup_path(const std::string &path) {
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

std::string App::state_backup_path() const {
        if (!session_store) {
            return {};
        }
        return session_store->app_setting("state_backup_path")
            .value_or(std::string{});
    }

bool App::set_state_backup_path(const std::string &path) {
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

void App::start_state_backup() {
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
                                                  destination,
                                                  session_store.get());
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

void App::apply_state_backup_outcome(const StateBackupOutcome &outcome) {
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
        push_toast("状态备份完成", "check", false);
        request_frame();
    }

bool App::git_backup_enabled() const {
        return session_store &&
               session_store->app_setting("git_backup_enabled")
                       .value_or("0") == "1";
    }

bool App::btrfs_snapshot_enabled() const {
        return session_store &&
               session_store
                       ->app_setting("btrfs_snapshot_enabled")
                       .value_or("0") == "1";
    }

void App::toggle_btrfs_snapshot_enabled() {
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

bool App::git_history_retention_enabled() const {
        return session_store &&
               session_store
                       ->app_setting(
                           "git_history_retention_enabled")
                       .value_or(std::string("1")) != "0";
    }

void App::toggle_git_history_retention() {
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

std::string App::backup_source_path() const {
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

void App::toggle_git_backup_enabled() {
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

void App::start_git_backup(bool announce, 
                          bool automatic) {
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

void App::apply_git_backup_outcome(const GitBackupOutcome &outcome) {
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
        push_toast("Git 备份完成", "check", false);
        request_frame();
    }

std::filesystem::path App::snapshot_root_path() const {
        if (!session_store) {
            return {};
        }
        return session_store->root() / "snapshots";
    }

std::vector<std::string> App::snapshot_names() const {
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

void App::link_turn_backup(std::uint64_t backup_id, std::string_view session_id, std::uint64_t turn_anchor_seq, 
                          std::uint64_t turn_start_seq) {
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

bool App::snapshot_retention_enabled() const {
        if (!session_store) {
            return false;
        }
        return session_store
                   ->app_setting("btrfs_retention_enabled")
                   .value_or(std::string("1")) != "0";
    }

std::vector<std::string>
    App::snapshot_prune_candidates() const {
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

bool App::helper_supports_snapshot_prune(const std::string &helper) const {
        auto result = jing::run_process({helper, "--help"});
        return result && result->exit_code == 0 &&
               result->output.find("snapshot-prune") !=
                   std::string::npos;
    }

bool App::backup_space_available(const std::filesystem::path &path, std::string &message) const {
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

std::size_t App::auto_snapshot_count() const {
        std::size_t count = 0;
        for (const std::string &name : snapshot_names()) {
            if (name.starts_with("jing-auto-")) {
                ++count;
            }
        }
        return count;
    }

std::size_t App::auto_snapshot_cap() const {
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

std::time_t App::latest_auto_snapshot_time() const {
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

std::time_t App::auto_snapshot_min_interval() const {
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

void App::start_snapshot_operation(SnapshotOperation operation, 
                                  std::string snapshot_name, 
                                  bool automatic) {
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

void App::apply_snapshot_outcome(const SnapshotOutcome &outcome) {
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

std::vector<jing::BackupInfo> App::recovery_backups() const {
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

void App::start_recovery_compare(const jing::BackupInfo &backup) {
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

void App::push_toast(std::string text, std::string icon, bool error) {
        if (text.empty()) {
            return;
        }
        auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        JingUiViewState::ToastItem item;
        item.text = std::move(text);
        item.icon = std::move(icon);
        item.error = error;
        item.born_ms = now_ms;
        view_state_.toasts.push_back(std::move(item));
        while (view_state_.toasts.size() > 3) {
            view_state_.toasts.erase(view_state_.toasts.begin());
        }
        request_frame();
    }

void App::draw_toast_overlay(libliui::ui::Canvas &canvas) {
        if (view_state_.toasts.empty()) {
            return;
        }
        auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const std::size_t before = view_state_.toasts.size();
        view_state_.toasts.erase(
            std::remove_if(view_state_.toasts.begin(), view_state_.toasts.end(),
                           [&](const JingUiViewState::ToastItem &t) {
                               return now_ms - t.born_ms > 3600;
                           }),
            view_state_.toasts.end());
        if (view_state_.toasts.size() != before || !view_state_.toasts.empty()) {
            request_frame();
        }
        const Rect conv = conversation_rect();
        // Toast 停靠在中栏对话流底部居中（输入框上方）：贴近用户在中栏的操作视线焦点，且彻底避开
        // 原先固定右下角会压住 Composer「发送」按钮（右栏折叠或窗口较窄时）或缩在右栏角落远离操作点的问题。
        // 吸底审批卡打开时自动抬到审批卡顶上方 10px（绝不遮审批按钮栏）；堆叠封顶不越过顶栏或 Goal 条。
        float bottom = conv.y + conv.height - 10.0f;
        if (approval_command_) {
            bottom = std::min(bottom, approval_panel_rect().y - 10.0f);
        }
        float top_limit = conv.y + 8.0f;
        if (goal_) {
            const Rect gr = goal_strip_rect();
            top_limit = std::max(top_limit, gr.y + gr.height + 8.0f);
        }
        // Draw newest at the bottom, stacking upwards
        for (auto it = view_state_.toasts.rbegin();
             it != view_state_.toasts.rend(); ++it) {
            // 长文本先按像素宽度做省略号截断（缓冲活到本次 measure/draw 之后），避免超框被硬裁半字。
            const float max_toast_w = std::min(
                std::min(360.0f, window_width * 0.40f),
                std::max(80.0f, conv.width - 16.0f));
            std::string toast_text_buf = fit_text_to_width(
                canvas, it->text, std::max(60.0f, max_toast_w - 56.0f),
                TextRole::label);
            libliui::ui::ToastDesc td;
            td.text = toast_text_buf;
            td.icon = it->icon;
            td.error = it->error;
            const auto sz = libliui::ui::measure_toast(canvas, td);
            if (!sz) {
                continue;
            }
            const float tw = std::min(sz->width, max_toast_w);
            const float th = sz->height;
            const float tx = conv.x + (conv.width - tw) * 0.5f;
            const float ty = bottom - th;
            (void)libliui::ui::draw_toast(
                canvas, Rect{tx, ty, tw, th}, td);
            bottom = ty - 8.0f;
            if (bottom < top_limit) {
                break;
            }
        }
    }

void App::draw_tooltip_overlay(libliui::ui::Canvas &canvas) {
        if (!view_state_.pointer_inside || active_confirm_kind() != "" ||
            model_menu_open_ || permission_menu_open_ ||
            session_context_menu_open_ || pending_question_ ||
            approval_command_ || account_panel_open_ ||
            jobs_panel_open_ || archive_panel_open_ ||
            memory_panel_open_ || operations_panel_open_ ||
            text_context_menu_target_ != TextContextMenuTarget::none) {
            if (!view_state_.tooltip_hover_key.empty()) {
                view_state_.tooltip_hover_key.clear();
            }
            return;
        }
        const std::string *best_tip = nullptr;
        std::string best_key;
        Rect target_rect{};
        for (const auto &entry : tooltip_targets_frame_) {
            if (contains(std::get<0>(entry), view_state_.pointer_x,
                         view_state_.pointer_y)) {
                best_key = std::get<1>(entry);
                best_tip = &std::get<2>(entry);
                target_rect = std::get<0>(entry);
                break;
            }
        }
        auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (!best_tip || best_tip->empty()) {
            if (!view_state_.tooltip_hover_key.empty()) {
                view_state_.tooltip_hover_key.clear();
                request_frame();
            }
            return;
        }
        if (view_state_.tooltip_hover_key != best_key) {
            view_state_.tooltip_hover_key = best_key;
            view_state_.tooltip_hover_since_ms = now_ms;
            request_frame();
            return;
        }
        if (now_ms - view_state_.tooltip_hover_since_ms < 450) {
            request_frame(); // schedule redraw so tooltip pops at 450ms
            return;
        }
        libliui::ui::TooltipDesc td;
        td.text = *best_tip;
        const auto sz = libliui::ui::measure_tooltip(canvas, td);
        if (!sz) {
            return;
        }
        float tx = target_rect.x + (target_rect.width - sz->width) * 0.5f;
        tx = std::clamp(tx, 8.0f, std::max(8.0f, window_width - sz->width - 8.0f));
        float ty = target_rect.y + target_rect.height + 6.0f;
        if (ty + sz->height > window_height - 8.0f) {
            ty = target_rect.y - sz->height - 6.0f;
        }
        (void)libliui::ui::draw_tooltip(canvas, Rect{tx, ty, sz->width, sz->height}, td);
    }

void App::start_recovery_restore(bool all) {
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

void App::start_recovery_export(const std::string &directory) {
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

void App::apply_recovery_outcome(const RecoveryOutcome &outcome) {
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
                push_toast("离线恢复包已导出", "download", false);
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

void App::select_model_settings(std::string model, std::string effort,
                                   std::string actor) {
        if (busy_) {
            if (is_kimi_model(model) && effort == "none") effort = "low";
            view_state_.pending_next_model = model;
            view_state_.pending_next_effort = effort;
            model_menu_open_ = false;
            status = "已选择模型，下一回合生效：" + model;
            request_frame();
            return;
        }
        if (!agent || !session_store) {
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
        const std::string prev_model = agent->model();
        const std::string prev_effort = agent->reasoning_effort();
        if (!session_store->set_model_settings(model, effort)) {
            status = "无法保存模型设置";
            request_frame();
            return;
        }
        agent->set_model(model);
        agent->set_reasoning_effort(effort);
        apply_model_provider(model);
        record_actor_change("模型设置 · 变更留痕", actor,
                            "model: " + prev_model + " -> " + model +
                            ", reasoning_effort: " + prev_effort + " -> " + effort);
        model_menu_open_ = false;
        status = "模型已切换为 " + model + " · 思考 " + effort;
        if (is_kimi_model(model) && kimi_api_key_.empty()) {
            status += " · 请在设置中填写 Kimi API key";
        }
        request_frame();
    }

void App::draw_account_panel(libliui::ui::Canvas &canvas) {
        clamp_settings_content_scroll();
        const Rect panel = account_panel_rect();
        const auto size = canvas.base().size();
        const bool ptr_in = view_state_.pointer_inside;
        const float px = view_state_.pointer_x;
        const float py = view_state_.pointer_y;
        auto row_hovered = [&](const Rect &r) {
            return ptr_in && contains(r, px, py);
        };

        // 浮层遮罩与三层表面外框：左侧导航 bg、右侧画布 surface、分组卡片 elevated。
        if (size) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.04f, 0.07f, 0.09f, 0.38f}, 0.0f);
        }
        (void)canvas.draw_shadow(panel, 14.0f, 28.0f, ThemeColor::shadow);
        (void)canvas.fill(panel, 14.0f, ThemeColor::bg);
        (void)canvas.base().push_clip(panel);
        (void)canvas.fill(
            Rect{panel.x, panel.y, kSettingsNavWidth, panel.height},
            0.0f, ThemeColor::bg);
        (void)canvas.fill(
            Rect{panel.x + kSettingsNavWidth, panel.y, std::max(0.0f, panel.width - kSettingsNavWidth), panel.height}, 0.0f, jing_dialog_bg_token(*theme_));
        (void)canvas.fill(
            Rect{panel.x + kSettingsNavWidth, panel.y, 1.0f, panel.height},
            0.0f, ThemeColor::line);
        (void)canvas.base().pop_clip();
        (void)canvas.stroke(panel, 14.0f, 1.0f, ThemeColor::line);

        const auto mid_baseline = [&](TextRole role, ThemeColor color,
                                      const Rect &r) {
            float b = r.y + r.height * 0.5f + 5.0f;
            if (const auto st = canvas.text_style(role, color)) {
                if (const auto m = canvas.base().text_metrics(*st)) {
                    const float lh = m->line_height > 0.0f ? m->line_height
                                                            : 20.0f;
                    b = r.y + (r.height - lh) * 0.5f + m->ascent;
                }
            }
            return b;
        };

        // 左侧竖向导航（与主窗口会话列表同一视觉语言：图标 + 扁平圆角行 + accent_soft 选中底）。
        (void)canvas.draw_text(panel.x + 22.0f, panel.y + 43.0f, "设置",
                               TextRole::title, ThemeColor::text);
        const char *tab_icons[5] = {"user", "folder", "cloud", "history",
                                    "rotate-ccw"};
        for (std::size_t index = 0; index < kSettingsTabLabels.size();
             ++index) {
            const Rect tab = settings_tab_rect(static_cast<int>(index));
            const bool active =
                kSettingsTabKeys[index] == settings_tab_key(settings_tab_);
            if (active) {
                (void)canvas.base().fill_rect(
                    tab, jing_theme_custom_color(
                             *theme_, "accent_soft",
                             libliui::core::Color{0.88f, 0.95f, 0.94f, 1.0f}),
                    8.0f);
            } else if (row_hovered(tab)) {
                (void)canvas.fill(tab, 8.0f, ThemeColor::hover);
            }
            (void)canvas.draw_icon(tab_icons[index],
                Rect{tab.x + 12.0f, tab.y + 10.0f, 16.0f, 16.0f},
                active ? ThemeColor::accent : ThemeColor::text_dim);
            const TextRole role = TextRole::label;
            (void)canvas.draw_text(
                tab.x + 36.0f,
                mid_baseline(role, ThemeColor::text, tab),
                kSettingsTabLabels[index], role, ThemeColor::text);
        }

        // 右侧页头与右上角关闭按钮（全部 tab 共享统一网格）。
        int active_index = 0;
        for (std::size_t i = 0; i < kSettingsTabKeys.size(); ++i) {
            if (kSettingsTabKeys[i] == settings_tab_key(settings_tab_)) {
                active_index = static_cast<int>(i);
                break;
            }
        }
        const Rect close_r = account_close_rect();
        const float cx = panel.x + kSettingsNavWidth + 24.0f;
        const float cw = std::max(80.0f, panel.width - kSettingsNavWidth - 48.0f);
        const char *page_subs[5] = {
            "模型登录凭据、API Key 与联网问答偏好",
            "默认工作目录、外观主题与思考显示偏好",
            "shell 与文件工具的执行主机及远程连接",
            "Git 备份、工作区 btrfs 快照与景状态备份",
            "从已有 Git 备份或 btrfs 快照安全恢复文件",
        };
        (void)canvas.draw_text(cx, panel.y + 43.0f,
                               kSettingsTabLabels[active_index],
                               TextRole::title, ThemeColor::text);
        draw_settings_text_in_box(
            canvas, Rect{cx, panel.y + 52.0f, cw, 22.0f},
            page_subs[active_index], TextRole::caption, ThemeColor::text_dim);

        // 分组卡片与行分隔线绘制小工具。
        const auto card_box = [&](const Rect &card) {
            (void)canvas.fill(card, 10.0f, jing_dialog_card_token(*theme_));
            (void)canvas.stroke(card, 10.0f, 1.0f,
                                jing_dialog_card_edge_token(*theme_));
        };
        const auto card_group = [&](const Rect &card,
                                    std::string_view heading) {
            if (!heading.empty()) {
                (void)canvas.draw_text(card.x + 2.0f, card.y - 11.0f, heading,
                                       TextRole::caption, ThemeColor::text_dim);
            }
            card_box(card);
        };
        const auto row_sep = [&](const Rect &card, float offset) {
            (void)canvas.fill(Rect{card.x + 16.0f, card.y + offset,
                                   std::max(0.0f, card.width - 32.0f), 1.0f},
                              0.0f, jing_dialog_card_edge_token(*theme_));
        };
        const auto btn = [&](const Rect &r, std::string label,
                             libliui::ui::ButtonKind kind, bool disabled,
                             const char *action_node = nullptr) {
            libliui::ui::ButtonDesc desc;
            desc.height = r.height;
            if (disabled) desc.state = libliui::ui::ButtonState::disabled;
            if (kind == libliui::ui::ButtonKind::tonal) {
                // 选中态强化：原公共 tonal 仅为 0.13 alpha 薄雾且无描边，在白卡上反比 secondary 未选中更弱。
                // 改画 accent_soft 实色底 + 1px accent 描边 + accent 字，与 secondary 细框未选中形成清晰主次。
                const auto soft_c = jing_theme_custom_color(
                    *theme_, "accent_soft",
                    libliui::core::Color{0.88f, 0.95f, 0.94f, 1.0f});
                (void)canvas.base().fill_rect(r, soft_c, 8.0f);
                (void)canvas.stroke(r, 8.0f, 1.0f, ThemeColor::accent);
                desc.label = "";
                desc.kind = libliui::ui::ButtonKind::ghost;
                (void)draw_tracked_button(canvas, r, desc, action_node);
                const ThemeColor tc = disabled ? ThemeColor::faint : ThemeColor::accent;
                if (const auto tw = canvas.measure_text(label, TextRole::label, tc)) {
                    (void)canvas.draw_text(
                        r.x + (r.width - *tw) * 0.5f, r.y + r.height * 0.5f + 4.5f,
                        label, TextRole::label, tc);
                }
                return;
            }
            desc.label = label;
            desc.kind = kind;
            (void)draw_tracked_button(canvas, r, desc, action_node);
        };
        // 开关行统一键盘焦点桥：焦点框紧凑居中包裹开关轨道（40x22 轨道四周各留 8px → 56x32），
        // 不盖左侧标签文字，也不框整行长条；先画 ghost 桥（hover 底色垫层 + focus 焦点环），
        // 后画开关轨道使开关本体始终鲜亮在上层不被 hover 底色盖灰。鼠标点击仍保留整行热区不变。
        const auto switch_row = [&](const Rect &row, bool on, bool disabled,
                                    const char *action_node = nullptr) {
            if (action_node != nullptr) {
                const Rect focus_r{row.x + row.width - 16.0f - 40.0f - 8.0f,
                                  row.y + (row.height - 32.0f) * 0.5f,
                                  56.0f, 32.0f};
                libliui::ui::ButtonDesc wb;
                wb.label = "";
                wb.kind = libliui::ui::ButtonKind::ghost;
                wb.height = focus_r.height;
                if (disabled) {
                    wb.state = libliui::ui::ButtonState::disabled;
                }
                (void)draw_tracked_button(canvas, focus_r, wb, action_node);
            }
            draw_settings_switch_row(canvas, row, on, disabled,
                                     row_hovered(row));
        };

        (void)canvas.base().push_clip(settings_content_viewport_rect());
        switch (settings_tab_) {
            case SettingsTab::account: {
                const bool logged_in = account && account->logged_in();
                std::string status = logged_in ? "已连接" : "尚未连接";
                if (logged_in) {
                    const std::string name = account->name();
                    const std::string contact = account->contact();
                    if (!name.empty()) status += " · " + name;
                    if (!contact.empty()) status += " · " + contact;
                }
                if (account_busy_.load()) status = "正在处理 DeepSeek 账号…";
                std::string error;
                {
                    std::lock_guard lock(account_state_mutex_);
                    error = account_error_;
                }
                if (error.empty() && account) error = account->auth_invalid_reason();

                const Rect card_a = settings_account_main_card();
                card_group(card_a, "DeepSeek 账号");
                const Rect row_a = settings_account_row();
                draw_settings_text_in_box(
                    canvas, settings_row_slot(row_a, 0, 2, 184.0f), status,
                    TextRole::label, ThemeColor::text);
                draw_settings_text_in_box(
                    canvas, settings_row_slot(row_a, 1, 2, 184.0f),
                    error.empty()
                        ? std::string("公开账号登录；模型请求将优先使用账号凭据")
                        : error,
                    TextRole::caption,
                    error.empty() ? ThemeColor::text_dim : ThemeColor::danger);
                libliui::ui::ButtonKind act_kind = logged_in
                    ? libliui::ui::ButtonKind::secondary
                    : libliui::ui::ButtonKind::primary;
                btn(account_action_rect(),
                    logged_in ? "退出登录" : "连接 DeepSeek 账号",
                    act_kind, account_busy_.load(),
                    "jing.settings.account.action");

                const Rect card_b = settings_account_kimi_card();
                card_group(card_b, "第三方模型凭据");
                draw_settings_row_text(canvas,
                    settings_row_in_card(card_b, 6.0f, 24.0f), 0, 1, 0.0f,
                    "Kimi API key", TextRole::label, ThemeColor::text);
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
                btn(kimi_key_save_rect(), "保存",
                    libliui::ui::ButtonKind::secondary, false);

                const std::string current_auth_mode = session_store
                    ? session_store->app_setting("deepseek_auth_mode").value_or("auto")
                    : std::string("auto");
                const Rect card_c = settings_account_pref_card();
                card_group(card_c, "模型请求偏好");
                row_sep(card_c, 54.0f);
                const float auth_reserve = 3.0f * 94.0f + 2.0f * 6.0f + 16.0f;
                draw_settings_row_text(canvas,
                    settings_row_in_card(card_c, 0.0f, 54.0f), 0, 2, auth_reserve,
                    "模型请求认证方式", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas,
                    settings_row_in_card(card_c, 0.0f, 54.0f), 1, 2, auth_reserve,
                    "即时生效；自动模式优先使用登录账号", TextRole::caption,
                    ThemeColor::text_dim);
                const char *short_labels[3] = {"自动", "仅账号", "仅 API Key"};
                const char *mode_keys[3] = {"auto", "account", "api_key"};
                for (int i = 0; i < 3; ++i) {
                    static const char *const auth_ids[3] = {
                        "jing.settings.auth_mode.auto",
                        "jing.settings.auth_mode.account",
                        "jing.settings.auth_mode.key"};
                    btn(auth_mode_button_rect(i), short_labels[i],
                        current_auth_mode == mode_keys[i]
                            ? libliui::ui::ButtonKind::tonal
                            : libliui::ui::ButtonKind::secondary,
                        false,
                        auth_ids[i]);
                }
                const bool web_chat_on = session_store &&
                    session_store->app_setting("web_chat_mode").value_or("off") == "on";
                draw_settings_row_text(canvas,
                    settings_row_in_card(card_c, 54.0f, 54.0f), 0, 2, 120.0f,
                    "联网问答模式", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas,
                    settings_row_in_card(card_c, 54.0f, 54.0f), 1, 2, 120.0f,
                    "免搜索次费，仅 deepseek-flash 支持", TextRole::caption,
                    ThemeColor::text_dim);
                // 布尔设置项统一用 switch（原「已开启/已关闭」文字按钮与全站开关语言不一致）。
                // 开关画在原 web_chat_button_rect() 点击热区内部，保留空 label ghost 按钮注册 Tab 焦点桥。
                {
                    const Rect wr = settings_row_in_card(card_c, 54.0f, 54.0f);
                    switch_row(wr, web_chat_on, false,
                               "jing.settings.web_chat");
                }
                break;
            }
            case SettingsTab::workspace: {
                const std::string workspace =
                    agent ? agent->workspace_root().string()
                          : (session_store
                                 ? session_store->app_setting("workspace_root")
                                       .value_or(default_workspace_root())
                                 : default_workspace_root());
                const Rect card_a = settings_workspace_dir_card();
                card_group(card_a, "工作目录");
                const Rect dir_row = settings_row_in_card(card_a, 0.0f, 70.0f);
                draw_settings_row_text(canvas, dir_row, 0, 2, 172.0f,
                                       "默认工作区", TextRole::label,
                                       ThemeColor::text);
                draw_settings_row_text(canvas, dir_row, 1, 2, 172.0f,
                                       workspace, TextRole::caption,
                                       ThemeColor::text_dim);
                btn(workspace_pick_rect(),
                    path_picker_busy_ ? "正在选择目录…" : "选择工作区目录",
                    libliui::ui::ButtonKind::secondary, path_picker_busy_,
                    "jing.settings.workspace.pick");

                const std::string mode_key = session_store
                    ? session_store->app_setting("theme_mode").value_or("system")
                    : std::string("system");
                const Rect card_b = settings_workspace_theme_card();
                card_group(card_b, "外观主题");
                const Rect theme_row = settings_row_in_card(card_b, 0.0f, 58.0f);
                draw_settings_row_text(canvas, theme_row, 0, 2, 328.0f,
                                       "主题模式", TextRole::label,
                                       ThemeColor::text);
                draw_settings_row_text(canvas, theme_row, 1, 2, 328.0f,
                                       "跟随系统或固定亮暗；theme.ini 可覆盖",
                                       TextRole::caption, ThemeColor::text_dim);
                const char *labels[3] = {"跟随系统", "浅色", "深色"};
                const char *keys[3] = {"system", "light", "dark"};
                for (int i = 0; i < 3; ++i) {
                    static const char *const theme_ids[3] = {
                        "jing.settings.theme.system",
                        "jing.settings.theme.light",
                        "jing.settings.theme.dark"};
                    btn(theme_mode_button_rect(i), labels[i],
                        mode_key == keys[i] ? libliui::ui::ButtonKind::tonal
                                            : libliui::ui::ButtonKind::secondary,
                        false,
                        theme_ids[i]);
                }

                const Rect card_c = settings_workspace_fold_card();
                card_group(card_c, "思考过程");
                const Rect fold_row = settings_row_in_card(card_c, 0.0f, 58.0f);
                draw_settings_row_text(canvas, fold_row, 0, 2, 246.0f,
                                       "思考过程折叠策略", TextRole::label,
                                       ThemeColor::text);
                draw_settings_row_text(canvas, fold_row, 1, 2, 246.0f,
                                       "流式展开；结束后自动收起或保持展开",
                                       TextRole::caption, ThemeColor::text_dim);
                const char *fold_labels[2] = {"完成后折叠", "保持展开"};
                for (int fi = 0; fi < 2; ++fi) {
                    const bool selected = (fi == 0) == view_state_.reasoning_auto_fold;
                    btn(reasoning_fold_button_rect(fi), fold_labels[fi],
                        selected ? libliui::ui::ButtonKind::tonal
                                 : libliui::ui::ButtonKind::secondary, false,
                        fi == 0 ? "jing.settings.reasoning.autofold" : "jing.settings.reasoning.keep");
                }
                break;
            }
            case SettingsTab::hosts: {
                const auto hosts = configured_hosts();
                const bool enabled = remote_connections_enabled();
                std::string current = active_host_name_.empty()
                    ? std::string("本机") : active_host_name_;
                if (remote_session_) {
                    if (!remote_local_daemon_) current += " · 远程会话";
                } else if (agent) {
                    const auto &host = agent->exec_host();
                    if (!host.hostname.empty() && active_host_name_.empty()) {
                        current = "本机";
                        if (host.hostname != "本机") current += " · " + host.hostname;
                    } else if (!host.hostname.empty() && active_host_name_ == host.hostname) {
                        current += " · " + host.hostname;
                    }
                    if (!active_host_name_.empty()) {
                        current += host.kind == "remote" ? " · 远端" : " · 本机";
                    }
                }

                const Rect card_a = settings_card_rect(122.0f, 62.0f);
                card_group(card_a, "执行位置与远程开关");
                const Rect exec_row = settings_hosts_exec_row();
                draw_settings_row_text(canvas, exec_row, 0, 2, 72.0f,
                                       "当前执行主机", TextRole::label,
                                       ThemeColor::text);
                draw_settings_row_text(canvas, exec_row, 1, 2, 72.0f,
                                       current, TextRole::caption,
                                       ThemeColor::text_dim);
                switch_row(host_toggle_rect(), enabled, remote_session_,
                           "jing.settings.hosts.remote_toggle");

                const Rect card_b = settings_hosts_add_card();
                card_group(card_b, "添加远程主机");
                std::string note = host_probe_note_;
                if (note.empty()) {
                    note = enabled
                        ? "填入目标后回车或点“添加主机”；点击列表主机打开远程窗口。"
                        : "允许远程连接已关闭：打开开关后才能新建/连接远程主机。";
                }
                {
                    std::string shown = host_input_text();
                    const std::string_view preedit =
                        host_edit_ ? host_edit_->preedit() : std::string_view{};
                    const std::size_t cursor = host_edit_ ? host_edit_->cursor() : 0;
                    if (!preedit.empty()) {
                        shown.insert(std::min(cursor, shown.size()), preedit);
                    }
                    libliui::ui::TextFieldDesc desc;
                    desc.value = shown;
                    desc.placeholder = "例如 192.168.1.3 或 wrz@192.168.1.3";
                    desc.state = host_input_focused_
                                     ? libliui::ui::TextFieldState::focused
                                     : libliui::ui::TextFieldState::none;
                    desc.height = 34.0f;
                    const Rect field = host_input_rect();
                    (void)libliui::ui::draw_text_field(canvas, field, desc);
                    if (host_input_focused_) {
                        const std::string_view before = std::string_view(shown).substr(
                            0, std::min(cursor + preedit.size(), shown.size()));
                        const auto width = canvas.measure_text(
                            before, TextRole::label, ThemeColor::text);
                        const float caret_x = std::min(
                            field.x + 12.0f + (width ? *width : 0.0f),
                            field.x + field.width - 4.0f);
                        (void)canvas.fill(
                            Rect{caret_x, field.y + 8.0f, 2.0f,
                                 field.height - 16.0f},
                            0.0f, ThemeColor::accent);
                    }
                }
                btn(host_add_rect(), host_probe_busy_.load() ? "正在探测…" : "添加主机",
                    libliui::ui::ButtonKind::secondary,
                    host_probe_busy_.load() || !enabled || remote_session_,
                    "jing.settings.hosts.add");
                // hosts.note 槽位在添加卡片内部下方预留区
                draw_settings_text_in_box(canvas, settings_hosts_note_slot(),
                                          note, TextRole::caption,
                                          ThemeColor::text_dim);

                const std::size_t visible = std::min<std::size_t>(hosts.size() + 1, 4);
                const float list_h = static_cast<float>(
                    std::max<std::size_t>(visible, 1)) * 34.0f;
                const Rect list_card = settings_card_rect(344.0f, list_h);
                card_group(list_card, "主机列表 · " + std::to_string(hosts.size() + 1));
                for (std::size_t index = 0; index < visible; ++index) {
                    const std::string label = index == 0
                        ? std::string("本机")
                        : hosts[index - 1].name +
                              (hosts[index - 1].ssh.empty()
                                   ? std::string()
                                   : "  ·  " + hosts[index - 1].ssh);
                    const bool selected = index == 0
                        ? active_host_name_.empty()
                        : hosts[index - 1].name == active_host_name_;
                    const Rect r = host_row_rect(static_cast<int>(index));
                    if (index > 0) row_sep(list_card, static_cast<float>(index) * 34.0f);
                    if (selected) {
                        (void)canvas.base().fill_rect(
                            Rect{r.x + 2.0f, r.y + 1.0f, r.width - 4.0f, r.height - 2.0f},
                            jing_theme_custom_color(
                                *theme_, "accent_soft",
                                libliui::core::Color{0.88f, 0.95f, 0.94f, 1.0f}),
                            6.0f);
                    } else if (row_hovered(r)) {
                        (void)canvas.fill(
                            Rect{r.x + 2.0f, r.y + 1.0f, r.width - 4.0f, r.height - 2.0f},
                            6.0f, ThemeColor::hover);
                    }
                    const bool has_del = (index > 0 && !remote_session_);
                    const float right_reserved = has_del ? 100.0f : 52.0f;
                    const std::string cut = fit_text_to_width(
                        canvas, label, std::max(30.0f, r.width - 24.0f - right_reserved),
                        TextRole::label);
                    (void)canvas.draw_text(r.x + 12.0f,
                        mid_baseline(TextRole::label, ThemeColor::text, r),
                        cut, TextRole::label, ThemeColor::text);
                    if (selected) {
                        const float tag_right = has_del
                            ? host_delete_rect(static_cast<int>(index)).x - 10.0f
                            : (r.x + r.width - 16.0f);
                        const std::string tag = "当前";
                        const auto tw = canvas.measure_text(tag, TextRole::caption, ThemeColor::accent);
                        const float tx = tag_right - (tw ? *tw : 24.0f);
                        (void)canvas.draw_text(tx,
                            mid_baseline(TextRole::caption, ThemeColor::accent, r),
                            tag, TextRole::caption, ThemeColor::accent);
                    }
                    if (has_del) {
                        const bool pending = host_delete_pending_ == hosts[index - 1].name;
                        const std::string del_id =
                            "jing.settings.hosts.delete." + std::to_string(index - 1);
                        btn(host_delete_rect(static_cast<int>(index)),
                            pending ? "确认删除" : "删除",
                            pending ? libliui::ui::ButtonKind::danger
                                    : libliui::ui::ButtonKind::secondary, false,
                            del_id.c_str());
                    }
                }

                const std::string hint_text = enabled
                    ? "本机窗口始终本机；远程窗口经 ssh 独立进程打开并显示主机名。"
                    : "当前仅在本机执行命令；开启上方远程连接开关后可添加并切换远程主机。";
                draw_settings_text_in_box(canvas, settings_hosts_hint_slot(list_h),
                                          hint_text, TextRole::caption,
                                          ThemeColor::text_dim);
                break;
            }
            case SettingsTab::backup: {
                const std::string backup_source =
                    session_store ? session_store->app_setting("backup_source")
                                        .value_or(default_workspace_root())
                                  : default_workspace_root();
                const std::string git_backup =
                    session_store ? session_store->app_setting("git_backup_path")
                                        .value_or(std::string{})
                                  : std::string{};
                const bool helper_available = static_cast<bool>(resolve_backup_helper());
                const std::string snapshot_source = backup_source_path();
                const bool is_subvolume = !snapshot_source.empty() &&
                    jing::is_btrfs_subvolume_root(snapshot_source);
                const auto snapshots = snapshot_names();
                const std::string state_root =
                    session_store ? session_store->root().string() : std::string{};
                const std::string state_destination = state_backup_path();

                std::string backup_note = backup_note_;
                if (backup_note.empty() && session_store) {
                    const auto latest = session_store->latest_backup("git");
                    if (latest) {
                        backup_note = "最近 " +
                            latest->ref.substr(0, std::min<std::size_t>(latest->ref.size(), 10)) +
                            " · " + entry_time_label(latest->created_at);
                    }
                }
                if (backup_note.empty()) backup_note = "Git 目录应与工作区分离。";

                std::string state_note = state_backup_note_;
                if (state_note.empty() && session_store) {
                    const auto latest = session_store->latest_backup("state");
                    if (latest) {
                        state_note = "最近 " +
                            std::filesystem::path(latest->target).filename().string() +
                            " · " + entry_time_label(latest->created_at);
                    }
                }
                if (state_note.empty()) state_note = "状态备份需停止景后离线恢复。";

                std::string helper_note = helper_auth_note_;
                if (helper_note.empty()) {
                    helper_note = helper_auth_cache_enabled()
                        ? "授权缓存：30 分钟内免重复授权"
                        : "未缓存：每次经 Polkit 授权";
                }
                std::string snapshot_note = snapshot_note_;
                if (snapshot_note.empty() && !helper_available) {
                    const auto helper = resolve_backup_helper();
                    snapshot_note = helper ? std::string{} : std::string(helper.error());
                }
                if (snapshot_note.empty()) snapshot_note = "只读快照 · 源目录不变";

                // 左栏卡片 L1：Git 备份
                const Rect l1 = settings_backup_git_card();
                card_group(l1, "Git 备份");
                row_sep(l1, 52.0f);
                row_sep(l1, 106.0f);
                row_sep(l1, 158.0f);
                const Rect l1r0 = settings_row_in_card(l1, 0.0f, 52.0f);
                draw_settings_row_text(canvas, l1r0, 0, 2, 100.0f,
                                       "备份目录", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, l1r0, 1, 2, 100.0f,
                    git_backup.empty() ? "未设置" : git_backup,
                    TextRole::caption, ThemeColor::text_dim);
                btn(backup_git_pick_rect(),
                    path_picker_busy_.load() ? "选择中…" : "选择目录",
                    libliui::ui::ButtonKind::secondary, path_picker_busy_.load(),
                    "jing.settings.backup.pick");

                const Rect l1r1 = settings_row_in_card(l1, 52.0f, 54.0f);
                draw_settings_row_text(canvas, l1r1, 0, 2, 106.0f,
                                       "手动备份", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, l1r1, 1, 2, 106.0f,
                    "范围 · " + backup_source, TextRole::caption, ThemeColor::text_dim);
                btn(backup_git_run_rect(),
                    git_backup_busy_.load() ? "正在备份…" : "立即备份",
                    libliui::ui::ButtonKind::secondary,
                    git_backup_busy_.load() || git_backup.empty() || busy_,
                    "jing.settings.backup.run");

                const Rect l1r2 = backup_git_auto_rect();
                draw_settings_row_text(canvas, l1r2, 0, 2, 62.0f,
                                       "自动备份", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, l1r2, 1, 2, 62.0f,
                    backup_note, TextRole::caption, ThemeColor::text_dim);
                switch_row(l1r2, git_backup_enabled(), git_backup_busy_.load(),
                       "jing.settings.backup.auto");

                const Rect l1r3 = backup_git_history_rect();
                draw_settings_row_text(canvas, l1r3, 0, 2, 62.0f,
                                       "历史轮换", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, l1r3, 1, 2, 62.0f,
                    git_history_retention_enabled()
                        ? "按阈值轮换，手动/Agent 备份保留"
                        : "轮换已关闭，不清理旧提交",
                    TextRole::caption, ThemeColor::text_dim);
                switch_row(l1r3, git_history_retention_enabled(),
                       git_backup.empty() || git_backup_busy_.load() || busy_,
                       "jing.settings.backup.history");

                // 左栏卡片 L2：状态备份
                const Rect l2 = settings_backup_state_card();
                card_group(l2, "状态备份");
                row_sep(l2, 52.0f);
                row_sep(l2, 104.0f);
                const Rect l2r0 = settings_row_in_card(l2, 0.0f, 52.0f);
                draw_settings_row_text(canvas, l2r0, 0, 2, 100.0f,
                                       "备份目录", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, l2r0, 1, 2, 100.0f,
                    state_destination.empty() ? "未设置" : state_destination,
                    TextRole::caption, ThemeColor::text_dim);
                btn(backup_state_pick_rect(),
                    path_picker_busy_.load() ? "选择中…" : "选择目录",
                    libliui::ui::ButtonKind::secondary,
                    path_picker_busy_.load() || state_backup_busy_.load() ||
                        recovery_busy_.load(),
                    "jing.settings.state.pick");

                const Rect l2r1 = settings_row_in_card(l2, 52.0f, 52.0f);
                draw_settings_row_text(canvas, l2r1, 0, 2, 106.0f,
                                       "手动备份", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, l2r1, 1, 2, 106.0f,
                    "数据 · " + state_root, TextRole::caption, ThemeColor::text_dim);
                btn(backup_state_run_rect(),
                    state_backup_busy_.load() ? "正在备份…" : "立即备份",
                    libliui::ui::ButtonKind::secondary,
                    state_backup_busy_.load() || busy_ || state_destination.empty() ||
                        git_backup_busy_.load() || snapshot_busy_.load() ||
                        recovery_busy_.load() || path_picker_busy_.load(),
                    "jing.settings.state.run");

                const Rect l2r2 = backup_state_retention_rect();
                draw_settings_row_text(canvas, l2r2, 0, 2, 62.0f,
                                       "自动保留", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, l2r2, 1, 2, 62.0f,
                    state_note, TextRole::caption, ThemeColor::text_dim);
                switch_row(l2r2, state_retention_enabled(),
                       state_backup_busy_.load() || busy_ || path_picker_busy_.load(),
                       "jing.settings.state.retention");

                // 右栏卡片 R1：btrfs 快照
                const std::size_t visible_snap = std::min<std::size_t>(snapshots.size(), 3);
                const float rc_h = 266.0f +
                    static_cast<float>(std::max<std::size_t>(visible_snap, 1)) * 33.0f + 10.0f;
                const Rect r1 = settings_backup_snapshot_card(rc_h);
                card_group(r1, "btrfs 快照");
                row_sep(r1, 52.0f);
                row_sep(r1, 104.0f);
                row_sep(r1, 156.0f);
                row_sep(r1, 206.0f);
                row_sep(r1, 259.0f);

                const Rect rc0 = settings_row_in_card(r1, 0.0f, 52.0f);
                draw_settings_row_text(canvas, rc0, 0, 2, 0.0f,
                                       "快照源目录", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, rc0, 1, 2, 0.0f,
                                       snapshot_source, TextRole::caption,
                                       ThemeColor::text_dim);

                const Rect rc1 = settings_row_in_card(r1, 52.0f, 52.0f);
                draw_settings_row_text(canvas, rc1, 0, 2, 104.0f,
                                       "子卷状态", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, rc1, 1, 2, 104.0f,
                    is_subvolume ? "子卷已就绪" : "不是子卷，需先初始化",
                    TextRole::caption,
                    is_subvolume ? ThemeColor::accent : ThemeColor::danger);
                btn(backup_snapshot_init_rect(), is_subvolume ? "已是子卷" : "初始化子卷",
                    libliui::ui::ButtonKind::secondary,
                    is_subvolume || snapshot_busy_.load() || busy_ || !helper_available,
                    "jing.settings.snapshots.initialize");

                const Rect rc2 = settings_row_in_card(r1, 104.0f, 52.0f);
                draw_settings_row_text(canvas, rc2, 0, 2, 104.0f,
                                       "手动快照", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, rc2, 1, 2, 104.0f,
                                       snapshot_note, TextRole::caption,
                                       ThemeColor::text_dim);
                btn(backup_snapshot_create_rect(),
                    snapshot_busy_.load() ? "等待 Polkit…" : "创建快照",
                    libliui::ui::ButtonKind::secondary,
                    !is_subvolume || snapshot_busy_.load() || busy_ || !helper_available,
                    "jing.settings.snapshots.create");

                const Rect rc3 = backup_snapshot_auto_rect();
                draw_settings_row_text(canvas, rc3, 0, 2, 62.0f,
                                       "自动快照", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, rc3, 1, 2, 62.0f,
                    "共 " + std::to_string(snapshots.size()) + " 个快照",
                    TextRole::caption, ThemeColor::text_dim);
                switch_row(rc3, btrfs_snapshot_enabled(),
                       !is_subvolume || snapshot_busy_.load() || busy_ || !helper_available,
                       "jing.settings.snapshots.auto");

                const Rect rc4 = backup_helper_cache_rect();
                draw_settings_row_text(canvas, rc4, 0, 2, 62.0f,
                                       "授权缓存", TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, rc4, 1, 2, 62.0f,
                                       helper_note, TextRole::caption,
                                       ThemeColor::text_dim);
                switch_row(rc4, helper_auth_cache_enabled(),
                       !helper_available || snapshot_busy_.load() || busy_,
                       "jing.settings.backup.helper_cache");

                if (snapshots.empty()) {
                    draw_settings_text_in_box(canvas, snapshot_row_rect(0),
                                              "尚无快照", TextRole::caption,
                                              ThemeColor::text_dim);
                }
                for (std::size_t index = 0; index < visible_snap; ++index) {
                    const Rect sr = snapshot_row_rect(static_cast<int>(index));
                    const bool pending = snapshot_delete_pending_ == snapshots[index];
                    const float del_x = snapshot_delete_rect(static_cast<int>(index)).x;
                    const std::string cut = fit_text_to_width(
                        canvas, snapshots[index], std::max(20.0f, del_x - 8.0f - sr.x),
                        TextRole::caption);
                    (void)canvas.draw_text(sr.x,
                        mid_baseline(TextRole::caption, ThemeColor::text, sr),
                        cut, TextRole::caption, ThemeColor::text);
                    const std::string sdel_id =
                        "jing.settings.snapshots.delete." + std::to_string(index);
                    btn(snapshot_delete_rect(static_cast<int>(index)),
                        pending ? "确认删除" : "删除",
                        pending ? libliui::ui::ButtonKind::danger
                                : libliui::ui::ButtonKind::secondary,
                        snapshot_busy_.load() || busy_ || !helper_available,
                        sdel_id.c_str());
                }
                break;
            }
            case SettingsTab::recovery: {
                if (!recovery_backup_) {
                    const auto backups = recovery_backups();
                    std::string hint = backups.empty()
                        ? "尚无可用备份记录"
                        : "只读比较；恢复前自动创建安全备份，点击一行查看差异";
                    if (backups.size() > 8) hint += "（显示最近 8 个）";
                    draw_settings_text_in_box(canvas, settings_recovery_hint_slot(),
                                              hint, TextRole::caption,
                                              ThemeColor::text_dim);
                    const std::size_t visible = std::min<std::size_t>(backups.size(), 8);
                    const Rect list_card = settings_recovery_list_card(
                        visible == 0 ? kRecoveryEmptyCardH : static_cast<float>(visible) * 34.0f);
                    card_group(list_card, "");
                    for (std::size_t index = 0; index < visible; ++index) {
                        const Rect row = recovery_backup_row_rect(static_cast<int>(index));
                        const auto &backup = backups[index];
                        std::string label =
                            (backup.kind == "git" ? "Git"
                                : backup.kind == "btrfs" ? "btrfs" : backup.kind) +
                            std::string(" · ") + truncate_text(backup.ref, 16) +
                            " · " + entry_time_label(backup.created_at);
                        if (!backup.source.empty()) {
                            label += " · " + std::filesystem::path(backup.source)
                                .filename().string();
                        }
                        if (row_hovered(row)) {
                            (void)canvas.fill(row, 6.0f, ThemeColor::hover);
                        }
                        if (index > 0) {
                            (void)canvas.fill(
                                Rect{row.x + 8.0f, row.y - 1.0f, row.width - 16.0f, 1.0f},
                                0.0f, ThemeColor::line);
                        }
                        const std::string cut = fit_text_to_width(
                            canvas, label, row.width - 20.0f, TextRole::label);
                        (void)canvas.draw_text(row.x + 10.0f,
                            mid_baseline(TextRole::label, ThemeColor::text, row),
                            cut, TextRole::label, ThemeColor::text);
                    }
                    if (backups.empty()) {
                        const Rect badge{list_card.x + 18.0f,
                                         list_card.y + (list_card.height - 42.0f) * 0.5f,
                                         42.0f, 42.0f};
                        (void)canvas.fill(badge, 10.0f, ThemeColor::fill);
                        if (theme_ != nullptr) {
                            (void)canvas.base().fill_rect(
                                badge,
                                jing_theme_custom_color(*theme_, "accent_soft",
                                    libliui::core::Color{0.88f, 0.95f, 0.94f, 1.0f}),
                                10.0f);
                        }
                        (void)canvas.draw_icon("rotate-ccw",
                            {badge.x + 11.0f, badge.y + 11.0f, 20.0f, 20.0f},
                            ThemeColor::accent);
                        const float tx = badge.x + badge.width + 14.0f;
                        const float btn_x = recovery_go_backup_rect().x;
                        const float tw_max = std::max(80.0f, btn_x - 14.0f - tx);
                        const std::string main_t = fit_text_to_width(
                            canvas, "创建 Git 备份或 btrfs 快照后会出现在这里", tw_max, TextRole::label);
                        const std::string sub_t = fit_text_to_width(
                            canvas, "支持 Git 备份、btrfs 快照与景状态备份", tw_max, TextRole::caption);
                        (void)canvas.draw_text(tx, list_card.y + 42.0f, main_t,
                                              TextRole::label, ThemeColor::text);
                        (void)canvas.draw_text(tx, list_card.y + 66.0f, sub_t,
                                              TextRole::caption, ThemeColor::text_dim);
                        btn(recovery_go_backup_rect(), "去备份",
                            libliui::ui::ButtonKind::tonal, false,
                            "jing.settings.recovery.go_backup");
                    }
                    break;
                }

                const auto &backup = *recovery_backup_;
                std::string header = "恢复 · " + (backup.kind == "git" ? "Git" : backup.kind) +
                    " " + truncate_text(backup.ref, 20);
                std::string note = recovery_note_;
                if (note.empty()) {
                    note = "恢复目标: " + backup_source_path() + "；恢复前自动创建安全备份";
                }
                if (recovery_files_.size() > 7) note += "（滚轮查看更多）";

                const Rect info_card = settings_recovery_detail_info_card();
                card_group(info_card, "");
                const Rect info_row = settings_row_in_card(info_card, 0.0f, 72.0f);
                draw_settings_row_text(canvas, info_row, 0, 2, 0.0f,
                                       header, TextRole::label, ThemeColor::text);
                draw_settings_row_text(canvas, info_row, 1, 2, 0.0f,
                                       note, TextRole::caption, ThemeColor::text_dim);

                constexpr std::size_t visible_files = 7;
                const std::size_t max_scroll = recovery_files_.size() > visible_files
                    ? recovery_files_.size() - visible_files : 0;
                if (recovery_scroll_ > max_scroll) recovery_scroll_ = max_scroll;
                const Rect file_card = settings_recovery_file_card();
                card_group(file_card, "");
                for (std::size_t row_index = 0; row_index < visible_files; ++row_index) {
                    const std::size_t file_index = recovery_scroll_ + row_index;
                    if (file_index >= recovery_files_.size()) break;
                    const Rect row = recovery_file_row_rect(static_cast<int>(row_index));
                    const jing::RecoveryFile &file = recovery_files_[file_index];
                    const bool selected = file_index < recovery_selected_.size() &&
                        recovery_selected_[file_index] != 0;
                    if (selected) {
                        (void)canvas.base().fill_rect(
                            Rect{row.x + 2.0f, row.y + 1.0f, row.width - 4.0f, row.height - 2.0f},
                            jing_theme_custom_color(
                                *theme_, "accent_soft",
                                libliui::core::Color{0.88f, 0.95f, 0.94f, 1.0f}),
                            6.0f);
                    }
                    std::string label = file.path;
                    if (!file.exists_in_workspace) label += "（当前缺失）";
                    libliui::ui::CheckboxDesc checkbox;
                    checkbox.label = label;
                    checkbox.checked = selected;
                    checkbox.height = 30.0f;
                    if (recovery_busy_.load() || busy_) {
                        checkbox.state = libliui::ui::CheckboxState::disabled;
                    }
                    (void)libliui::ui::draw_checkbox(canvas, row, checkbox);
                }
                if (recovery_files_.empty() && !recovery_busy_.load()) {
                    draw_settings_text_in_box(
                        canvas,
                        Rect{file_card.x + 12.0f, file_card.y + 20.0f,
                             file_card.width - 24.0f, 20.0f},
                        "当前没有需要恢复的差异", TextRole::caption, ThemeColor::text_dim);
                }
                std::size_t selected_count = 0;
                for (const char s : recovery_selected_) if (s != 0) ++selected_count;

                btn(recovery_restore_selected_rect(),
                    "恢复选中 (" + std::to_string(selected_count) + ")",
                    libliui::ui::ButtonKind::primary,
                    selected_count == 0 || recovery_busy_.load() || busy_,
                    "jing.settings.recovery.restore_selected");
                btn(recovery_restore_all_rect(), "恢复全部",
                    libliui::ui::ButtonKind::secondary,
                    recovery_files_.empty() || recovery_busy_.load() || busy_,
                    "jing.settings.recovery.restore_all");
                btn(recovery_back_rect(), "返回列表",
                    libliui::ui::ButtonKind::secondary, recovery_busy_.load(),
                    "jing.settings.recovery.back");
                btn(recovery_export_rect(),
                    path_picker_busy_.load() ? "选择导出目录…" : "导出离线包",
                    libliui::ui::ButtonKind::secondary,
                    recovery_busy_.load() || path_picker_busy_.load() ||
                        git_backup_busy_.load() || snapshot_busy_.load(),
                    "jing.settings.recovery.export");
                break;
            }
        }
        (void)canvas.base().pop_clip();

        btn(close_r, "关闭", libliui::ui::ButtonKind::secondary, false, "jing.settings.close");
    }

void App::set_settings_tab(SettingsTab tab) {
    g_settings_content_scroll = 0.0f;
    settings_tab_ = tab;
    snapshot_delete_pending_.clear();
    host_input_focused_ = false;
    set_kimi_input_focus(false);
    host_delete_pending_.clear();
}

float App::settings_content_max_scroll() const {
    const Rect panel = account_panel_rect();
    float bottom_off = 0.0f;
    switch (settings_tab_) {
    case SettingsTab::account:
        bottom_off = 492.0f; // settings_account_pref_card 底 472 + 20 余量
        break;
    case SettingsTab::workspace:
        bottom_off = 410.0f; // settings_workspace_fold_card 底 390 + 20 余量
        break;
    case SettingsTab::hosts: {
        const std::size_t visible =
            std::min<std::size_t>(configured_hosts().size() + 1, 4);
        const float list_h =
            static_cast<float>(std::max<std::size_t>(visible, 1)) * 34.0f;
        bottom_off = 344.0f + list_h + 10.0f + 26.0f + 12.0f;
        break;
    }
    case SettingsTab::backup:
        bottom_off = 542.0f; // settings_backup_state_card 底 528 + 14 余量
        break;
    case SettingsTab::recovery:
        if (!recovery_backup_) {
            const std::size_t visible =
                std::min<std::size_t>(recovery_backups().size(), 8);
            const float lh = visible == 0
                ? kRecoveryEmptyCardH
                : static_cast<float>(visible) * 34.0f;
            bottom_off = 140.0f + lh + 14.0f;
        } else {
            bottom_off = 484.0f + 14.0f; // 恢复底部操作按钮 484 + 14 余量
        }
        break;
    }
    const float view_limit = std::max(110.0f, panel.height - 14.0f);
    return std::max(0.0f, bottom_off - view_limit);
}

void App::clamp_settings_content_scroll() {
    const float max_scroll = settings_content_max_scroll();
    if (g_settings_content_scroll < 0.0f) g_settings_content_scroll = 0.0f;
    if (g_settings_content_scroll > max_scroll) {
        g_settings_content_scroll = max_scroll;
    }
}

bool App::request_delete_archived_session(std::string_view id) {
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
        view_state_.confirm_dialog.restore_focus = "jing.new_chat";
        view_state_.confirm_dialog_focus = 1;
        view_state_.focused_control_id = "jing.session_delete_confirm.cancel";
        session_context_menu_open_ = false;
        model_menu_open_ = false;
        permission_menu_open_ = false;
        set_input_focus(false);
        status = "确认删除已归档会话";
        request_frame();
        return true;
    }

bool App::confirm_delete_archived_session() {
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
            if (BackgroundTurn *vs = view_slot();
                vs && vs->worker.joinable()) {
                if (vs->agent) vs->agent->request_abort();
                vs->worker.join();
                vs->running = false;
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

void App::apply_remote_agent_settings(const nlohmann::json &value) {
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

bool App::live_snapshot_changed() const {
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

std::uint32_t App::desktop_button_code(const nlohmann::json &event) {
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

libliui_result LIBLIUI_CALL App::desktop_input_event(void *userdata, const char *event_json) {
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

bool App::settings_action(std::string_view node) {
        if (!account_panel_open_) {
            return false;
        }
        if (node == "jing.settings.close") {
            account_panel_open_ = false;
            host_input_focused_ = false;
            snapshot_delete_pending_.clear();
            return true;
        }
        if (node == "jing.settings.theme.system" ||
            node == "jing.settings.theme.light" ||
            node == "jing.settings.theme.dark") {
            const std::string mode =
                node == "jing.settings.theme.light"
                    ? "light"
                    : (node == "jing.settings.theme.dark" ? "dark" : "system");
            if (session_store) {
                (void)session_store->set_app_setting("theme_mode", mode);
            }
            if (on_theme_preference_change) {
                on_theme_preference_change(mode);
            }
            status = "外观主题：" +
                     (mode == "light" ? std::string("浅色") :
                      (mode == "dark" ? std::string("深色") : std::string("跟随系统")));
            request_frame();
            return true;
        }
        if (node == "jing.settings.reasoning.autofold" ||
            node == "jing.settings.reasoning.keep") {
            const bool auto_fold =
                (node == "jing.settings.reasoning.autofold");
            view_state_.reasoning_auto_fold = auto_fold;
            entry_render_context_.reasoning_auto_fold = auto_fold;
            if (session_store) {
                (void)session_store->set_app_setting(
                    "reasoning_auto_fold", auto_fold ? "1" : "0");
            }
            conversation_view_cache_.invalidate_documents();
            system_view_cache_.invalidate_documents();
            world_dirty_ = true;
            status = auto_fold ? "思考过程将在回合完成后折叠"
                               : "思考过程完成后保持展开";
            request_frame();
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
        if (node == "jing.settings.recovery.go_backup") {
            set_settings_tab(SettingsTab::backup);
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
            request_recovery_restore(false);
            return true;
        }
        if (node == "jing.settings.recovery.restore_all") {
            if (recovery_busy_.load() || busy_) {
                return false;
            }
            request_recovery_restore(true);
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

void App::refresh_jobs_snapshot() {
        backup_jobs_snapshot_.clear();
        if (!agent) {
            jobs_snapshot_.clear();
            if (session_store) {
                backup_jobs_snapshot_ =
                    session_store->recent_jobs(40);
            }
            if (jobs_row_count() == 0) {
                jobs_panel_open_ = false;
                jobs_scroll_ = 0;
            }
            {
                const std::size_t max_scroll = jobs_row_count() > jobs_panel_max_rows
                    ? jobs_row_count() - jobs_panel_max_rows : 0;
                if (jobs_scroll_ > max_scroll) jobs_scroll_ = max_scroll;
            }
            return;
        }
        jobs_snapshot_ = agent->shell_job_snapshot();
        if (session_store) {
            backup_jobs_snapshot_ =
                session_store->recent_jobs(40);
            // TL-07：内存仍存在的 ShellJob（DB call_id == 内存 job id）已由 jobs_snapshot_ 展示，
            // 不重复成行；重启后内存已不存在的持久化后台 shell 记录仍保留展示（重启可查）。
            backup_jobs_snapshot_.erase(
                std::remove_if(
                    backup_jobs_snapshot_.begin(), backup_jobs_snapshot_.end(),
                    [this](const jing::JobInfo &j) {
                        if (j.kind != "shell") return false;
                        for (const auto &sj : jobs_snapshot_) {
                            if (sj.id == j.call_id) return true;
                        }
                        return false;
                    }),
                backup_jobs_snapshot_.end());
        }
        if (jobs_row_count() == 0) {
            jobs_panel_open_ = false;
            jobs_scroll_ = 0;
        }
        const std::size_t max_scroll = jobs_row_count() > jobs_panel_max_rows
            ? jobs_row_count() - jobs_panel_max_rows : 0;
        if (jobs_scroll_ > max_scroll) jobs_scroll_ = max_scroll;
    }

void App::refresh_memory_snapshot() {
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
        const std::size_t notes_max_scroll = memory_notes_snapshot_.size() > memory_notes_panel_rows
            ? memory_notes_snapshot_.size() - memory_notes_panel_rows : 0;
        if (memory_notes_scroll_ > notes_max_scroll) memory_notes_scroll_ = notes_max_scroll;
        const std::size_t todos_max_scroll = todo_snapshot_.size() > memory_todos_panel_rows
            ? todo_snapshot_.size() - memory_todos_panel_rows : 0;
        if (memory_todos_scroll_ > todos_max_scroll) memory_todos_scroll_ = todos_max_scroll;
    }

void App::refresh_operations_snapshot() {
        operations_snapshot_.clear();
        if (!session_store) {
            return;
        }
        // 拉取窗口放宽到最近 50 条（与记忆笔记一致），由列表滚轮翻页展示；定时刷新只 clamp 不清零滚动位置。
        operations_snapshot_ =
            session_store->search_operations("", "", 0, 0, 50);
        const std::size_t max_scroll = operations_snapshot_.size() > operations_panel_rows
            ? operations_snapshot_.size() - operations_panel_rows : 0;
        if (operations_scroll_ > max_scroll) operations_scroll_ = max_scroll;
        set_list_dialog_row_hints(archive_sessions_snapshot_.size(),
                                  operations_snapshot_.size());
    }

void App::refresh_archive_snapshot() {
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
        const std::size_t max_scroll = archive_sessions_snapshot_.size() > archive_panel_rows
            ? archive_sessions_snapshot_.size() - archive_panel_rows : 0;
        if (archive_scroll_ > max_scroll) archive_scroll_ = max_scroll;
        set_list_dialog_row_hints(archive_sessions_snapshot_.size(),
                                  operations_snapshot_.size());
    }

} // namespace jing::app
