#include "app_window.hpp"
#include "rpc_messages.hpp"
#include "app_common.hpp"
#include "app_model_bridge.hpp"
#include "app_remote_client.hpp"
#include "app_rpc_server.hpp"
#include "jing_app_state.hpp"
#include "core/base64.hpp"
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
        float bottom = window_height - 20.0f;
        // Draw newest at the bottom, stacking upwards
        for (auto it = view_state_.toasts.rbegin();
             it != view_state_.toasts.rend(); ++it) {
            libliui::ui::ToastDesc td;
            td.text = it->text;
            td.icon = it->icon;
            td.error = it->error;
            const auto sz = libliui::ui::measure_toast(canvas, td);
            if (!sz) {
                continue;
            }
            const float tw = std::min(sz->width, window_width * 0.5f);
            const float th = sz->height;
            const float tx = window_width - tw - 24.0f;
            const float ty = bottom - th;
            (void)libliui::ui::draw_toast(
                canvas, Rect{tx, ty, tw, th}, td);
            bottom = ty - 8.0f;
            if (bottom < 90.0f) {
                break;
            }
        }
    }

void App::draw_tooltip_overlay(libliui::ui::Canvas &canvas) {
        if (!view_state_.pointer_inside || active_confirm_kind() != "" ||
            model_menu_open_ || permission_menu_open_ ||
            session_context_menu_open_ || pending_question_ ||
            approval_command_) {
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

void App::select_model_settings(std::string model, std::string effort) {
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

void App::draw_account_panel(libliui::ui::Canvas &canvas) {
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
        (void)draw_tracked_button(canvas, account_action_rect(),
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
        (void)draw_tracked_button(canvas, kimi_key_save_rect(),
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
            (void)draw_tracked_button(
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
        (void)draw_tracked_button(canvas, web_chat_button_rect(), wc_btn);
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
                (void)draw_tracked_button(
                    canvas, workspace_pick_rect(), pick);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 250.0f,
                    "默认 ~/jing；修改后会切换 Agent 的工作目录。",
                    TextRole::caption, ThemeColor::text_dim);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 312.0f,
                    "外观主题", TextRole::label, ThemeColor::text_dim);
                const std::string mode_key =
                    session_store
                        ? session_store->app_setting("theme_mode")
                              .value_or("system")
                        : std::string("system");
                const char *labels[3] = {"跟随系统", "浅色", "深色"};
                const char *keys[3] = {"system", "light", "dark"};
                for (int i = 0; i < 3; ++i) {
                    libliui::ui::ButtonDesc mb;
                    mb.label = labels[i];
                    mb.kind = (mode_key == keys[i])
                                  ? libliui::ui::ButtonKind::tonal
                                  : libliui::ui::ButtonKind::secondary;
                    mb.height = 36.0f;
                    (void)draw_tracked_button(
                        canvas, theme_mode_button_rect(i), mb);
                }
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 398.0f,
                    "可跟随桌面亮暗；在状态目录 theme.ini 中可自定义颜色与圆角",
                    TextRole::caption, ThemeColor::text_dim);
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 424.0f,
                    "思考过程折叠策略", TextRole::label,
                    ThemeColor::text_dim);
                const char *fold_labels[2] = {"完成后折叠", "保持展开"};
                for (int fi = 0; fi < 2; ++fi) {
                    const bool selected =
                        (fi == 0) == view_state_.reasoning_auto_fold;
                    libliui::ui::ButtonDesc fb;
                    fb.label = fold_labels[fi];
                    fb.kind = selected ? libliui::ui::ButtonKind::tonal
                                       : libliui::ui::ButtonKind::secondary;
                    fb.height = 36.0f;
                    (void)draw_tracked_button(
                        canvas, reasoning_fold_button_rect(fi), fb);
                }
                (void)canvas.draw_text(
                    panel.x + 24.0f, panel.y + 496.0f,
                    "流式思考始终展开；完成后可自动收起为卡片或保持展开",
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
                    (void)draw_tracked_button(canvas, rect, desc);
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
                (void)draw_tracked_button(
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
                (void)draw_tracked_button(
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
                    (void)draw_tracked_button(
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
                        (void)draw_tracked_button(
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
                (void)draw_tracked_button(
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
                (void)draw_tracked_button(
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
                (void)draw_tracked_button(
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
                (void)draw_tracked_button(
                    canvas, recovery_export_rect(),
                    export_offline);
                break;
            }
        }
        libliui::ui::ButtonDesc close;
        close.label = "关闭";
        close.kind = libliui::ui::ButtonKind::secondary;
        close.height = 40.0f;
        (void)draw_tracked_button(canvas, account_close_rect(),
                                       close);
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
        view_state_.confirm_dialog_focus = 0;
        view_state_.focused_control_id = "jing.session_delete_confirm.ok";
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
    }

void App::refresh_operations_snapshot() {
        operations_snapshot_.clear();
        if (!session_store) {
            return;
        }
        operations_snapshot_ =
            session_store->search_operations("", "", 0, 0, 20);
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
    }

} // namespace jing::app
