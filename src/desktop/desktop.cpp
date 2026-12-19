#include "libliui/desktop/desktop.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <systemd/sd-bus.h>
#include <unistd.h>

struct libliui_desktop_session {
    std::atomic<bool> closing{false};
    std::atomic<std::uint32_t> state{LIBLIUI_DESKTOP_SESSION_OPENING};
    std::atomic<std::uint32_t> granted{0};
    mutable std::mutex error_mutex;
    std::string error;
    std::uint32_t requested = 0;
    std::uint32_t source_types = 0;
    std::uint32_t cursor_mode = 0;
    std::uint32_t persist_mode = 0;
    std::string parent_window;
    std::string restore_token;
    libliui_desktop_state_fn state_changed = nullptr;
    void *state_userdata = nullptr;
    std::thread worker;
    std::string sender_name;
    sd_bus *bus = nullptr;
    sd_bus_slot *session_slot = nullptr;
    std::string session_path;
    std::string active_request_path;
    bool session_closed = false;
};

namespace {

constexpr const char *portal_service = "org.freedesktop.portal.Desktop";
constexpr const char *portal_path = "/org/freedesktop/portal/desktop";
constexpr const char *request_interface = "org.freedesktop.portal.Request";
constexpr const char *session_interface = "org.freedesktop.portal.Session";
constexpr const char *remote_desktop_interface =
    "org.freedesktop.portal.RemoteDesktop";
constexpr const char *screen_cast_interface =
    "org.freedesktop.portal.ScreenCast";

struct PortalResults {
    std::string session_handle;
    std::uint32_t devices = 0;
    bool has_devices = false;
    std::size_t streams = 0;
    bool has_streams = false;
};

struct RequestWait {
    bool received = false;
    std::uint32_t response = 2;
    PortalResults results;
};

enum class InvokeResult {
    ok,
    cancelled,
    closed,
    error,
};

std::atomic<std::uint64_t> next_token{1};

std::string make_token(const char *tag) {
    const std::uint64_t value = next_token.fetch_add(1);
    return std::string("libliui_") + tag + "_" +
           std::to_string(static_cast<long long>(::getpid())) + "_" +
           std::to_string(value);
}

std::string bus_sender_component(sd_bus *bus) {
    const char *unique = nullptr;
    if (bus == nullptr || sd_bus_get_unique_name(bus, &unique) < 0 ||
        unique == nullptr) {
        return {};
    }
    std::string result(unique);
    if (!result.empty() && result.front() == ':') {
        result.erase(result.begin());
    }
    for (char &character : result) {
        if (character == '.') {
            character = '_';
        }
    }
    return result;
}

std::string request_path(const std::string &sender,
                         const std::string &token) {
    return "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
}

std::string session_path(const std::string &sender,
                         const std::string &token) {
    return "/org/freedesktop/portal/desktop/session/" + sender + "/" + token;
}

std::string dbus_failure(const sd_bus_error &error, int result) {
    if (error.message != nullptr && error.message[0] != '\0') {
        return error.message;
    }
    if (error.name != nullptr && error.name[0] != '\0') {
        return error.name;
    }
    return std::strerror(-result);
}

int parse_results(sd_bus_message *message, PortalResults &results) {
    int result = sd_bus_message_enter_container(message, 'a', "{sv}");
    if (result < 0) {
        return result;
    }
    for (;;) {
        result = sd_bus_message_enter_container(message, 'e', "sv");
        if (result < 0) {
            return result;
        }
        if (result == 0) {
            break;
        }
        const char *key = nullptr;
        result = sd_bus_message_read(message, "s", &key);
        if (result < 0) {
            return result;
        }
        result = sd_bus_message_enter_container(message, 'v', nullptr);
        if (result < 0) {
            return result;
        }
        char type = 0;
        const char *contents = nullptr;
        result = sd_bus_message_peek_type(message, &type, &contents);
        if (result < 0) {
            return result;
        }
        if (type == 's' && key != nullptr &&
            std::string_view(key) == "session_handle") {
            const char *value = nullptr;
            result = sd_bus_message_read_basic(message, 's', &value);
            if (result < 0) {
                return result;
            }
            results.session_handle = value != nullptr ? value : "";
        } else if (type == 'u' && key != nullptr &&
                   std::string_view(key) == "devices") {
            std::uint32_t value = 0;
            result = sd_bus_message_read_basic(message, 'u', &value);
            if (result < 0) {
                return result;
            }
            results.devices = value;
            results.has_devices = true;
        } else if (type == 'a' && contents != nullptr &&
                   std::string_view(contents) == "(ua{sv})") {
            result =
                sd_bus_message_enter_container(message, 'a', contents);
            if (result < 0) {
                return result;
            }
            std::size_t count = 0;
            while (sd_bus_message_at_end(message, 0) == 0) {
                result = sd_bus_message_skip(message, contents);
                if (result < 0) {
                    return result;
                }
                ++count;
            }
            result = sd_bus_message_exit_container(message);
            if (result < 0) {
                return result;
            }
            if (key != nullptr && std::string_view(key) == "streams") {
                results.streams = count;
                results.has_streams = true;
            }
        } else {
            std::string signature;
            signature.push_back(type);
            if (contents != nullptr) {
                signature += contents;
            }
            result = sd_bus_message_skip(message, signature.c_str());
            if (result < 0) {
                return result;
            }
        }
        result = sd_bus_message_exit_container(message);
        if (result < 0) {
            return result;
        }
        result = sd_bus_message_exit_container(message);
        if (result < 0) {
            return result;
        }
    }
    return sd_bus_message_exit_container(message);
}

int LIBLIUI_CALL on_request_response(sd_bus_message *message, void *userdata,
                                     sd_bus_error *) {
    auto *wait = static_cast<RequestWait *>(userdata);
    if (wait == nullptr) {
        return 0;
    }
    std::uint32_t response = 2;
    if (sd_bus_message_read(message, "u", &response) < 0) {
        wait->received = true;
        wait->response = 2;
        return 0;
    }
    PortalResults results;
    if (parse_results(message, results) < 0) {
        wait->received = true;
        wait->response = 2;
        return 0;
    }
    wait->response = response;
    wait->results = std::move(results);
    wait->received = true;
    return 0;
}

int LIBLIUI_CALL on_session_closed(sd_bus_message *, void *userdata,
                                   sd_bus_error *) {
    auto *session = static_cast<libliui_desktop_session *>(userdata);
    if (session != nullptr) {
        session->session_closed = true;
    }
    return 0;
}

void set_error(libliui_desktop_session *session, std::string message) {
    std::lock_guard lock(session->error_mutex);
    session->error = std::move(message);
}

void publish_state(libliui_desktop_session *session,
                   libliui_desktop_session_state state,
                   std::uint32_t granted = 0) {
    session->granted.store(granted);
    session->state.store(static_cast<std::uint32_t>(state));
    if (session->state_changed != nullptr) {
        session->state_changed(session->state_userdata,
                               static_cast<std::uint32_t>(state), granted);
    }
}

int append_string_option(sd_bus_message *message, const char *key,
                         const std::string &value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "s", key);
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_open_container(message, 'v', "s");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "s", value.c_str());
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_close_container(message);
    if (result < 0) {
        return result;
    }
    return sd_bus_message_close_container(message);
}

int append_u32_option(sd_bus_message *message, const char *key,
                      std::uint32_t value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "s", key);
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_open_container(message, 'v', "u");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "u", value);
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_close_container(message);
    if (result < 0) {
        return result;
    }
    return sd_bus_message_close_container(message);
}

int append_bool_option(sd_bus_message *message, const char *key,
                       bool value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "s", key);
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_open_container(message, 'v', "b");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "b", value ? 1 : 0);
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_close_container(message);
    if (result < 0) {
        return result;
    }
    return sd_bus_message_close_container(message);
}

int prepare_options(sd_bus_message *message) {
    return sd_bus_message_open_container(message, 'a', "{sv}");
}

int finish_options(sd_bus_message *message) {
    return sd_bus_message_close_container(message);
}

InvokeResult invoke_request(libliui_desktop_session *session,
                            sd_bus_message *message,
                            const std::string &request_token,
                            RequestWait &wait, std::string &error) {
    const std::string expected_path =
        request_path(session->sender_name, request_token);
    sd_bus_slot *slot = nullptr;
    int result = sd_bus_match_signal(
        session->bus, &slot, portal_service, expected_path.c_str(),
        request_interface, "Response", &on_request_response, &wait);
    if (result < 0) {
        error = "无法订阅 portal Request.Response: " +
                std::string(std::strerror(-result));
        return InvokeResult::error;
    }
    session->active_request_path = expected_path;
    sd_bus_error bus_error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    result = sd_bus_call(session->bus, message, 5'000'000, &bus_error,
                         &reply);
    if (result < 0) {
        error = "portal 调用失败: " + dbus_failure(bus_error, result);
        sd_bus_error_free(&bus_error);
        sd_bus_slot_unref(slot);
        session->active_request_path.clear();
        return InvokeResult::error;
    }
    sd_bus_error_free(&bus_error);
    const char *returned_path = nullptr;
    result = sd_bus_message_read(reply, "o", &returned_path);
    sd_bus_message_unref(reply);
    if (result < 0 || returned_path == nullptr ||
        expected_path != returned_path) {
        error = "portal 返回了预期的 Request 对象路径之外的路径";
        sd_bus_slot_unref(slot);
        session->active_request_path.clear();
        return InvokeResult::error;
    }
    while (!wait.received && !session->closing.load()) {
        result = sd_bus_process(session->bus, nullptr);
        if (result < 0) {
            error = "portal D-Bus 处理失败: " +
                    std::string(std::strerror(-result));
            sd_bus_slot_unref(slot);
            session->active_request_path.clear();
            return InvokeResult::error;
        }
        if (result == 0) {
            result = sd_bus_wait(session->bus, 50'000);
            if (result < 0 && result != -EINTR) {
                error = "等待 portal 响应失败: " +
                        std::string(std::strerror(-result));
                sd_bus_slot_unref(slot);
                session->active_request_path.clear();
                return InvokeResult::error;
            }
        }
    }
    sd_bus_slot_unref(slot);
    session->active_request_path.clear();
    if (session->closing.load()) {
        return InvokeResult::closed;
    }
    if (wait.response == 1) {
        return InvokeResult::cancelled;
    }
    if (wait.response != 0) {
        error = "portal 请求被拒绝或结束（response=" +
                std::to_string(wait.response) + "）";
        return InvokeResult::error;
    }
    return InvokeResult::ok;
}

sd_bus_message *new_portal_call(libliui_desktop_session *session,
                                const char *interface_name,
                                const char *method_name) {
    sd_bus_message *message = nullptr;
    if (sd_bus_message_new_method_call(
            session->bus, &message, portal_service, portal_path,
            interface_name, method_name) < 0) {
        return nullptr;
    }
    return message;
}

InvokeResult create_session(libliui_desktop_session *session,
                            bool want_input, std::string &error) {
    const char *interface_name =
        want_input ? remote_desktop_interface : screen_cast_interface;
    sd_bus_message *message =
        new_portal_call(session, interface_name, "CreateSession");
    if (message == nullptr) {
        error = "创建 portal CreateSession 消息失败";
        return InvokeResult::error;
    }
    const std::string request_token = make_token("req");
    const std::string session_token = make_token("session");
    std::string expected_session_path =
        session_path(session->sender_name, session_token);
    int result = prepare_options(message);
    if (result >= 0) {
        result = append_string_option(message, "handle_token",
                                      request_token);
    }
    if (result >= 0) {
        result = append_string_option(message, "session_handle_token",
                                      session_token);
    }
    if (result >= 0) {
        result = finish_options(message);
    }
    if (result < 0) {
        sd_bus_message_unref(message);
        error = "构造 CreateSession 参数失败";
        return InvokeResult::error;
    }
    if (sd_bus_match_signal(
            session->bus, &session->session_slot, portal_service,
            expected_session_path.c_str(), session_interface, "Closed",
            &on_session_closed, session) < 0) {
        sd_bus_message_unref(message);
        error = "无法订阅 portal Session.Closed";
        return InvokeResult::error;
    }
    RequestWait wait;
    const InvokeResult invoked =
        invoke_request(session, message, request_token, wait, error);
    sd_bus_message_unref(message);
    if (invoked != InvokeResult::ok) {
        return invoked;
    }
    session->session_path = wait.results.session_handle.empty()
                                ? expected_session_path
                                : wait.results.session_handle;
    if (session->session_path != expected_session_path) {
        sd_bus_slot_unref(session->session_slot);
        session->session_slot = nullptr;
        if (sd_bus_match_signal(
                session->bus, &session->session_slot, portal_service,
                session->session_path.c_str(), session_interface, "Closed",
                &on_session_closed, session) < 0) {
            error = "无法订阅 portal Session.Closed";
            return InvokeResult::error;
        }
    }
    return InvokeResult::ok;
}

InvokeResult select_devices(libliui_desktop_session *session,
                            std::uint32_t device_types,
                            std::string &error) {
    sd_bus_message *message =
        new_portal_call(session, remote_desktop_interface, "SelectDevices");
    if (message == nullptr) {
        error = "创建 portal SelectDevices 消息失败";
        return InvokeResult::error;
    }
    const std::string token = make_token("req");
    int result = sd_bus_message_append(message, "o",
                                       session->session_path.c_str());
    if (result >= 0) {
        result = prepare_options(message);
    }
    if (result >= 0) {
        result = append_string_option(message, "handle_token", token);
    }
    if (result >= 0) {
        result = append_u32_option(message, "types", device_types);
    }
    if (result >= 0 && session->persist_mode != 0) {
        result = append_u32_option(message, "persist_mode",
                                   session->persist_mode);
    }
    if (result >= 0 && !session->restore_token.empty()) {
        result = append_string_option(message, "restore_token",
                                      session->restore_token);
    }
    if (result >= 0) {
        result = finish_options(message);
    }
    if (result < 0) {
        sd_bus_message_unref(message);
        error = "构造 SelectDevices 参数失败";
        return InvokeResult::error;
    }
    RequestWait wait;
    const InvokeResult invoked =
        invoke_request(session, message, token, wait, error);
    sd_bus_message_unref(message);
    return invoked;
}

InvokeResult select_sources(libliui_desktop_session *session,
                            std::string &error) {
    sd_bus_message *message =
        new_portal_call(session, screen_cast_interface, "SelectSources");
    if (message == nullptr) {
        error = "创建 portal SelectSources 消息失败";
        return InvokeResult::error;
    }
    const std::string token = make_token("req");
    int result = sd_bus_message_append(message, "o",
                                       session->session_path.c_str());
    if (result >= 0) {
        result = prepare_options(message);
    }
    if (result >= 0) {
        result = append_string_option(message, "handle_token", token);
    }
    if (result >= 0) {
        result = append_u32_option(message, "types",
                                   session->source_types == 0
                                       ? LIBLIUI_DESKTOP_SOURCE_MONITOR
                                       : session->source_types);
    }
    if (result >= 0) {
        result = append_bool_option(message, "multiple", false);
    }
    if (result >= 0) {
        result = append_u32_option(message, "cursor_mode",
                                   session->cursor_mode == 0
                                       ? LIBLIUI_DESKTOP_CURSOR_HIDDEN
                                       : session->cursor_mode);
    }
    if (result >= 0) {
        result = finish_options(message);
    }
    if (result < 0) {
        sd_bus_message_unref(message);
        error = "构造 SelectSources 参数失败";
        return InvokeResult::error;
    }
    RequestWait wait;
    const InvokeResult invoked =
        invoke_request(session, message, token, wait, error);
    sd_bus_message_unref(message);
    return invoked;
}

InvokeResult start_session(libliui_desktop_session *session,
                           bool want_input, PortalResults &results,
                           std::string &error) {
    const char *interface_name =
        want_input ? remote_desktop_interface : screen_cast_interface;
    sd_bus_message *message =
        new_portal_call(session, interface_name, "Start");
    if (message == nullptr) {
        error = "创建 portal Start 消息失败";
        return InvokeResult::error;
    }
    const std::string token = make_token("req");
    int result = sd_bus_message_append(message, "o",
                                       session->session_path.c_str());
    if (result >= 0) {
        result = sd_bus_message_append(message, "s",
                                       session->parent_window.c_str());
    }
    if (result >= 0) {
        result = prepare_options(message);
    }
    if (result >= 0) {
        result = append_string_option(message, "handle_token", token);
    }
    if (result >= 0) {
        result = finish_options(message);
    }
    if (result < 0) {
        sd_bus_message_unref(message);
        error = "构造 Start 参数失败";
        return InvokeResult::error;
    }
    RequestWait wait;
    const InvokeResult invoked =
        invoke_request(session, message, token, wait, error);
    sd_bus_message_unref(message);
    if (invoked == InvokeResult::ok) {
        results = std::move(wait.results);
    }
    return invoked;
}

void close_portal_session(libliui_desktop_session *session) {
    if (session->bus == nullptr || session->session_path.empty() ||
        session->session_closed) {
        return;
    }
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    (void)sd_bus_call_method(
        session->bus, portal_service, session->session_path.c_str(),
        session_interface, "Close", &error, &reply, "");
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
}

void worker_main(libliui_desktop_session *session) {
    if (sd_bus_open_user(&session->bus) < 0 || session->bus == nullptr) {
        set_error(session, "无法连接用户 D-Bus 会话");
        publish_state(session, LIBLIUI_DESKTOP_SESSION_ERROR);
        return;
    }
    (void)sd_bus_set_method_call_timeout(session->bus, 5'000'000);
    session->sender_name = bus_sender_component(session->bus);
    if (session->sender_name.empty()) {
        set_error(session, "无法取得 D-Bus 唯一名称");
        publish_state(session, LIBLIUI_DESKTOP_SESSION_ERROR);
        sd_bus_flush_close_unref(session->bus);
        session->bus = nullptr;
        return;
    }
    const bool want_capture =
        (session->requested & LIBLIUI_DESKTOP_CAPTURE) != 0;
    const bool want_input = (session->requested &
                             (LIBLIUI_DESKTOP_INPUT_POINTER |
                              LIBLIUI_DESKTOP_INPUT_KEYBOARD |
                              LIBLIUI_DESKTOP_INPUT_TOUCH)) != 0;
    std::string error;
    InvokeResult result = create_session(session, want_input, error);
    if (result != InvokeResult::ok) {
        if (result == InvokeResult::cancelled) {
            publish_state(session, LIBLIUI_DESKTOP_SESSION_CANCELLED);
        } else if (result == InvokeResult::closed) {
            publish_state(session, LIBLIUI_DESKTOP_SESSION_CLOSED);
        } else {
            set_error(session, error);
            publish_state(session, LIBLIUI_DESKTOP_SESSION_ERROR);
        }
        if (result == InvokeResult::error) {
            close_portal_session(session);
        }
        if (session->session_slot != nullptr) {
            sd_bus_slot_unref(session->session_slot);
            session->session_slot = nullptr;
        }
        sd_bus_flush_close_unref(session->bus);
        session->bus = nullptr;
        return;
    }
    std::uint32_t device_types = 0;
    if (want_input) {
        if ((session->requested & LIBLIUI_DESKTOP_INPUT_KEYBOARD) != 0) {
            device_types |= 1u;
        }
        if ((session->requested & LIBLIUI_DESKTOP_INPUT_POINTER) != 0) {
            device_types |= 2u;
        }
        if ((session->requested & LIBLIUI_DESKTOP_INPUT_TOUCH) != 0) {
            device_types |= 4u;
        }
        result = select_devices(session, device_types, error);
        if (result != InvokeResult::ok) {
            goto cleanup;
        }
    }
    if (want_capture) {
        result = select_sources(session, error);
        if (result != InvokeResult::ok) {
            goto cleanup;
        }
    }
    {
        PortalResults results;
        result = start_session(session, want_input, results, error);
        if (result != InvokeResult::ok) {
            goto cleanup;
        }
        std::uint32_t granted = 0;
        if (want_capture && results.has_streams && results.streams > 0) {
            granted |= LIBLIUI_DESKTOP_CAPTURE;
        }
        if (want_input && results.has_devices) {
            if (device_types & 1u &&
                (results.devices & 1u) != 0) {
                granted |= LIBLIUI_DESKTOP_INPUT_KEYBOARD;
            }
            if (device_types & 2u &&
                (results.devices & 2u) != 0) {
                granted |= LIBLIUI_DESKTOP_INPUT_POINTER;
            }
            if (device_types & 4u &&
                (results.devices & 4u) != 0) {
                granted |= LIBLIUI_DESKTOP_INPUT_TOUCH;
            }
        }
        if (granted != (session->requested & (LIBLIUI_DESKTOP_CAPTURE |
                                              LIBLIUI_DESKTOP_INPUT_POINTER |
                                              LIBLIUI_DESKTOP_INPUT_KEYBOARD |
                                              LIBLIUI_DESKTOP_INPUT_TOUCH))) {
            set_error(session, "用户未授予请求的全部屏幕/键鼠控制权限");
            publish_state(session, LIBLIUI_DESKTOP_SESSION_ERROR);
            goto cleanup;
        }
        publish_state(session, LIBLIUI_DESKTOP_SESSION_READY, granted);
        while (!session->closing.load() && !session->session_closed) {
            const int processed = sd_bus_process(session->bus, nullptr);
            if (processed < 0) {
                set_error(session, "portal 会话连接失败");
                publish_state(session, LIBLIUI_DESKTOP_SESSION_ERROR);
                break;
            }
            if (processed == 0) {
                const int waited = sd_bus_wait(session->bus, 50'000);
                if (waited < 0 && waited != -EINTR) {
                    set_error(session, "等待 portal 会话事件失败");
                    publish_state(session, LIBLIUI_DESKTOP_SESSION_ERROR);
                    break;
                }
            }
        }
        if (session->closing.load()) {
            publish_state(session, LIBLIUI_DESKTOP_SESSION_CLOSED);
        } else if (session->session_closed) {
            set_error(session, "portal 会话已关闭");
            publish_state(session, LIBLIUI_DESKTOP_SESSION_CLOSED);
        }
    }
cleanup:
    if (!session->session_path.empty()) {
        close_portal_session(session);
    }
    if (result != InvokeResult::ok && result != InvokeResult::closed &&
        result != InvokeResult::cancelled) {
        set_error(session, error);
        publish_state(session, LIBLIUI_DESKTOP_SESSION_ERROR);
    } else if (result == InvokeResult::cancelled) {
        publish_state(session, LIBLIUI_DESKTOP_SESSION_CANCELLED);
    } else if (result == InvokeResult::closed) {
        publish_state(session, LIBLIUI_DESKTOP_SESSION_CLOSED);
    }
    if (session->session_slot != nullptr) {
        sd_bus_slot_unref(session->session_slot);
        session->session_slot = nullptr;
    }
    if (session->bus != nullptr) {
        sd_bus_flush_close_unref(session->bus);
        session->bus = nullptr;
    }
}

} // namespace

extern "C" libliui_result
libliui_desktop_session_open(const libliui_desktop_open_options *options,
                             libliui_desktop_session **out_session) {
    if (out_session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_session = nullptr;
    if (options == nullptr ||
        options->struct_size < sizeof(libliui_desktop_open_options)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    constexpr std::uint32_t known_capabilities =
        LIBLIUI_DESKTOP_CAPTURE | LIBLIUI_DESKTOP_INPUT_POINTER |
        LIBLIUI_DESKTOP_INPUT_KEYBOARD | LIBLIUI_DESKTOP_INPUT_TOUCH;
    if (options->capabilities == 0 ||
        (options->capabilities & ~known_capabilities) != 0 ||
        options->persist_mode > 2 ||
        (options->source_types &
         ~(LIBLIUI_DESKTOP_SOURCE_MONITOR |
           LIBLIUI_DESKTOP_SOURCE_WINDOW |
           LIBLIUI_DESKTOP_SOURCE_VIRTUAL)) != 0 ||
        (options->cursor_mode &
         ~(LIBLIUI_DESKTOP_CURSOR_HIDDEN |
           LIBLIUI_DESKTOP_CURSOR_EMBEDDED |
           LIBLIUI_DESKTOP_CURSOR_METADATA)) != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    auto *session = new (std::nothrow) libliui_desktop_session();
    if (session == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    session->requested = options->capabilities;
    session->source_types = options->source_types;
    session->cursor_mode = options->cursor_mode;
    session->persist_mode = options->persist_mode;
    if (options->parent_window != nullptr) {
        session->parent_window = options->parent_window;
    }
    if (options->restore_token != nullptr) {
        session->restore_token = options->restore_token;
    }
    session->state_changed = options->state_changed;
    session->state_userdata = options->state_userdata;
    try {
        session->worker =
            std::thread([session] { worker_main(session); });
    } catch (...) {
        delete session;
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    *out_session = session;
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_desktop_session_close(libliui_desktop_session *session) {
    if (session == nullptr) {
        return;
    }
    session->closing.store(true);
    if (session->worker.joinable()) {
        session->worker.join();
    }
    delete session;
}

extern "C" libliui_desktop_session_state
libliui_desktop_session_get_state(const libliui_desktop_session *session) {
    if (session == nullptr) {
        return LIBLIUI_DESKTOP_SESSION_CLOSED;
    }
    return static_cast<libliui_desktop_session_state>(
        session->state.load());
}

extern "C" std::uint32_t
libliui_desktop_session_granted_capabilities(
    const libliui_desktop_session *session) {
    return session == nullptr ? 0u : session->granted.load();
}

extern "C" libliui_result
libliui_desktop_session_error(const libliui_desktop_session *session,
                              char *buffer, std::uint32_t buffer_size) {
    if (session == nullptr || buffer == nullptr || buffer_size == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::lock_guard lock(session->error_mutex);
    const std::size_t size =
        std::min<std::size_t>(session->error.size(), buffer_size - 1);
    std::memcpy(buffer, session->error.data(), size);
    buffer[size] = '\0';
    return LIBLIUI_RESULT_OK;
}
