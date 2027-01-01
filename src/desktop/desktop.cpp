#include "libliui/desktop/desktop.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <libei.h>
#include <linux/input-event-codes.h>
#include <nlohmann/json.hpp>
#include "core/png.hpp"
#include <pipewire/context.h>
#include <pipewire/core.h>
#include <pipewire/pipewire.h>
#include <pipewire/properties.h>
#include <pipewire/stream.h>
#include <pipewire/thread-loop.h>
#include <spa/param/video/format-utils.h>
#include <spa/param/video/raw-utils.h>
#include <spa/pod/builder.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-bus-vtable.h>
#include <turbojpeg.h>
#include <tesseract/capi.h>
#include <unistd.h>

struct DesktopFrameData {
    libliui_desktop_frame_info info{};
    std::vector<std::uint8_t> pixels;
};

struct libliui_desktop_frame {
    std::shared_ptr<const DesktopFrameData> data;
};

enum class DesktopInputKind {
    pointer_absolute,
    pointer_relative,
    button,
    scroll,
    scroll_stop,
    keycode,
    text,
    touch,
};

struct DesktopInputEvent {
    DesktopInputKind kind = DesktopInputKind::pointer_relative;
    std::uint32_t stream_index = 0;
    double x = 0.0;
    double y = 0.0;
    std::uint32_t code = 0;
    bool pressed = false;
    std::uint32_t touch_phase = 0;
    std::string text;
};

struct DesktopStream {
    std::uint32_t stream_index = 0;
    std::uint32_t node_id = 0;
    std::uint32_t source_type = 0;
    bool has_source_type = false;
    std::string mapping_id;
    std::uint32_t logical_width = 0;
    std::uint32_t logical_height = 0;
};

struct DesktopTouch {
    ei_touch *touch = nullptr;
    ei_device *device = nullptr;
};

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
    mutable std::mutex stream_mutex;
    std::vector<DesktopStream> streams;
    std::mutex frame_mutex;
    std::condition_variable frame_cv;
    std::atomic<int> active_waits{0};
    std::mutex waits_mu;
    std::condition_variable waits_cv;
    std::shared_ptr<const DesktopFrameData> latest_frame;
    std::uint64_t next_frame_seq = 1;
    std::atomic<bool> capture_started{false};
    std::atomic<bool> capture_ready{false};
    mutable std::mutex capture_mutex;
    std::string capture_error;
    pw_thread_loop *pw_loop = nullptr;
    pw_context *pw_context = nullptr;
    pw_core *pw_core = nullptr;
    pw_stream *pw_stream = nullptr;
    spa_hook capture_listener{};
    bool pw_thread_started = false;
    std::uint32_t capture_width = 0;
    std::uint32_t capture_height = 0;
    enum spa_video_format capture_format = SPA_VIDEO_FORMAT_UNKNOWN;
    std::atomic<bool> eis_active{false};
    std::atomic<std::uint32_t> input_ready_bits{0};
    std::uint64_t eis_last_frame_timestamp = 0;
    std::atomic<bool> eis_stop{false};
    std::mutex eis_mutex;
    std::deque<DesktopInputEvent> input_queue;
    ei *eis = nullptr;
    std::thread eis_thread;
    std::vector<ei_device *> pointer_devices;
    std::vector<ei_device *> pointer_absolute_devices;
    std::vector<ei_device *> button_devices;
    std::vector<ei_device *> keyboard_devices;
    std::vector<ei_device *> text_devices;
    std::vector<ei_device *> scroll_devices;
    std::vector<ei_device *> touch_devices;
    std::unordered_map<std::uint32_t, DesktopTouch> touches;
    std::unordered_set<ei_device *> ready_devices;
    std::mutex mapping_mutex;
    std::unordered_set<std::string> ready_mappings;
    std::atomic<bool> text_ready{false};
    std::unordered_map<ei_device *, std::uint32_t> emulating_sequence;
    std::string input_error;
};

namespace {
struct DesktopSessionWaitGuard {
    libliui_desktop_session *s;
    explicit DesktopSessionWaitGuard(libliui_desktop_session *session) : s(session) {
        if (s) s->active_waits.fetch_add(1, std::memory_order_acq_rel);
    }
    ~DesktopSessionWaitGuard() {
        if (s && s->active_waits.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            std::lock_guard<std::mutex> lk(s->waits_mu);
            s->waits_cv.notify_all();
        }
    }
};
} // namespace


namespace {

constexpr const char *portal_service = "org.freedesktop.portal.Desktop";
constexpr const char *portal_path = "/org/freedesktop/portal/desktop";
constexpr const char *request_interface = "org.freedesktop.portal.Request";
constexpr const char *session_interface = "org.freedesktop.portal.Session";
constexpr const char *remote_desktop_interface =
    "org.freedesktop.portal.RemoteDesktop";
constexpr const char *screen_cast_interface =
    "org.freedesktop.portal.ScreenCast";
constexpr const char *portal_registry_interface =
    "org.freedesktop.host.portal.Registry";
constexpr const char *portal_host_app_id = "libliui-jing";

struct PortalResults {
    std::string session_handle;
    std::uint32_t devices = 0;
    bool has_devices = false;
    std::size_t streams = 0;
    bool has_streams = false;
    std::vector<DesktopStream> stream_info;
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

using Json = nlohmann::json;

constexpr std::uint32_t probe_success_ttl_ms = 300'000;
constexpr std::uint32_t probe_failure_ttl_ms = 30'000;

std::string environment_value(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr ? value : "";
}

std::string probe_environment_key() {
    return environment_value("XDG_SESSION_TYPE") + "\n" +
           environment_value("XDG_CURRENT_DESKTOP") + "\n" +
           environment_value("XDG_SESSION_DESKTOP") + "\n" +
           environment_value("WAYLAND_DISPLAY") + "\n" +
           environment_value("KDE_SESSION_VERSION");
}

bool read_portal_u32(sd_bus *bus, const char *interface,
                     const char *property, std::uint32_t &value) {
    if (bus == nullptr) {
        return false;
    }
    sd_bus_error error = SD_BUS_ERROR_NULL;
    std::uint32_t read = 0;
    const int result = sd_bus_get_property_trivial(
        bus, portal_service, portal_path, interface, property, &error, 'u',
        &read);
    sd_bus_error_free(&error);
    if (result < 0) {
        return false;
    }
    value = read;
    return true;
}

std::string support_information_value(const std::string &text,
                                      std::string_view label) {
    const auto position = text.find(label);
    if (position == std::string::npos) {
        return {};
    }
    std::size_t begin = position + label.size();
    while (begin < text.size() &&
           (text[begin] == ' ' || text[begin] == '\t')) {
        ++begin;
    }
    std::size_t end = text.find('\n', begin);
    if (end == std::string::npos) {
        end = text.size();
    }
    while (end > begin &&
           (text[end - 1] == '\r' || text[end - 1] == ' ' ||
            text[end - 1] == '\t')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

bool read_kwin(sd_bus *bus, std::string &version, std::string &mode) {
    if (bus == nullptr) {
        return false;
    }
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int result = sd_bus_call_method(
        bus, "org.kde.KWin", "/KWin", "org.kde.KWin",
        "supportInformation", &error, &reply, nullptr);
    sd_bus_error_free(&error);
    if (result < 0 || reply == nullptr) {
        if (reply != nullptr) {
            sd_bus_message_unref(reply);
        }
        return false;
    }
    const char *text = nullptr;
    const int read = sd_bus_message_read(reply, "s", &text);
    sd_bus_message_unref(reply);
    if (read < 0 || text == nullptr) {
        return false;
    }
    const std::string information(text);
    version = support_information_value(information, "KWin version:");
    mode = support_information_value(information, "Operation Mode:");
    return !version.empty();
}

Json type_names(std::uint32_t bits,
                const std::vector<std::pair<std::uint32_t, const char *>>
                    &names) {
    Json result = Json::array();
    for (const auto &[flag, name] : names) {
        if ((bits & flag) != 0) {
            result.push_back(name);
        }
    }
    return result;
}

Json build_probe_report() {
    std::uint32_t screen_cast_version = 0;
    std::uint32_t source_types = 0;
    std::uint32_t cursor_modes = 0;
    std::uint32_t remote_desktop_version = 0;
    std::uint32_t device_types = 0;
    bool screen_cast = false;
    bool remote_desktop = false;
    bool kwin = false;
    std::string kwin_version;
    std::string kwin_mode;

    sd_bus *bus = nullptr;
    if (sd_bus_open_user(&bus) >= 0 && bus != nullptr) {
        (void)sd_bus_set_method_call_timeout(bus, 500'000);
        screen_cast = read_portal_u32(bus, screen_cast_interface,
                                      "version", screen_cast_version);
        if (screen_cast) {
            (void)read_portal_u32(bus, screen_cast_interface,
                                  "AvailableSourceTypes", source_types);
            (void)read_portal_u32(bus, screen_cast_interface,
                                  "AvailableCursorModes", cursor_modes);
        }
        remote_desktop = read_portal_u32(
            bus, remote_desktop_interface, "version",
            remote_desktop_version);
        if (remote_desktop) {
            (void)read_portal_u32(bus, remote_desktop_interface,
                                  "AvailableDeviceTypes",
                                  device_types);
        }
        kwin = read_kwin(bus, kwin_version, kwin_mode);
        sd_bus_flush_close_unref(bus);
    }

    const bool portal_available = screen_cast || remote_desktop;
    const bool capture_protocol = screen_cast && screen_cast_version > 0;
    const bool eis_protocol =
        remote_desktop && remote_desktop_version >= 2;
    Json report;
    report["schema"] = 1;
    report["environment"] = {
        {"session_type", environment_value("XDG_SESSION_TYPE")},
        {"desktop", environment_value("XDG_CURRENT_DESKTOP")},
        {"wayland_display", environment_value("WAYLAND_DISPLAY")},
        {"compositor",
         {{"name", kwin ? "kwin" : "unknown"},
          {"available", kwin},
          {"version", kwin_version},
          {"mode", kwin_mode}}},
    };
    report["modalities"] = {
        {"video", true},
        {"audio", false},
    };
    report["transports"] = {
        {"cpu", true},
        {"dma_buf", false},
        {"artifact", true},
    };
    report["portal"] = {
        {"available", portal_available},
        {"screen_cast",
         {{"available", screen_cast},
          {"version", screen_cast_version},
          {"source_types",
           type_names(
               source_types,
               {{LIBLIUI_DESKTOP_SOURCE_MONITOR, "monitor"},
                {LIBLIUI_DESKTOP_SOURCE_WINDOW, "window"},
                {LIBLIUI_DESKTOP_SOURCE_VIRTUAL, "virtual"}})},
          {"cursor_modes",
           type_names(
               cursor_modes,
               {{LIBLIUI_DESKTOP_CURSOR_HIDDEN, "hidden"},
                {LIBLIUI_DESKTOP_CURSOR_EMBEDDED, "embedded"},
                {LIBLIUI_DESKTOP_CURSOR_METADATA, "metadata"}})},
          {"pipewire_remote", capture_protocol}}},
        {"remote_desktop",
         {{"available", remote_desktop},
          {"version", remote_desktop_version},
          {"device_types",
           type_names(
               device_types,
               {{1u, "keyboard"},
                {2u, "pointer"},
                {4u, "touchscreen"}})},
          {"connect_to_eis", eis_protocol}}},
    };
    report["mechanisms"] = Json::array(
        {
            {{"id", "portal_pipewire"},
             {"kind", "capture"},
             {"available", capture_protocol},
             {"implemented", true},
             {"requires_user_authorization", true},
             {"source_types",
              report["portal"]["screen_cast"]["source_types"]},
             {"cursor_modes",
              report["portal"]["screen_cast"]["cursor_modes"]},
             {"reason",
              capture_protocol
                  ? "portal PipeWire capture is implemented; "
                    "requires user authorization"
                  : "portal ScreenCast is unavailable"}},
            {{"id", "portal_eis"},
             {"kind", "input"},
             {"available", eis_protocol},
             {"implemented", true},
             {"requires_user_authorization", true},
             {"device_types",
              report["portal"]["remote_desktop"]["device_types"]},
             {"reason",
              eis_protocol
                  ? "portal EIS input is implemented; "
                    "requires user authorization"
                  : "portal RemoteDesktop EIS is unavailable"}},
            {{"id", "kwin_direct"},
             {"kind", "capture_input"},
             {"available", kwin},
             {"implemented", false},
             {"reason",
              kwin ? "compositor-private protocols are not enabled; "
                     "portal is the supported authorization path"
                   : "KWin is not active"}},
            {{"id", "kwin_windows"},
             {"kind", "windows"},
             {"available", kwin},
             {"implemented", true},
             {"reason",
              kwin ? "KWin scripting D-Bus window enumeration and "
                     "activation are implemented; geometry is logical"
                   : "KWin is not active"}},
            {{"id", "pipewire_audio"},
             {"kind", "audio"},
             {"available", false},
             {"implemented", false},
             {"reason",
              "audio capture source is not implemented"}},
            {{"id", "dma_buf"},
             {"kind", "transport"},
             {"available", false},
             {"implemented", false},
             {"reason",
              "DMA-BUF capture/transport is not implemented"}},
        });
    report["implementation"] = {
        {"capture", true},
        {"input", true},
        {"audio", false},
        {"dma_buf", false},
    };
    return report;
}

struct ProbeCache {
    std::mutex mutex;
    bool valid = false;
    std::string environment_key;
    Json report;
    std::chrono::steady_clock::time_point probed_at{};
    std::uint32_t ttl_ms = probe_success_ttl_ms;
};

ProbeCache &probe_cache() {
    static ProbeCache cache;
    return cache;
}

int parse_stream_properties(sd_bus_message *message, DesktopStream &stream) {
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
        if (key != nullptr && type == 'u' &&
            std::string_view(key) == "source_type") {
            std::uint32_t value = 0;
            result = sd_bus_message_read_basic(message, 'u', &value);
            if (result < 0) {
                return result;
            }
            stream.source_type = value;
            stream.has_source_type = true;
        } else if (key != nullptr && type == 's' &&
                   std::string_view(key) == "mapping_id") {
            const char *value = nullptr;
            result = sd_bus_message_read_basic(message, 's', &value);
            if (result < 0) {
                return result;
            }
            stream.mapping_id = value != nullptr ? value : "";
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
            std::vector<DesktopStream> stream_info;
            const bool want_streams =
                key != nullptr && std::string_view(key) == "streams";
            while (sd_bus_message_at_end(message, 0) == 0) {
                if (want_streams) {
                    result = sd_bus_message_enter_container(
                        message, 'r', "ua{sv}");
                    if (result < 0) {
                        return result;
                    }
                    std::uint32_t node = 0;
                    result = sd_bus_message_read(
                        message, "u", &node);
                    if (result < 0) {
                        return result;
                    }
                    DesktopStream stream;
                    stream.stream_index =
                        static_cast<std::uint32_t>(stream_info.size());
                    stream.node_id = node;
                    result = parse_stream_properties(message, stream);
                    if (result < 0) {
                        return result;
                    }
                    result = sd_bus_message_exit_container(message);
                    if (result < 0) {
                        return result;
                    }
                    stream_info.push_back(std::move(stream));
                } else {
                    result =
                        sd_bus_message_skip(message, contents);
                }
                if (result < 0) {
                    return result;
                }
                ++count;
            }
            result = sd_bus_message_exit_container(message);
            if (result < 0) {
                return result;
            }
            if (want_streams) {
                results.streams = count;
                results.has_streams = true;
                results.stream_info = std::move(stream_info);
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

InvokeResult open_pipewire_remote(libliui_desktop_session *session,
                                  int &out_fd, std::string &error) {
    out_fd = -1;
    sd_bus_message *message = new_portal_call(
        session, screen_cast_interface, "OpenPipeWireRemote");
    if (message == nullptr) {
        error = "创建 portal OpenPipeWireRemote 消息失败";
        return InvokeResult::error;
    }
    int result = sd_bus_message_append(
        message, "o", session->session_path.c_str());
    if (result >= 0) {
        result = prepare_options(message);
    }
    if (result >= 0) {
        result = finish_options(message);
    }
    if (result < 0) {
        sd_bus_message_unref(message);
        error = "构造 OpenPipeWireRemote 参数失败";
        return InvokeResult::error;
    }
    sd_bus_error bus_error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    result = sd_bus_call(
        session->bus, message, 5'000'000, &bus_error, &reply);
    sd_bus_message_unref(message);
    if (result < 0) {
        error = "OpenPipeWireRemote 失败: " +
                dbus_failure(bus_error, result);
        sd_bus_error_free(&bus_error);
        sd_bus_message_unref(reply);
        return InvokeResult::error;
    }
    int fd = -1;
    result = sd_bus_message_read(reply, "h", &fd);
    const int duplicate =
        result >= 0 && fd >= 0 ? fcntl(fd, F_DUPFD_CLOEXEC, 3) : -1;
    sd_bus_message_unref(reply);
    sd_bus_error_free(&bus_error);
    if (result < 0 || fd < 0) {
        error = "OpenPipeWireRemote 未返回有效 fd";
        return InvokeResult::error;
    }
    if (duplicate < 0) {
        error = "无法复制 PipeWire remote fd";
        return InvokeResult::error;
    }
    out_fd = duplicate;
    return InvokeResult::ok;
}

InvokeResult open_eis_remote(libliui_desktop_session *session,
                             int &out_fd, std::string &error) {
    out_fd = -1;
    sd_bus_message *message = new_portal_call(
        session, remote_desktop_interface, "ConnectToEIS");
    if (message == nullptr) {
        error = "创建 portal ConnectToEIS 消息失败";
        return InvokeResult::error;
    }
    int result = sd_bus_message_append(
        message, "o", session->session_path.c_str());
    if (result >= 0) {
        result = prepare_options(message);
    }
    if (result >= 0) {
        result = finish_options(message);
    }
    if (result < 0) {
        sd_bus_message_unref(message);
        error = "构造 ConnectToEIS 参数失败";
        return InvokeResult::error;
    }
    sd_bus_error bus_error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    result = sd_bus_call(
        session->bus, message, 5'000'000, &bus_error, &reply);
    sd_bus_message_unref(message);
    if (result < 0) {
        error = "ConnectToEIS 失败: " +
                dbus_failure(bus_error, result);
        sd_bus_error_free(&bus_error);
        sd_bus_message_unref(reply);
        return InvokeResult::error;
    }
    int fd = -1;
    result = sd_bus_message_read(reply, "h", &fd);
    const int duplicate =
        result >= 0 && fd >= 0 ? fcntl(fd, F_DUPFD_CLOEXEC, 3) : -1;
    sd_bus_message_unref(reply);
    sd_bus_error_free(&bus_error);
    if (result < 0 || fd < 0) {
        error = "ConnectToEIS 未返回有效 fd";
        return InvokeResult::error;
    }
    if (duplicate < 0) {
        error = "无法复制 EIS fd";
        return InvokeResult::error;
    }
    out_fd = duplicate;
    return InvokeResult::ok;
}

std::once_flag pipewire_init_once;

void init_pipewire() {
    pw_init(nullptr, nullptr);
    std::atexit([] { pw_deinit(); });
}

void capture_state_changed(void *data, enum pw_stream_state old,
                           enum pw_stream_state state, const char *error) {
    (void)old;
    auto *session = static_cast<libliui_desktop_session *>(data);
    if (state == PW_STREAM_STATE_ERROR && session != nullptr) {
        std::lock_guard lock(session->capture_mutex);
        session->capture_error =
            error != nullptr && error[0] != '\0'
                ? error
                : "PipeWire capture stream error";
    }
}

void capture_param_changed(void *data, std::uint32_t id,
                           const spa_pod *param) {
    if (id != SPA_PARAM_Format || param == nullptr) {
        return;
    }
    auto *session = static_cast<libliui_desktop_session *>(data);
    if (session == nullptr) {
        return;
    }
    spa_video_info_raw info{};
    if (spa_format_video_raw_parse(param, &info) < 0) {
        return;
    }
    if (info.size.width == 0 || info.size.height == 0) {
        return;
    }
    session->capture_width = info.size.width;
    session->capture_height = info.size.height;
    session->capture_format = info.format;
    const std::uint32_t stride =
        SPA_ROUND_UP_N(info.size.width * 4u, 4u);
    const std::uint64_t size =
        static_cast<std::uint64_t>(stride) * info.size.height;
    if (session->pw_stream == nullptr ||
        size > static_cast<std::uint64_t>(UINT32_MAX)) {
        return;
    }
    std::uint8_t buffer[512] = {};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(
        buffer, sizeof(buffer));
    const spa_pod *params[1] = {
        reinterpret_cast<const spa_pod *>(
            spa_pod_builder_add_object(
                &builder, SPA_TYPE_OBJECT_ParamBuffers,
                SPA_PARAM_Buffers,
                SPA_PARAM_BUFFERS_size, SPA_POD_Int(
                    static_cast<std::int32_t>(size)),
                SPA_PARAM_BUFFERS_stride,
                SPA_POD_Int(static_cast<std::int32_t>(stride)),
                SPA_PARAM_BUFFERS_buffers,
                SPA_POD_CHOICE_RANGE_Int(8, 1, 32),
                SPA_PARAM_BUFFERS_dataType,
                SPA_POD_CHOICE_FLAGS_Int(
                    (1 << SPA_DATA_MemFd) |
                    (1 << SPA_DATA_MemPtr))))};
    (void)pw_stream_update_params(session->pw_stream, params, 1);
}

void capture_process(void *data) {
    auto *session = static_cast<libliui_desktop_session *>(data);
    if (session == nullptr || session->pw_stream == nullptr) {
        return;
    }
    pw_buffer *buffer = pw_stream_dequeue_buffer(session->pw_stream);
    if (buffer == nullptr) {
        return;
    }
    if (buffer->buffer == nullptr || buffer->buffer->n_datas == 0) {
        pw_stream_queue_buffer(session->pw_stream, buffer);
        return;
    }
    spa_data *spa = &buffer->buffer->datas[0];
    if (spa->data == nullptr || spa->chunk == nullptr ||
        session->capture_width == 0 || session->capture_height == 0) {
        pw_stream_queue_buffer(session->pw_stream, buffer);
        return;
    }
    const std::uint32_t width = session->capture_width;
    const std::uint32_t height = session->capture_height;
    const std::uint32_t row_bytes = width * 4u;
    const std::int32_t stride = spa->chunk->stride;
    if (stride <= 0 ||
        static_cast<std::uint32_t>(stride) < row_bytes ||
        spa->chunk->size <
            static_cast<std::uint32_t>(stride) * height ||
        spa->chunk->offset + spa->chunk->size > spa->maxsize) {
        pw_stream_queue_buffer(session->pw_stream, buffer);
        return;
    }
    const std::uint8_t *source =
        static_cast<const std::uint8_t *>(spa->data) +
        spa->chunk->offset;
    std::vector<std::uint8_t> pixels(
        static_cast<std::size_t>(row_bytes) * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t *src =
            source + static_cast<std::size_t>(y) *
                         static_cast<std::size_t>(stride);
        std::uint8_t *dst =
            pixels.data() + static_cast<std::size_t>(y) * row_bytes;
        switch (session->capture_format) {
        case SPA_VIDEO_FORMAT_BGRA:
            std::memcpy(dst, src, row_bytes);
            break;
        case SPA_VIDEO_FORMAT_BGRx:
            for (std::uint32_t x = 0; x < width; ++x) {
                dst[x * 4u] = src[x * 4u];
                dst[x * 4u + 1u] = src[x * 4u + 1u];
                dst[x * 4u + 2u] = src[x * 4u + 2u];
                dst[x * 4u + 3u] = 255u;
            }
            break;
        case SPA_VIDEO_FORMAT_RGBA:
        case SPA_VIDEO_FORMAT_RGBx:
            for (std::uint32_t x = 0; x < width; ++x) {
                dst[x * 4u] = src[x * 4u + 2u];
                dst[x * 4u + 1u] = src[x * 4u + 1u];
                dst[x * 4u + 2u] = src[x * 4u];
                dst[x * 4u + 3u] =
                    session->capture_format == SPA_VIDEO_FORMAT_RGBA
                        ? src[x * 4u + 3u]
                        : 255u;
            }
            break;
        default:
            pw_stream_queue_buffer(session->pw_stream, buffer);
            return;
        }
    }
    pw_stream_queue_buffer(session->pw_stream, buffer);
    auto frame = std::make_shared<DesktopFrameData>();
    frame->pixels = std::move(pixels);
    frame->info.struct_size =
        static_cast<std::uint32_t>(sizeof(frame->info));
    frame->info.stream_index = 0;
    frame->info.width = width;
    frame->info.height = height;
    frame->info.logical_width = width;
    frame->info.logical_height = height;
    frame->info.stride = row_bytes;
    frame->info.format = LIBLIUI_DESKTOP_FRAME_BGRA8;
    frame->info.timestamp_ns =
        static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
    {
        std::lock_guard lock(session->frame_mutex);
        frame->info.seq = session->next_frame_seq++;
        session->latest_frame = frame;
    }
    session->frame_cv.notify_all();
    session->capture_ready.store(true);
}

const pw_stream_events capture_stream_events{
    .version = PW_VERSION_STREAM_EVENTS,
    .state_changed = &capture_state_changed,
    .param_changed = &capture_param_changed,
    .process = &capture_process,
};

const spa_pod *build_capture_format(spa_pod_builder *builder,
                                    std::uint32_t format) {
    spa_pod_frame frame{};
    spa_rectangle minimum = SPA_RECTANGLE(1, 1);
    spa_rectangle maximum =
        SPA_RECTANGLE(UINT32_MAX, UINT32_MAX);
    spa_pod_builder_push_object(builder, &frame,
                                SPA_TYPE_OBJECT_Format,
                                SPA_PARAM_EnumFormat);
    spa_pod_builder_add(
        builder, SPA_FORMAT_mediaType,
        SPA_POD_Id(SPA_MEDIA_TYPE_video), 0);
    spa_pod_builder_add(
        builder, SPA_FORMAT_mediaSubtype,
        SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw), 0);
    spa_pod_builder_add(
        builder, SPA_FORMAT_VIDEO_format, SPA_POD_Id(format), 0);
    spa_pod_builder_add(
        builder, SPA_FORMAT_VIDEO_size,
        SPA_POD_CHOICE_RANGE_Rectangle(&minimum, &minimum,
                                      &maximum),
        0);
    return static_cast<const spa_pod *>(
        spa_pod_builder_pop(builder, &frame));
}

void stop_capture(libliui_desktop_session *session) {
    const bool started = session->capture_started.exchange(false);
    session->capture_ready.store(false);
    pw_thread_loop *loop = session->pw_loop;
    pw_stream *stream = session->pw_stream;
    pw_context *context = session->pw_context;
    session->pw_loop = nullptr;
    session->pw_stream = nullptr;
    session->pw_context = nullptr;
    session->pw_core = nullptr;
    session->pw_thread_started = false;
    if (loop != nullptr) {
        pw_thread_loop_lock(loop);
        if (stream != nullptr) {
            pw_stream_destroy(stream);
        }
        if (context != nullptr) {
            pw_context_destroy(context);
        }
        pw_thread_loop_unlock(loop);
        if (started) {
            pw_thread_loop_stop(loop);
        }
        pw_thread_loop_destroy(loop);
    }
    session->frame_cv.notify_all();
}

bool start_capture(libliui_desktop_session *session,
                   std::uint32_t node_id, std::string &error) {
    std::call_once(pipewire_init_once, init_pipewire);
    pw_thread_loop *loop =
        pw_thread_loop_new("libliui-desktop-capture", nullptr);
    if (loop == nullptr) {
        error = "无法创建 PipeWire thread loop";
        return false;
    }
    pw_context *context = pw_context_new(
        pw_thread_loop_get_loop(loop), nullptr, 0);
    if (context == nullptr) {
        pw_thread_loop_destroy(loop);
        error = "无法创建 PipeWire context";
        return false;
    }
    int fd = -1;
    if (open_pipewire_remote(session, fd, error) != InvokeResult::ok) {
        pw_context_destroy(context);
        pw_thread_loop_destroy(loop);
        return false;
    }
    pw_core *core = pw_context_connect_fd(context, fd, nullptr, 0);
    if (core == nullptr) {
        error = "无法连接 portal 提供的 PipeWire remote";
        pw_context_destroy(context);
        pw_thread_loop_destroy(loop);
        return false;
    }
    pw_properties *properties = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture",
        PW_KEY_MEDIA_ROLE, "Screen", nullptr);
    pw_stream *stream = pw_stream_new(
        core, "libliui-desktop-capture", properties);
    if (stream == nullptr) {
        error = "无法创建 PipeWire 捕获 stream";
        pw_context_destroy(context);
        pw_thread_loop_destroy(loop);
        return false;
    }
    pw_stream_add_listener(stream, &session->capture_listener,
                           &capture_stream_events, session);
    std::uint8_t parameter_buffer[2048];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(
        parameter_buffer, sizeof(parameter_buffer));
    const spa_pod *parameters[4] = {};
    std::size_t parameter_count = 0;
    for (const std::uint32_t format :
         {SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_RGBA,
          SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_RGBx}) {
        parameters[parameter_count++] =
            build_capture_format(&builder, format);
    }
    pw_thread_loop_lock(loop);
    const int connected = pw_stream_connect(
        stream, PW_DIRECTION_INPUT, node_id,
        static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT |
                                     PW_STREAM_FLAG_MAP_BUFFERS),
        parameters, parameter_count);
    if (connected < 0) {
        error = "无法连接 PipeWire 捕获节点";
        pw_stream_destroy(stream);
        pw_context_destroy(context);
        pw_thread_loop_unlock(loop);
        pw_thread_loop_destroy(loop);
        return false;
    }
    const int started = pw_thread_loop_start(loop);
    if (started < 0) {
        error = "无法启动 PipeWire 事件循环";
        pw_stream_destroy(stream);
        pw_context_destroy(context);
        pw_thread_loop_unlock(loop);
        pw_thread_loop_destroy(loop);
        return false;
    }
    pw_thread_loop_unlock(loop);
    session->pw_loop = loop;
    session->pw_context = context;
    session->pw_core = core;
    session->pw_stream = stream;
    session->pw_thread_started = true;
    session->capture_started.store(true);
    return true;
}

void bind_eis_capabilities(libliui_desktop_session *session,
                           ei_seat *seat) {
    if (session == nullptr || seat == nullptr) {
        return;
    }
    const std::uint32_t granted = session->granted.load();
    const bool pointer =
        (granted & LIBLIUI_DESKTOP_INPUT_POINTER) != 0;
    const bool keyboard =
        (granted & LIBLIUI_DESKTOP_INPUT_KEYBOARD) != 0;
    const bool touch =
        (granted & LIBLIUI_DESKTOP_INPUT_TOUCH) != 0;
    const auto end = static_cast<enum ei_device_capability>(0);
    if (pointer) {
        if (keyboard && touch) {
            ei_seat_bind_capabilities(
                seat, EI_DEVICE_CAP_POINTER,
                EI_DEVICE_CAP_POINTER_ABSOLUTE, EI_DEVICE_CAP_BUTTON,
                EI_DEVICE_CAP_SCROLL, EI_DEVICE_CAP_KEYBOARD,
                EI_DEVICE_CAP_TEXT,
                EI_DEVICE_CAP_TOUCH, end);
        } else if (keyboard) {
            ei_seat_bind_capabilities(
                seat, EI_DEVICE_CAP_POINTER,
                EI_DEVICE_CAP_POINTER_ABSOLUTE, EI_DEVICE_CAP_BUTTON,
                EI_DEVICE_CAP_SCROLL, EI_DEVICE_CAP_KEYBOARD,
                EI_DEVICE_CAP_TEXT, end);
        } else if (touch) {
            ei_seat_bind_capabilities(
                seat, EI_DEVICE_CAP_POINTER,
                EI_DEVICE_CAP_POINTER_ABSOLUTE, EI_DEVICE_CAP_BUTTON,
                EI_DEVICE_CAP_SCROLL, EI_DEVICE_CAP_TOUCH, end);
        } else {
            ei_seat_bind_capabilities(
                seat, EI_DEVICE_CAP_POINTER,
                EI_DEVICE_CAP_POINTER_ABSOLUTE, EI_DEVICE_CAP_BUTTON,
                EI_DEVICE_CAP_SCROLL, end);
        }
    } else if (keyboard) {
        if (touch) {
            ei_seat_bind_capabilities(
                seat, EI_DEVICE_CAP_KEYBOARD, EI_DEVICE_CAP_TEXT,
                EI_DEVICE_CAP_TOUCH,
                end);
        } else {
            ei_seat_bind_capabilities(
                seat, EI_DEVICE_CAP_KEYBOARD, EI_DEVICE_CAP_TEXT, end);
        }
    } else if (touch) {
        ei_seat_bind_capabilities(seat, EI_DEVICE_CAP_TOUCH, end);
    }
}

ei_device *first_ready_device(
    const libliui_desktop_session *session,
    const std::vector<ei_device *> &devices) {
    for (ei_device *device : devices) {
        if (session->ready_devices.contains(device)) {
            return device;
        }
    }
    return nullptr;
}

void remove_eis_device(libliui_desktop_session *session,
                       ei_device *device) {
    for (auto *list : {&session->pointer_devices,
                       &session->pointer_absolute_devices,
                       &session->button_devices,
                       &session->keyboard_devices,
                       &session->text_devices,
                       &session->scroll_devices,
                       &session->touch_devices}) {
        std::erase(*list, device);
    }
    for (auto it = session->touches.begin();
         it != session->touches.end();) {
        if (it->second.device == device) {
            ei_touch_unref(it->second.touch);
            it = session->touches.erase(it);
        } else {
            ++it;
        }
    }
    session->ready_devices.erase(device);
    session->emulating_sequence.erase(device);
}

void update_eis_ready_bits(libliui_desktop_session *session) {
    std::uint32_t bits = 0;
    bool pointer = false;
    bool keyboard = false;
    bool touch = false;
    bool text = false;
    std::unordered_set<std::string> mappings;
    for (ei_device *device : session->ready_devices) {
        if (ei_device_has_capability(
                device, EI_DEVICE_CAP_POINTER) ||
            ei_device_has_capability(
                device, EI_DEVICE_CAP_POINTER_ABSOLUTE)) {
            pointer = true;
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_KEYBOARD)) {
            keyboard = true;
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_TOUCH)) {
            touch = true;
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_TEXT)) {
            text = true;
        }
        for (std::size_t region_index = 0;; ++region_index) {
            ei_region *region =
                ei_device_get_region(device, region_index);
            if (region == nullptr) {
                break;
            }
            const char *mapping = ei_region_get_mapping_id(region);
            if (mapping != nullptr && mapping[0] != '\0') {
                mappings.insert(mapping);
            }
        }
    }
    if (pointer) {
        bits |= LIBLIUI_DESKTOP_INPUT_POINTER;
    }
    if (keyboard) {
        bits |= LIBLIUI_DESKTOP_INPUT_KEYBOARD;
    }
    if (touch) {
        bits |= LIBLIUI_DESKTOP_INPUT_TOUCH;
    }
    session->input_ready_bits.store(bits);
    session->text_ready.store(text);
    {
        std::lock_guard lock(session->mapping_mutex);
        session->ready_mappings = std::move(mappings);
    }
}

void eis_handle_event(libliui_desktop_session *session,
                      ei_event *event) {
    if (session == nullptr || event == nullptr) {
        return;
    }
    const auto type = ei_event_get_type(event);
    if (type == EI_EVENT_SEAT_ADDED) {
        bind_eis_capabilities(session, ei_event_get_seat(event));
        return;
    }
    if (type == EI_EVENT_DEVICE_ADDED) {
        ei_device *device = ei_event_get_device(event);
        if (device == nullptr) {
            return;
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_POINTER)) {
            session->pointer_devices.push_back(device);
        }
        if (ei_device_has_capability(
                device, EI_DEVICE_CAP_POINTER_ABSOLUTE)) {
            session->pointer_absolute_devices.push_back(device);
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_BUTTON)) {
            session->button_devices.push_back(device);
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_KEYBOARD)) {
            session->keyboard_devices.push_back(device);
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_TEXT)) {
            session->text_devices.push_back(device);
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_SCROLL)) {
            session->scroll_devices.push_back(device);
        }
        if (ei_device_has_capability(device, EI_DEVICE_CAP_TOUCH)) {
            session->touch_devices.push_back(device);
        }
        return;
    }
    if (type == EI_EVENT_DEVICE_RESUMED) {
        ei_device *device = ei_event_get_device(event);
        if (device == nullptr) {
            return;
        }
        std::uint32_t &sequence = session->emulating_sequence[device];
        ++sequence;
        if (sequence == 0) {
            sequence = 1;
        }
        session->ready_devices.insert(device);
        ei_device_start_emulating(device, sequence);
        update_eis_ready_bits(session);
        return;
    }
    if (type == EI_EVENT_DEVICE_PAUSED) {
        ei_device *device = ei_event_get_device(event);
        if (device != nullptr) {
            session->ready_devices.erase(device);
            for (auto it = session->touches.begin();
                 it != session->touches.end();) {
                if (it->second.device == device) {
                    ei_touch_unref(it->second.touch);
                    it = session->touches.erase(it);
                } else {
                    ++it;
                }
            }
            ei_device_stop_emulating(device);
            update_eis_ready_bits(session);
        }
        return;
    }
    if (type == EI_EVENT_DEVICE_REMOVED) {
        remove_eis_device(session, ei_event_get_device(event));
        update_eis_ready_bits(session);
        return;
    }
    if (type == EI_EVENT_DISCONNECT) {
        session->eis_active.store(false);
        session->eis_stop.store(true);
        session->input_ready_bits.store(0);
        std::lock_guard lock(session->capture_mutex);
        session->input_error = "EIS disconnected";
    }
}

void eis_process_queue(libliui_desktop_session *session) {
    std::deque<DesktopInputEvent> queue;
    {
        std::lock_guard lock(session->eis_mutex);
        queue.swap(session->input_queue);
    }
    bool paced = false;
    for (const DesktopInputEvent &event : queue) {
        if (paced) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        paced = true;
        ei_device *device = nullptr;
        switch (event.kind) {
        case DesktopInputKind::pointer_absolute:
            device = first_ready_device(
                session, session->pointer_absolute_devices);
            if (device != nullptr) {
                ei_device_pointer_motion_absolute(
                    device, event.x, event.y);
            }
            break;
        case DesktopInputKind::pointer_relative:
            device = first_ready_device(
                session, session->pointer_devices);
            if (device != nullptr) {
                ei_device_pointer_motion(device, event.x, event.y);
            }
            break;
        case DesktopInputKind::button:
            device = first_ready_device(
                session, session->button_devices);
            if (device != nullptr) {
                ei_device_button_button(
                    device, event.code, event.pressed);
            }
            break;
        case DesktopInputKind::scroll:
        case DesktopInputKind::scroll_stop:
            device = first_ready_device(
                session, session->scroll_devices);
            if (device != nullptr) {
                if (event.kind == DesktopInputKind::scroll_stop) {
                    ei_device_scroll_stop(device, true, true);
                } else {
                    ei_device_scroll_delta(device, event.x, event.y);
                }
            }
            break;
        case DesktopInputKind::keycode:
            device = first_ready_device(
                session, session->keyboard_devices);
            if (device != nullptr) {
                ei_device_keyboard_key(
                    device, event.code, event.pressed);
            }
            break;
        case DesktopInputKind::text:
            device = first_ready_device(session, session->text_devices);
            if (device != nullptr && !event.text.empty()) {
                ei_device_text_utf8_with_length(
                    device, event.text.data(), event.text.size());
            }
            break;
        case DesktopInputKind::touch:
            device = first_ready_device(
                session, session->touch_devices);
            if (device == nullptr) {
                break;
            }
            if (event.touch_phase ==
                LIBLIUI_DESKTOP_TOUCH_DOWN) {
                if (session->touches.contains(event.code)) {
                    break;
                }
                ei_touch *touch = ei_device_touch_new(device);
                if (touch == nullptr) {
                    break;
                }
                ei_touch_down(touch, event.x, event.y);
                session->touches[event.code] = {touch, device};
            } else {
                const auto it = session->touches.find(event.code);
                if (it == session->touches.end()) {
                    break;
                }
                if (event.touch_phase ==
                    LIBLIUI_DESKTOP_TOUCH_MOVE) {
                    ei_touch_motion(it->second.touch, event.x,
                                    event.y);
                } else {
                    if (event.touch_phase ==
                        LIBLIUI_DESKTOP_TOUCH_CANCEL) {
                        ei_touch_cancel(it->second.touch);
                    } else {
                        ei_touch_up(it->second.touch);
                    }
                    ei_touch_unref(it->second.touch);
                    device = it->second.device;
                    session->touches.erase(event.code);
                }
            }
            break;
        }
        if (device != nullptr && session->eis != nullptr) {
            std::uint64_t timestamp = ei_now(session->eis);
            if (timestamp <= session->eis_last_frame_timestamp) {
                timestamp = session->eis_last_frame_timestamp + 1;
            }
            session->eis_last_frame_timestamp = timestamp;
            ei_device_frame(device, timestamp);
        }
    }
}

void eis_thread_main(libliui_desktop_session *session) {
    while (!session->eis_stop.load() && !session->closing.load() &&
           session->eis != nullptr) {
        eis_process_queue(session);
        const int fd = ei_get_fd(session->eis);
        if (fd < 0) {
            break;
        }
        pollfd descriptor{};
        descriptor.fd = fd;
        descriptor.events = POLLIN;
        const int result = poll(&descriptor, 1, 20);
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (result > 0 &&
            (descriptor.revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
            ei_dispatch(session->eis);
            for (;;) {
                ei_event *event = ei_get_event(session->eis);
                if (event == nullptr) {
                    break;
                }
                eis_handle_event(session, event);
                ei_event_unref(event);
            }
        }
    }
    session->eis_active.store(false);
}

bool start_eis_input(libliui_desktop_session *session,
                     std::string &error) {
    int fd = -1;
    if (open_eis_remote(session, fd, error) != InvokeResult::ok) {
        return false;
    }
    ei *eis = ei_new_sender(session);
    if (eis == nullptr) {
        close(fd);
        error = "无法创建 libei sender";
        return false;
    }
    ei_configure_name(eis, "libliui-jing");
    if (ei_setup_backend_fd(eis, fd) < 0) {
        close(fd);
        ei_unref(eis);
        error = "无法初始化 libei backend";
        return false;
    }
    session->eis = eis;
    session->eis_last_frame_timestamp = 0;
    session->eis_stop.store(false);
    session->eis_active.store(true);
    try {
        session->eis_thread =
            std::thread([session] { eis_thread_main(session); });
    } catch (...) {
        session->eis_active.store(false);
        ei_unref(eis);
        session->eis = nullptr;
        error = "无法启动 EIS 输入线程";
        return false;
    }
    return true;
}

void stop_eis_input(libliui_desktop_session *session) {
    session->eis_stop.store(true);
    session->eis_active.store(false);
    session->input_ready_bits.store(0);
    if (session->eis_thread.joinable()) {
        session->eis_thread.join();
    }
    session->eis_last_frame_timestamp = 0;
    if (session->eis != nullptr) {
        ei_disconnect(session->eis);
        ei_unref(session->eis);
        session->eis = nullptr;
    }
    session->pointer_devices.clear();
    session->pointer_absolute_devices.clear();
    session->button_devices.clear();
    session->keyboard_devices.clear();
    session->text_devices.clear();
    session->scroll_devices.clear();
    session->touch_devices.clear();
    for (auto &entry : session->touches) {
        ei_touch_unref(entry.second.touch);
    }
    session->touches.clear();
    session->ready_devices.clear();
    session->text_ready.store(false);
    {
        std::lock_guard lock(session->mapping_mutex);
        session->ready_mappings.clear();
    }
    session->emulating_sequence.clear();
    {
        std::lock_guard lock(session->eis_mutex);
        session->input_queue.clear();
    }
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

bool register_host_application(libliui_desktop_session *session) {
    if (session == nullptr || session->bus == nullptr) {
        return false;
    }
    sd_bus_message *call = nullptr;
    sd_bus_message *reply = nullptr;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int result = sd_bus_message_new_method_call(
        session->bus, &call, portal_service, portal_path,
        portal_registry_interface, "Register");
    if (result >= 0) {
        result = sd_bus_message_append(call, "s", portal_host_app_id);
    }
    if (result >= 0) {
        result = sd_bus_message_open_container(call, 'a', "{sv}");
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(call);
    }
    if (result >= 0) {
        result = sd_bus_call(session->bus, call, 5'000'000, &error,
                             &reply);
    }
    sd_bus_message_unref(call);
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    return result >= 0;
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
    // Register on the exact portal connection before the first request.
    // The desktop file alone is not sufficient: xdg-desktop-portal derives
    // host app ids from systemd user units, which is empty for direct or
    // app-libliui-jing@... launches.
    (void)register_host_application(session);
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
        if (want_capture && results.has_streams &&
            results.streams == 0) {
            set_error(session, "portal 未返回任何捕获 stream");
            result = InvokeResult::error;
            goto cleanup;
        }
        const std::uint32_t requested_sources =
            session->source_types == 0
                ? LIBLIUI_DESKTOP_SOURCE_MONITOR
                : session->source_types;
        for (const DesktopStream &stream : results.stream_info) {
            bool matches = true;
            if (stream.has_source_type) {
                matches = (stream.source_type & requested_sources) != 0;
            } else if ((requested_sources &
                        ~LIBLIUI_DESKTOP_SOURCE_MONITOR) != 0) {
                matches = false;
            }
            if (!matches) {
                set_error(session,
                          "portal 返回的 stream source_type 与请求不一致");
                result = InvokeResult::error;
                goto cleanup;
            }
        }
        {
            std::lock_guard lock(session->stream_mutex);
            session->streams = results.stream_info;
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
        if (granted == 0) {
            set_error(session, "用户未授予任何屏幕/键鼠控制权限");
            publish_state(session, LIBLIUI_DESKTOP_SESSION_ERROR);
            goto cleanup;
        }
        publish_state(session, LIBLIUI_DESKTOP_SESSION_READY, granted);
        if ((granted & LIBLIUI_DESKTOP_CAPTURE) != 0 &&
            results.has_streams &&
            !results.stream_info.empty()) {
            std::string capture_error;
            if (!start_capture(session, results.stream_info.front().node_id,
                               capture_error)) {
                std::lock_guard lock(session->capture_mutex);
                session->capture_error = capture_error;
            }
        }
        if ((granted & (LIBLIUI_DESKTOP_INPUT_POINTER |
                        LIBLIUI_DESKTOP_INPUT_KEYBOARD |
                        LIBLIUI_DESKTOP_INPUT_TOUCH)) != 0) {
            std::string input_error;
            if (!start_eis_input(session, input_error)) {
                std::lock_guard lock(session->capture_mutex);
                session->input_error = input_error;
            }
        }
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
    stop_eis_input(session);
    stop_capture(session);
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
    session->frame_cv.notify_all();
    {
        std::unique_lock<std::mutex> lk(session->waits_mu);
        (void)session->waits_cv.wait_for(lk, std::chrono::milliseconds(2000), [&] {
            return session->active_waits.load(std::memory_order_acquire) == 0;
        });
    }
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

extern "C" std::uint32_t
libliui_desktop_session_data_plane_capabilities(
    const libliui_desktop_session *session) {
    if (session == nullptr) {
        return 0u;
    }
    std::uint32_t result = 0u;
    if (session->capture_ready.load()) {
        result |= LIBLIUI_DESKTOP_CAPTURE;
    }
    const std::uint32_t input = session->input_ready_bits.load();
    if ((input & LIBLIUI_DESKTOP_INPUT_POINTER) != 0) {
        result |= LIBLIUI_DESKTOP_INPUT_POINTER;
    }
    if ((input & LIBLIUI_DESKTOP_INPUT_KEYBOARD) != 0) {
        result |= LIBLIUI_DESKTOP_INPUT_KEYBOARD;
    }
    if ((input & LIBLIUI_DESKTOP_INPUT_TOUCH) != 0) {
        result |= LIBLIUI_DESKTOP_INPUT_TOUCH;
    }
    return result;
}

extern "C" libliui_result
libliui_desktop_session_capture_error(
    const libliui_desktop_session *session, char *buffer,
    std::uint32_t buffer_size) {
    if (session == nullptr || buffer == nullptr || buffer_size == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::lock_guard lock(session->capture_mutex);
    const std::size_t size = std::min<std::size_t>(
        session->capture_error.size(), buffer_size - 1);
    std::memcpy(buffer, session->capture_error.data(), size);
    buffer[size] = '\0';
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_desktop_session_input_error(
    const libliui_desktop_session *session, char *buffer,
    std::uint32_t buffer_size) {
    if (session == nullptr || buffer == nullptr || buffer_size == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::lock_guard lock(session->capture_mutex);
    const std::size_t size = std::min<std::size_t>(
        session->input_error.size(), buffer_size - 1);
    std::memcpy(buffer, session->input_error.data(), size);
    buffer[size] = '\0';
    return LIBLIUI_RESULT_OK;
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

extern "C" libliui_result
libliui_desktop_session_streams_json(const libliui_desktop_session *session,
                                     char **out_json) {
    if (session == nullptr || out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    try {
        std::vector<DesktopStream> streams;
        {
            std::lock_guard lock(session->stream_mutex);
            streams = session->streams;
        }
        Json report;
        report["schema"] = 1;
        report["streams"] = Json::array();
        for (const DesktopStream &stream : streams) {
            const char *source_name = "unknown";
            switch (stream.source_type) {
                case LIBLIUI_DESKTOP_SOURCE_MONITOR:
                    source_name = "monitor";
                    break;
                case LIBLIUI_DESKTOP_SOURCE_WINDOW:
                    source_name = "window";
                    break;
                case LIBLIUI_DESKTOP_SOURCE_VIRTUAL:
                    source_name = "virtual";
                    break;
                default:
                    break;
            }
            report["streams"].push_back(
                {{"stream_index", stream.stream_index},
                 {"node_id", stream.node_id},
                 {"source_type", stream.source_type},
                 {"source_type_name", source_name},
                 {"has_source_type", stream.has_source_type},
                 {"mapping_id", stream.mapping_id}});
        }
        const std::string json = report.dump();
        char *buffer = static_cast<char *>(std::malloc(json.size() + 1));
        if (buffer == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(buffer, json.data(), json.size());
        buffer[json.size()] = '\0';
        *out_json = buffer;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_desktop_probe_capabilities_json(std::uint32_t flags,
                                        char **out_json) {
    if (out_json == nullptr ||
        (flags & ~static_cast<std::uint32_t>(
                      LIBLIUI_DESKTOP_PROBE_REFRESH)) != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    try {
        ProbeCache &cache = probe_cache();
        std::lock_guard lock(cache.mutex);
        const auto now = std::chrono::steady_clock::now();
        const std::string key = probe_environment_key();
        const bool cache_valid =
            cache.valid && cache.environment_key == key &&
            now - cache.probed_at <
                std::chrono::milliseconds(cache.ttl_ms);
        Json report;
        bool hit = false;
        std::uint32_t ttl_ms = cache.ttl_ms;
        std::uint32_t age_ms = 0;
        if ((flags & LIBLIUI_DESKTOP_PROBE_REFRESH) == 0 &&
            cache_valid) {
            report = cache.report;
            hit = true;
            age_ms = static_cast<std::uint32_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    now - cache.probed_at)
                    .count());
        } else {
            report = build_probe_report();
            const auto portal = report.find("portal");
            const bool portal_available =
                portal != report.end() && portal->is_object() &&
                portal->value("available", false);
            ttl_ms = portal_available ? probe_success_ttl_ms
                                      : probe_failure_ttl_ms;
            cache.valid = true;
            cache.environment_key = key;
            cache.report = report;
            cache.probed_at = now;
            cache.ttl_ms = ttl_ms;
        }
        report["cache"] = {
            {"hit", hit},
            {"age_ms", age_ms},
            {"ttl_ms", ttl_ms},
        };
        const std::string text = report.dump();
        char *buffer =
            static_cast<char *>(std::malloc(text.size() + 1));
        if (buffer == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(buffer, text.data(), text.size());
        buffer[text.size()] = '\0';
        *out_json = buffer;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_desktop_string_free(char *value) {
    std::free(value);
}

extern "C" libliui_result
libliui_desktop_session_observe(libliui_desktop_session *session,
                                libliui_desktop_frame **out_frame) {
    if (session == nullptr || out_frame == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    DesktopSessionWaitGuard wait_guard(session);
    if (session->closing.load(std::memory_order_acquire)) {
        *out_frame = nullptr;
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    *out_frame = nullptr;
    std::shared_ptr<const DesktopFrameData> latest;
    {
        std::lock_guard lock(session->frame_mutex);
        latest = session->latest_frame;
    }
    if (latest == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    auto *frame = new (std::nothrow) libliui_desktop_frame();
    if (frame == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    frame->data = std::move(latest);
    *out_frame = frame;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_desktop_session_wait_frame(libliui_desktop_session *session,
                                   std::uint64_t after_seq,
                                   std::int32_t timeout_ms,
                                   libliui_desktop_frame **out_frame) {
    if (session == nullptr || out_frame == nullptr || timeout_ms < 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_frame = nullptr;
    DesktopSessionWaitGuard wait_guard(session);
    if (session->closing.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    std::unique_lock lock(session->frame_mutex);
    const auto ready = [&] {
        return session->closing.load() ||
               (session->latest_frame != nullptr &&
                session->latest_frame->info.seq > after_seq);
    };
    if (timeout_ms > 0) {
        if (!session->frame_cv.wait_for(
                lock, std::chrono::milliseconds(timeout_ms), ready)) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
    } else if (!ready()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (session->closing.load() ||
        session->latest_frame == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    auto *frame = new (std::nothrow) libliui_desktop_frame();
    if (frame == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    frame->data = session->latest_frame;
    lock.unlock();
    *out_frame = frame;
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_desktop_frame_release(libliui_desktop_frame *frame) {
    delete frame;
}

extern "C" libliui_result
libliui_desktop_frame_get_info(const libliui_desktop_frame *frame,
                               libliui_desktop_frame_info *out_info) {
    if (frame == nullptr || frame->data == nullptr || out_info == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_info = frame->data->info;
    out_info->struct_size =
        static_cast<std::uint32_t>(sizeof(*out_info));
    return LIBLIUI_RESULT_OK;
}

extern "C" const std::uint8_t *
libliui_desktop_frame_pixels(const libliui_desktop_frame *frame) {
    if (frame == nullptr || frame->data == nullptr ||
        frame->data->pixels.empty()) {
        return nullptr;
    }
    return frame->data->pixels.data();
}

namespace {

struct PreviewOptions {
    std::uint32_t encoding = LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG;
    std::uint32_t max_width = 0;
    std::uint32_t max_height = 0;
    std::uint32_t quality = 85;
};

bool parse_preview_options(
    const libliui_desktop_encode_options *options,
    PreviewOptions &parsed) {
    if (options == nullptr) {
        return true;
    }
    if (options->struct_size < sizeof(*options)) {
        return false;
    }
    parsed.encoding = options->encoding == 0
                          ? LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG
                          : options->encoding;
    if (parsed.encoding != LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG &&
        parsed.encoding != LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG) {
        return false;
    }
    if (options->quality > 100) {
        return false;
    }
    parsed.max_width = options->max_width;
    parsed.max_height = options->max_height;
    parsed.quality = options->quality == 0 ? 85 : options->quality;
    return true;
}

std::optional<std::vector<std::uint8_t>>
scale_bgra_to_rgba(const std::uint8_t *pixels, std::uint32_t width,
                   std::uint32_t height, std::uint32_t stride,
                   std::uint32_t max_width, std::uint32_t max_height,
                   std::uint32_t &out_width, std::uint32_t &out_height) {
    if (pixels == nullptr || width == 0 || height == 0 ||
        stride < static_cast<std::uint64_t>(width) * 4u) {
        return std::nullopt;
    }
    double scale = 1.0;
    if (max_width != 0 && width > max_width) {
        scale = std::min(scale,
                         static_cast<double>(max_width) / width);
    }
    if (max_height != 0 && height > max_height) {
        scale = std::min(scale,
                         static_cast<double>(max_height) / height);
    }
    std::uint32_t target_width = width;
    std::uint32_t target_height = height;
    if (scale < 1.0) {
        target_width = static_cast<std::uint32_t>(
            std::max<long long>(
                1, std::llround(static_cast<double>(width) * scale)));
        target_height = static_cast<std::uint32_t>(
            std::max<long long>(
                1, std::llround(static_cast<double>(height) * scale)));
        target_width = std::min(target_width, width);
        target_height = std::min(target_height, height);
    }
    std::vector<std::uint8_t> rgba(
        static_cast<std::size_t>(target_width) * target_height * 4u);
    if (target_width == width && target_height == height) {
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint8_t *src =
                pixels + static_cast<std::size_t>(y) * stride;
            std::uint8_t *dst =
                rgba.data() + static_cast<std::size_t>(y) *
                                  target_width * 4u;
            for (std::uint32_t x = 0; x < width; ++x) {
                dst[x * 4u] = src[x * 4u + 2u];
                dst[x * 4u + 1u] = src[x * 4u + 1u];
                dst[x * 4u + 2u] = src[x * 4u];
                dst[x * 4u + 3u] = src[x * 4u + 3u];
            }
        }
    } else if (width % target_width == 0 &&
               height % target_height == 0 &&
               static_cast<std::uint64_t>(width / target_width) *
                       (height / target_height) <=
                   16000000u) {
        const std::uint32_t ratio_x = width / target_width;
        const std::uint32_t ratio_y = height / target_height;
        const std::uint32_t count = ratio_x * ratio_y;
        const bool use_shift = count != 0 &&
                               (count & (count - 1u)) == 0;
        unsigned shift = 0;
        if (use_shift) {
            std::uint32_t value = count;
            while (value > 1u) {
                value >>= 1;
                ++shift;
            }
        }
        for (std::uint32_t y = 0; y < target_height; ++y) {
            const std::uint8_t *row =
                pixels + static_cast<std::size_t>(y) * ratio_y *
                             stride;
            for (std::uint32_t x = 0; x < target_width; ++x) {
                const std::uint8_t *base =
                    row + static_cast<std::size_t>(x) * ratio_x * 4u;
                std::uint32_t sums[4] = {};
                for (std::uint32_t sy = 0; sy < ratio_y; ++sy) {
                    const std::uint8_t *source =
                        base + static_cast<std::size_t>(sy) * stride;
                    for (std::uint32_t sx = 0; sx < ratio_x; ++sx) {
                        const std::uint8_t *pixel = source + sx * 4u;
                        sums[0] += pixel[2];
                        sums[1] += pixel[1];
                        sums[2] += pixel[0];
                        sums[3] += pixel[3];
                    }
                }
                std::uint8_t *dst =
                    rgba.data() +
                    (static_cast<std::size_t>(y) * target_width + x) *
                        4u;
                for (int channel = 0; channel < 4; ++channel) {
                    dst[channel] = use_shift
                                       ? static_cast<std::uint8_t>(
                                             sums[channel] >> shift)
                                       : static_cast<std::uint8_t>(
                                             sums[channel] / count);
                }
            }
        }
    } else {
        std::vector<std::uint64_t> x_offsets(target_width + 1);
        std::vector<std::uint64_t> y_offsets(target_height + 1);
        for (std::uint32_t x = 0; x <= target_width; ++x) {
            x_offsets[x] =
                static_cast<std::uint64_t>(x) * width / target_width;
        }
        for (std::uint32_t y = 0; y <= target_height; ++y) {
            y_offsets[y] =
                static_cast<std::uint64_t>(y) * height / target_height;
        }
        for (std::uint32_t y = 0; y < target_height; ++y) {
            const std::uint64_t y0 = y_offsets[y];
            const std::uint64_t y1 =
                std::max<std::uint64_t>(y0 + 1, y_offsets[y + 1]);
            for (std::uint32_t x = 0; x < target_width; ++x) {
                const std::uint64_t x0 = x_offsets[x];
                const std::uint64_t x1 =
                    std::max<std::uint64_t>(x0 + 1, x_offsets[x + 1]);
                std::uint64_t sums[4] = {};
                for (std::uint64_t sy = y0; sy < y1; ++sy) {
                    const std::uint8_t *src =
                        pixels + sy * stride;
                    for (std::uint64_t sx = x0; sx < x1; ++sx) {
                        const std::uint8_t *pixel = src + sx * 4u;
                        sums[0] += pixel[2];
                        sums[1] += pixel[1];
                        sums[2] += pixel[0];
                        sums[3] += pixel[3];
                    }
                }
                const std::uint64_t count =
                    (x1 - x0) * (y1 - y0);
                std::uint8_t *dst =
                    rgba.data() +
                    (static_cast<std::size_t>(y) * target_width + x) *
                        4u;
                for (int channel = 0; channel < 4; ++channel) {
                    dst[channel] = static_cast<std::uint8_t>(
                        sums[channel] / count);
                }
            }
        }
    }
    out_width = target_width;
    out_height = target_height;
    return rgba;
}

bool encode_png(const std::vector<std::uint8_t> &rgba,
                std::uint32_t width, std::uint32_t height,
                bool fast, std::uint8_t *&out_data,
                std::uint64_t &out_size) {
    return libliui::detail::encode_rgba8_png(
        rgba, width, height, fast, out_data, out_size);
}

bool encode_jpeg(const std::vector<std::uint8_t> &rgba,
                 std::uint32_t width, std::uint32_t height,
                 std::uint32_t quality, std::uint8_t *&out_data,
                 std::uint64_t &out_size) {
    tjhandle handle = tjInitCompress();
    if (handle == nullptr) {
        return false;
    }
    unsigned char *buffer = nullptr;
    unsigned long size = 0;
    const int result = tjCompress2(
        handle, rgba.data(), static_cast<int>(width),
        static_cast<int>(width * 4u), static_cast<int>(height),
        TJPF_RGBA, &buffer, &size, TJSAMP_420,
        static_cast<int>(quality), TJFLAG_ACCURATEDCT);
    tjDestroy(handle);
    if (result != 0 || buffer == nullptr || size == 0) {
        if (buffer != nullptr) {
            tjFree(buffer);
        }
        return false;
    }
    auto *copy = static_cast<std::uint8_t *>(std::malloc(size));
    if (copy == nullptr) {
        tjFree(buffer);
        return false;
    }
    std::memcpy(copy, buffer, size);
    tjFree(buffer);
    out_data = copy;
    out_size = static_cast<std::uint64_t>(size);
    return true;
}

libliui_result encode_bgra8(
    const std::uint8_t *pixels, std::uint32_t width,
    std::uint32_t height, std::uint32_t stride,
    const libliui_desktop_encode_options *options,
    libliui_desktop_encoded_image *out_image) {
    if (pixels == nullptr || out_image == nullptr ||
        out_image->struct_size < sizeof(*out_image) ||
        (out_image->data != nullptr || out_image->size != 0)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    PreviewOptions parsed;
    if (!parse_preview_options(options, parsed)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::uint32_t scaled_width = 0;
    std::uint32_t scaled_height = 0;
    auto rgba = scale_bgra_to_rgba(
        pixels, width, height, stride, parsed.max_width,
        parsed.max_height, scaled_width, scaled_height);
    if (!rgba) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::uint8_t *data = nullptr;
    std::uint64_t size = 0;
    const bool encoded =
        parsed.encoding == LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG
            ? encode_jpeg(*rgba, scaled_width, scaled_height,
                          parsed.quality, data, size)
            : encode_png(*rgba, scaled_width, scaled_height,
                         scaled_width != width ||
                             scaled_height != height,
                         data, size);
    if (!encoded) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    out_image->width = scaled_width;
    out_image->height = scaled_height;
    out_image->encoding = parsed.encoding;
    out_image->size = size;
    out_image->data = data;
    return LIBLIUI_RESULT_OK;
}

libliui_result ocr_bgra8(const std::uint8_t *pixels,
                         std::uint32_t width, std::uint32_t height,
                         std::uint32_t stride, const char *languages,
                         char **out_text) {
    if (pixels == nullptr || out_text == nullptr || width == 0 ||
        height == 0 ||
        stride < static_cast<std::uint64_t>(width) * 4u ||
        width > static_cast<std::uint32_t>(
                    std::numeric_limits<int>::max()) ||
        height > static_cast<std::uint32_t>(
                     std::numeric_limits<int>::max())) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::size_t rgb_size =
        static_cast<std::size_t>(width) * height * 3u;
    if (rgb_size / 3u / width != height) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::vector<std::uint8_t> rgb(rgb_size);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t *source =
            pixels + static_cast<std::size_t>(y) * stride;
        std::uint8_t *target =
            rgb.data() + static_cast<std::size_t>(y) * width * 3u;
        for (std::uint32_t x = 0; x < width; ++x) {
            target[x * 3u] = source[x * 4u + 2u];
            target[x * 3u + 1u] = source[x * 4u + 1u];
            target[x * 3u + 2u] = source[x * 4u];
        }
    }
    const char *language =
        languages != nullptr && languages[0] != '\0' ? languages : "eng";
    TessBaseAPI *api = TessBaseAPICreate();
    if (api == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    if (TessBaseAPIInit3(api, nullptr, language) != 0) {
        TessBaseAPIDelete(api);
        return LIBLIUI_RESULT_PLATFORM;
    }
    TessBaseAPISetImage(
        api, rgb.data(), static_cast<int>(width),
        static_cast<int>(height), 3,
        static_cast<int>(width * 3u));
    TessBaseAPISetSourceResolution(api, 96);
    char *raw = TessBaseAPIGetUTF8Text(api);
    if (raw == nullptr) {
        TessBaseAPIEnd(api);
        TessBaseAPIDelete(api);
        return LIBLIUI_RESULT_INTERNAL;
    }
    const std::size_t length = std::strlen(raw);
    char *text = static_cast<char *>(std::malloc(length + 1));
    if (text == nullptr) {
        TessDeleteText(raw);
        TessBaseAPIEnd(api);
        TessBaseAPIDelete(api);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(text, raw, length);
    text[length] = '\0';
    TessDeleteText(raw);
    TessBaseAPIEnd(api);
    TessBaseAPIDelete(api);
    *out_text = text;
    return LIBLIUI_RESULT_OK;
}

constexpr const char *window_query_interface =
    "org.libliui.DesktopWindowQuery";

struct WindowScriptReply {
    std::string payload;
    bool received = false;
};

int window_script_report(sd_bus_message *message, void *userdata,
                         sd_bus_error *) {
    auto *reply = static_cast<WindowScriptReply *>(userdata);
    const char *text = nullptr;
    const int read = sd_bus_message_read(message, "s", &text);
    if (read < 0) {
        return read;
    }
    if (reply != nullptr) {
        reply->payload = text != nullptr ? text : "";
        reply->received = true;
    }
    return sd_bus_reply_method_return(message, nullptr);
}

const sd_bus_vtable window_query_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Report", "s", "", window_script_report,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

std::atomic<std::uint64_t> window_script_sequence{1};

std::string replace_script_values(
    std::string script, std::string_view service_name,
    std::string_view object_path, std::string_view plugin_name,
    std::string_view target) {
    const auto replace = [&](std::string_view marker,
                             std::string_view value) {
        const std::string quoted = Json(value).dump();
        std::size_t position = 0;
        while ((position = script.find(marker, position)) !=
               std::string::npos) {
            script.replace(position, marker.size(), quoted);
            position += quoted.size();
        }
    };
    replace("@SERVICE@", service_name);
    replace("@PATH@", object_path);
    replace("@PLUGIN@", plugin_name);
    replace("@TARGET@", target);
    return script;
}

std::string normalize_window_id(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    for (const char character : value) {
        if (std::isspace(static_cast<unsigned char>(character))) {
            continue;
        }
        result.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(character))));
    }
    if (result.size() >= 2 && result.front() == '{' &&
        result.back() == '}') {
        result = result.substr(1, result.size() - 2);
    }
    return result;
}

std::uint32_t letter_keycode(char lower) {
    static constexpr std::uint32_t keys[] = {
        KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H,
        KEY_I, KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P,
        KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X,
        KEY_Y, KEY_Z,
    };
    return keys[static_cast<std::uint32_t>(lower - 'a')];
}

std::uint32_t digit_keycode(char digit) {
    static constexpr std::uint32_t keys[] = {
        KEY_0, KEY_1, KEY_2, KEY_3, KEY_4,
        KEY_5, KEY_6, KEY_7, KEY_8, KEY_9,
    };
    return keys[static_cast<std::uint32_t>(digit - '0')];
}

std::optional<std::uint32_t> keycode_for_name(std::string_view input) {
    std::string name;
    name.reserve(input.size());
    for (const char character : input) {
        if (!std::isspace(static_cast<unsigned char>(character))) {
            name.push_back(static_cast<char>(
                std::tolower(static_cast<unsigned char>(character))));
        }
    }
    if (name.empty()) {
        return std::nullopt;
    }
    if (name.size() == 1) {
        const char character = name[0];
        if (character >= 'a' && character <= 'z') {
            return letter_keycode(character);
        }
        if (character >= '0' && character <= '9') {
            return digit_keycode(character);
        }
        switch (character) {
        case '-':
            return KEY_MINUS;
        case '=':
            return KEY_EQUAL;
        case '[':
            return KEY_LEFTBRACE;
        case ']':
            return KEY_RIGHTBRACE;
        case '\\':
            return KEY_BACKSLASH;
        case ';':
            return KEY_SEMICOLON;
        case '\'':
            return KEY_APOSTROPHE;
        case '`':
            return KEY_GRAVE;
        case ',':
            return KEY_COMMA;
        case '.':
            return KEY_DOT;
        case '/':
            return KEY_SLASH;
        default:
            return std::nullopt;
        }
    }
    static constexpr std::pair<std::string_view, std::uint32_t> names[] = {
        {"enter", KEY_ENTER},          {"return", KEY_ENTER},
        {"esc", KEY_ESC},              {"escape", KEY_ESC},
        {"tab", KEY_TAB},              {"space", KEY_SPACE},
        {"backspace", KEY_BACKSPACE},  {"delete", KEY_DELETE},
        {"del", KEY_DELETE},           {"insert", KEY_INSERT},
        {"home", KEY_HOME},            {"end", KEY_END},
        {"pageup", KEY_PAGEUP},        {"pagedown", KEY_PAGEDOWN},
        {"up", KEY_UP},                {"down", KEY_DOWN},
        {"left", KEY_LEFT},            {"right", KEY_RIGHT},
        {"shift", KEY_LEFTSHIFT},      {"leftshift", KEY_LEFTSHIFT},
        {"rightshift", KEY_RIGHTSHIFT},
        {"ctrl", KEY_LEFTCTRL},        {"control", KEY_LEFTCTRL},
        {"leftctrl", KEY_LEFTCTRL},    {"rightctrl", KEY_RIGHTCTRL},
        {"alt", KEY_LEFTALT},          {"leftalt", KEY_LEFTALT},
        {"rightalt", KEY_RIGHTALT},
        {"meta", KEY_LEFTMETA},        {"super", KEY_LEFTMETA},
        {"win", KEY_LEFTMETA},         {"leftmeta", KEY_LEFTMETA},
        {"rightmeta", KEY_RIGHTMETA},
        {"capslock", KEY_CAPSLOCK},    {"numlock", KEY_NUMLOCK},
        {"pause", KEY_PAUSE},          {"print", KEY_SYSRQ},
        {"menu", KEY_MENU},            {"compose", KEY_COMPOSE},
    };
    for (const auto &[candidate, code] : names) {
        if (name == candidate) {
            return code;
        }
    }
    if (name.size() >= 2 && name.size() <= 3 && name[0] == 'f') {
        int number = 0;
        for (std::size_t index = 1; index < name.size(); ++index) {
            if (name[index] < '0' || name[index] > '9') {
                return std::nullopt;
            }
            number = number * 10 + (name[index] - '0');
        }
        static constexpr std::uint32_t function_keys[] = {
            KEY_F1,  KEY_F2,  KEY_F3,  KEY_F4,  KEY_F5,  KEY_F6,
            KEY_F7,  KEY_F8,  KEY_F9,  KEY_F10, KEY_F11, KEY_F12,
        };
        if (number >= 1 && number <= 12) {
            return function_keys[number - 1];
        }
    }
    return std::nullopt;
}

bool ascii_key(char character, std::uint32_t &code, bool &shift) {
    shift = false;
    if (character >= 'a' && character <= 'z') {
        code = letter_keycode(character);
        return true;
    }
    if (character >= 'A' && character <= 'Z') {
        code = letter_keycode(static_cast<char>(
            character - 'A' + 'a'));
        shift = true;
        return true;
    }
    if (character >= '0' && character <= '9') {
        code = digit_keycode(character);
        return true;
    }
    switch (character) {
    case ' ':
        code = KEY_SPACE;
        return true;
    case '\n':
        code = KEY_ENTER;
        return true;
    case '\t':
        code = KEY_TAB;
        return true;
    case '-':
        code = KEY_MINUS;
        return true;
    case '=':
        code = KEY_EQUAL;
        return true;
    case '[':
        code = KEY_LEFTBRACE;
        return true;
    case ']':
        code = KEY_RIGHTBRACE;
        return true;
    case '\\':
        code = KEY_BACKSLASH;
        return true;
    case ';':
        code = KEY_SEMICOLON;
        return true;
    case '\'':
        code = KEY_APOSTROPHE;
        return true;
    case '`':
        code = KEY_GRAVE;
        return true;
    case ',':
        code = KEY_COMMA;
        return true;
    case '.':
        code = KEY_DOT;
        return true;
    case '/':
        code = KEY_SLASH;
        return true;
    case '!':
        code = KEY_1;
        shift = true;
        return true;
    case '@':
        code = KEY_2;
        shift = true;
        return true;
    case '#':
        code = KEY_3;
        shift = true;
        return true;
    case '$':
        code = KEY_4;
        shift = true;
        return true;
    case '%':
        code = KEY_5;
        shift = true;
        return true;
    case '^':
        code = KEY_6;
        shift = true;
        return true;
    case '&':
        code = KEY_7;
        shift = true;
        return true;
    case '*':
        code = KEY_8;
        shift = true;
        return true;
    case '(':
        code = KEY_9;
        shift = true;
        return true;
    case ')':
        code = KEY_0;
        shift = true;
        return true;
    case '_':
        code = KEY_MINUS;
        shift = true;
        return true;
    case '+':
        code = KEY_EQUAL;
        shift = true;
        return true;
    case '{':
        code = KEY_LEFTBRACE;
        shift = true;
        return true;
    case '}':
        code = KEY_RIGHTBRACE;
        shift = true;
        return true;
    case '|':
        code = KEY_BACKSLASH;
        shift = true;
        return true;
    case ':':
        code = KEY_SEMICOLON;
        shift = true;
        return true;
    case '"':
        code = KEY_APOSTROPHE;
        shift = true;
        return true;
    case '~':
        code = KEY_GRAVE;
        shift = true;
        return true;
    case '<':
        code = KEY_COMMA;
        shift = true;
        return true;
    case '>':
        code = KEY_DOT;
        shift = true;
        return true;
    case '?':
        code = KEY_SLASH;
        shift = true;
        return true;
    default:
        return false;
    }
}

std::string window_list_script(std::string_view service_name,
                               std::string_view object_path,
                               std::string_view plugin_name) {
    constexpr std::string_view script = R"JS(
(function() {
    var serviceName = @SERVICE@;
    var objectPath = @PATH@;
    var pluginName = @PLUGIN@;
    var callbackInterface = "org.libliui.DesktopWindowQuery";
    function read(obj, key) {
        try {
            if (obj === null || obj === undefined) return null;
            var value = obj[key];
            if (value === null || value === undefined ||
                typeof value === "function") return null;
            if (typeof value === "string" || typeof value === "number" ||
                typeof value === "boolean") return value;
            try {
                if (typeof value.toString === "function")
                    return value.toString();
            } catch (error) {}
            return null;
        } catch (error) { return null; }
    }
    function rect(obj) {
        if (obj === null || obj === undefined) return null;
        return {x: read(obj, "x"), y: read(obj, "y"),
                width: read(obj, "width"), height: read(obj, "height")};
    }
    function geometry(window, key) {
        try { return rect(window[key]); } catch (error) { return null; }
    }
    function listWindows() {
        try {
            if (typeof workspace.windowList === "function")
                return workspace.windowList();
        } catch (error) {}
        try {
            if (typeof workspace.clientList === "function")
                return workspace.clientList();
        } catch (error) {}
        try {
            if (workspace.stackingOrder &&
                typeof workspace.stackingOrder.length === "number")
                return workspace.stackingOrder;
        } catch (error) {}
        return [];
    }
    function send(payload) {
        payload.backend = "kwin";
        payload.plugin = pluginName;
        callDBus(serviceName, objectPath, callbackInterface, "Report",
                 JSON.stringify(payload));
    }
    try {
        var activeWindow = null;
        try {
            activeWindow = ("activeWindow" in workspace)
                ? workspace.activeWindow : workspace.activeClient;
        } catch (error) {}
        var activeId = null;
        if (activeWindow !== null && activeWindow !== undefined) {
            activeId = read(activeWindow, "uuid") ||
                       read(activeWindow, "internalId");
        }
        var windows = listWindows().map(function(window) {
            var uuid = read(window, "uuid");
            var internalId = read(window, "internalId");
            return {
                id: uuid || internalId,
                internal_id: internalId,
                title: read(window, "caption"),
                app_id: read(window, "desktopFileName") ||
                        read(window, "desktopFile") ||
                        read(window, "resourceClass"),
                wm_class: read(window, "resourceClass") ||
                          read(window, "windowClass") ||
                          read(window, "resourceName"),
                pid: read(window, "pid"),
                active: read(window, "active") === true ||
                        window === activeWindow,
                minimized: read(window, "minimized") === true,
                normal: read(window, "normalWindow") === true,
                dock: read(window, "dock") === true,
                desktop_window: read(window, "desktopWindow") === true,
                skip_taskbar: read(window, "skipTaskbar") === true,
                frame_geometry: geometry(window, "frameGeometry"),
                client_geometry: geometry(window, "clientGeometry"),
                buffer_geometry: geometry(window, "bufferGeometry")
            };
        });
        var desktop = null;
        try { desktop = rect(workspace.virtualScreenGeometry); }
        catch (error) {}
        var screens = [];
        try {
            if (workspace.screens) {
                screens = workspace.screens.map(function(output) {
                    return {
                        name: read(output, "name"),
                        geometry: geometry(output, "geometry"),
                        device_pixel_ratio:
                            read(output, "devicePixelRatio")
                    };
                });
            }
        } catch (error) {}
        var activeOutput = null;
        try {
            var output = ("activeScreen" in workspace)
                ? workspace.activeScreen
                : (("activeOutput" in workspace)
                    ? workspace.activeOutput : null);
            if (output !== null && output !== undefined) {
                activeOutput = {
                    name: read(output, "name"),
                    geometry: geometry(output, "geometry"),
                    device_pixel_ratio:
                        read(output, "devicePixelRatio")
                };
            }
        } catch (error) {}
        send({schema: 1, coordinate_space: "logical", error: null,
              desktop: desktop, active_window_id: activeId,
              screens: screens, active_output: activeOutput,
              windows: windows});
    } catch (error) {
        send({schema: 1, coordinate_space: "logical",
              error: String(error), windows: []});
    }
})();
)JS";
    return replace_script_values(std::string(script), service_name,
                                 object_path, plugin_name, {});
}

std::string window_activate_script(std::string_view service_name,
                                   std::string_view object_path,
                                   std::string_view plugin_name,
                                   std::string_view target) {
    constexpr std::string_view script = R"JS(
(function() {
    var serviceName = @SERVICE@;
    var objectPath = @PATH@;
    var pluginName = @PLUGIN@;
    var target = @TARGET@;
    var callbackInterface = "org.libliui.DesktopWindowQuery";
    function read(obj, key) {
        try {
            if (obj === null || obj === undefined) return null;
            var value = obj[key];
            if (value === null || value === undefined ||
                typeof value === "function") return null;
            if (typeof value === "string" || typeof value === "number" ||
                typeof value === "boolean") return value;
            try {
                if (typeof value.toString === "function")
                    return value.toString();
            } catch (error) {}
            return null;
        } catch (error) { return null; }
    }
    function normalize(value) {
        if (value === null || value === undefined) return null;
        var text = String(value).trim().toLowerCase();
        if (text.charAt(0) === "{" &&
            text.charAt(text.length - 1) === "}") {
            text = text.substring(1, text.length - 1);
        }
        return text.length > 0 ? text : null;
    }
    function listWindows() {
        try {
            if (typeof workspace.windowList === "function")
                return workspace.windowList();
        } catch (error) {}
        try {
            if (typeof workspace.clientList === "function")
                return workspace.clientList();
        } catch (error) {}
        try {
            if (workspace.stackingOrder &&
                typeof workspace.stackingOrder.length === "number")
                return workspace.stackingOrder;
        } catch (error) {}
        return [];
    }
    function send(payload) {
        payload.backend = "kwin";
        payload.plugin = pluginName;
        callDBus(serviceName, objectPath, callbackInterface, "Report",
                 JSON.stringify(payload));
    }
    try {
        var windows = listWindows();
        var targetWindow = null;
        for (var i = 0; i < windows.length; ++i) {
            if (normalize(read(windows[i], "uuid")) === target ||
                normalize(read(windows[i], "internalId")) === target) {
                targetWindow = windows[i];
                break;
            }
        }
        if (targetWindow === null)
            throw new Error("window not found: " + target);
        try { targetWindow.minimized = false; } catch (error) {}
        try {
            if (targetWindow.desktops && targetWindow.desktops.length > 0)
                workspace.currentDesktop = targetWindow.desktops[0];
        } catch (error) {}
        var activated = false;
        var activationError = null;
        if ("activeWindow" in workspace) {
            try {
                workspace.activeWindow = targetWindow;
                activated = true;
            } catch (error) { activationError = String(error); }
        }
        if (!activated && "activeClient" in workspace) {
            try {
                workspace.activeClient = targetWindow;
                activated = true;
            } catch (error) { activationError = String(error); }
        }
        if (!activated)
            throw new Error(activationError ||
                            "window activation is unavailable");
        send({schema: 1, ok: true, window_id: target, error: null});
    } catch (error) {
        send({schema: 1, ok: false, window_id: target,
              error: String(error)});
    }
})();
)JS";
    return replace_script_values(std::string(script), service_name,
                                 object_path, plugin_name, target);
}

using WindowScriptBuilder =
    std::function<std::string(std::string_view, std::string_view,
                              std::string_view)>;

libliui_result run_kwin_script(const WindowScriptBuilder &builder,
                               std::string &out_json) {
    out_json.clear();
    sd_bus *callback_bus = nullptr;
    sd_bus *control_bus = nullptr;
    sd_bus_slot *slot = nullptr;
    sd_bus_message *reply = nullptr;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    WindowScriptReply script_reply;
    std::string script_path;
    bool loaded = false;
    const std::uint64_t sequence =
        window_script_sequence.fetch_add(1);
    const std::string plugin_name =
        "libliui_window_" + std::to_string(::getpid()) + "_" +
        std::to_string(sequence);
    const std::string object_path =
        "/org/libliui/desktop/window_query/" +
        std::to_string(::getpid()) + "_" + std::to_string(sequence);
    auto finish = [&]() {
        if (reply != nullptr) {
            sd_bus_message_unref(reply);
            reply = nullptr;
        }
        sd_bus_error_free(&error);
        if (slot != nullptr) {
            sd_bus_slot_unref(slot);
            slot = nullptr;
        }
        if (callback_bus != nullptr) {
            sd_bus_flush_close_unref(callback_bus);
            callback_bus = nullptr;
        }
        if (control_bus != nullptr) {
            if (loaded) {
                sd_bus_message *unload = nullptr;
                sd_bus_error unload_error = SD_BUS_ERROR_NULL;
                (void)sd_bus_call_method(
                    control_bus, "org.kde.KWin", "/Scripting",
                    "org.kde.kwin.Scripting", "unloadScript",
                    &unload_error, &unload, "s",
                    script_path.empty() ? "" : plugin_name.c_str());
                sd_bus_message_unref(unload);
                sd_bus_error_free(&unload_error);
            }
            sd_bus_flush_close_unref(control_bus);
            control_bus = nullptr;
        }
        if (!script_path.empty()) {
            (void)::unlink(script_path.c_str());
        }
    };
    if (sd_bus_open_user(&callback_bus) < 0 ||
        callback_bus == nullptr) {
        finish();
        return LIBLIUI_RESULT_PLATFORM;
    }
    (void)sd_bus_set_method_call_timeout(callback_bus, 3'000'000);
    const char *unique_name = nullptr;
    if (sd_bus_get_unique_name(callback_bus, &unique_name) < 0 ||
        unique_name == nullptr ||
        sd_bus_add_object_vtable(
            callback_bus, &slot, object_path.c_str(),
            window_query_interface, window_query_vtable,
            &script_reply) < 0) {
        finish();
        return LIBLIUI_RESULT_PLATFORM;
    }
    const std::string service_name(unique_name);
    std::string script;
    try {
        script = builder(service_name, object_path, plugin_name);
    } catch (...) {
        finish();
        return LIBLIUI_RESULT_INTERNAL;
    }
    script_path = "/tmp/" + plugin_name + ".js";
    {
        std::ofstream file(script_path,
                           std::ios::binary | std::ios::trunc);
        if (!file) {
            finish();
            return LIBLIUI_RESULT_PLATFORM;
        }
        file.write(script.data(),
                   static_cast<std::streamsize>(script.size()));
        if (!file) {
            finish();
            return LIBLIUI_RESULT_PLATFORM;
        }
    }
    if (sd_bus_open_user(&control_bus) < 0 ||
        control_bus == nullptr) {
        finish();
        return LIBLIUI_RESULT_PLATFORM;
    }
    (void)sd_bus_set_method_call_timeout(control_bus, 3'000'000);
    int result = sd_bus_call_method(
        control_bus, "org.kde.KWin", "/Scripting",
        "org.kde.kwin.Scripting", "loadScript", &error, &reply,
        "ss", script_path.c_str(), plugin_name.c_str());
    if (result < 0) {
        finish();
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    loaded = true;
    sd_bus_message_unref(reply);
    reply = nullptr;
    sd_bus_error_free(&error);
    error = SD_BUS_ERROR_NULL;
    result = sd_bus_call_method(
        control_bus, "org.kde.KWin", "/Scripting",
        "org.kde.kwin.Scripting", "start", &error, &reply, nullptr);
    if (result < 0) {
        finish();
        return LIBLIUI_RESULT_PLATFORM;
    }
    sd_bus_message_unref(reply);
    reply = nullptr;
    sd_bus_error_free(&error);
    error = SD_BUS_ERROR_NULL;
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!script_reply.received) {
        const int processed = sd_bus_process(callback_bus, nullptr);
        if (processed < 0) {
            finish();
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (processed > 0) {
            continue;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            finish();
            return LIBLIUI_RESULT_PLATFORM;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::microseconds>(
                deadline - now)
                .count();
        if (sd_bus_wait(callback_bus,
                        static_cast<std::uint64_t>(
                            std::max<std::int64_t>(remaining, 0))) < 0) {
            finish();
            return LIBLIUI_RESULT_PLATFORM;
        }
    }
    out_json = script_reply.payload;
    finish();
    return LIBLIUI_RESULT_OK;
}

libliui_result enqueue_input(libliui_desktop_session *session,
                             DesktopInputEvent event) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!session->eis_active.load()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    std::uint32_t required_bit = 0;
    switch (event.kind) {
        case DesktopInputKind::pointer_absolute:
        case DesktopInputKind::pointer_relative:
        case DesktopInputKind::button:
        case DesktopInputKind::scroll:
        case DesktopInputKind::scroll_stop:
            required_bit = LIBLIUI_DESKTOP_INPUT_POINTER;
            break;
        case DesktopInputKind::keycode:
            required_bit = LIBLIUI_DESKTOP_INPUT_KEYBOARD;
            break;
        case DesktopInputKind::text:
            if (!session->text_ready.load()) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            break;
        case DesktopInputKind::touch:
            required_bit = LIBLIUI_DESKTOP_INPUT_TOUCH;
            break;
    }
    if (required_bit != 0 &&
        (session->input_ready_bits.load() & required_bit) == 0) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    std::string target_mapping;
    {
        std::lock_guard lock(session->stream_mutex);
        if (event.kind == DesktopInputKind::pointer_absolute &&
            !session->streams.empty()) {
            if (event.stream_index >= session->streams.size()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            target_mapping =
                session->streams[event.stream_index].mapping_id;
        } else if (session->streams.size() == 1 &&
                   session->streams[0].source_type ==
                       LIBLIUI_DESKTOP_SOURCE_WINDOW) {
            target_mapping = session->streams[0].mapping_id;
        }
    }
    if (!target_mapping.empty()) {
        std::lock_guard lock(session->mapping_mutex);
        if (!session->ready_mappings.contains(target_mapping)) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
    }
    std::lock_guard lock(session->eis_mutex);
    session->input_queue.push_back(event);
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" libliui_result
libliui_desktop_encode_bgra8(const std::uint8_t *pixels,
                             std::uint32_t width, std::uint32_t height,
                             std::uint32_t stride,
                             const libliui_desktop_encode_options *options,
                             libliui_desktop_encoded_image *out_image) {
    return encode_bgra8(pixels, width, height, stride, options,
                        out_image);
}

extern "C" libliui_result
libliui_desktop_frame_encode(const libliui_desktop_frame *frame,
                             const libliui_desktop_encode_options *options,
                             libliui_desktop_encoded_image *out_image) {
    if (frame == nullptr || frame->data == nullptr ||
        frame->data->pixels.empty()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_desktop_frame_info &info = frame->data->info;
    return encode_bgra8(frame->data->pixels.data(), info.width,
                        info.height, info.stride, options, out_image);
}

extern "C" void
libliui_desktop_encoded_image_free(libliui_desktop_encoded_image *image) {
    if (image == nullptr) {
        return;
    }
    std::free(image->data);
    image->data = nullptr;
    image->size = 0;
}

extern "C" libliui_result
libliui_desktop_ocr_bgra8(const std::uint8_t *pixels,
                          std::uint32_t width, std::uint32_t height,
                          std::uint32_t stride, const char *languages,
                          char **out_text) {
    if (out_text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_text = nullptr;
    return ocr_bgra8(pixels, width, height, stride, languages,
                     out_text);
}

extern "C" libliui_result
libliui_desktop_frame_ocr(const libliui_desktop_frame *frame,
                          const char *languages, char **out_text) {
    if (frame == nullptr || frame->data == nullptr ||
        frame->data->pixels.empty() || out_text == nullptr) {
        if (out_text != nullptr) {
            *out_text = nullptr;
        }
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_text = nullptr;
    const libliui_desktop_frame_info &info = frame->data->info;
    return ocr_bgra8(frame->data->pixels.data(), info.width,
                     info.height, info.stride, languages, out_text);
}

extern "C" libliui_result
libliui_desktop_windows_json(char **out_json) {
    if (out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    std::string json;
    const libliui_result result = run_kwin_script(
        [](std::string_view service_name, std::string_view object_path,
           std::string_view plugin_name) {
            return window_list_script(service_name, object_path,
                                      plugin_name);
        },
        json);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    try {
        const Json parsed = Json::parse(json);
        if (!parsed.is_object()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    char *buffer = static_cast<char *>(std::malloc(json.size() + 1));
    if (buffer == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(buffer, json.data(), json.size());
    buffer[json.size()] = '\0';
    *out_json = buffer;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_desktop_activate_window_json(const char *window_id,
                                     char **out_json) {
    if (window_id == nullptr || window_id[0] == '\0' ||
        out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    const std::string target = normalize_window_id(window_id);
    if (target.empty()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::string json;
    const libliui_result result = run_kwin_script(
        [target](std::string_view service_name,
                 std::string_view object_path,
                 std::string_view plugin_name) {
            return window_activate_script(service_name, object_path,
                                          plugin_name, target);
        },
        json);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    try {
        const Json parsed = Json::parse(json);
        if (!parsed.is_object()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    char *buffer = static_cast<char *>(std::malloc(json.size() + 1));
    if (buffer == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(buffer, json.data(), json.size());
    buffer[json.size()] = '\0';
    *out_json = buffer;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_desktop_session_pointer_motion_absolute(
    libliui_desktop_session *session, std::uint32_t stream_index,
    double x, double y) {
    DesktopInputEvent event;
    event.kind = DesktopInputKind::pointer_absolute;
    event.stream_index = stream_index;
    event.x = x;
    event.y = y;
    return enqueue_input(session, event);
}

extern "C" libliui_result
libliui_desktop_session_pointer_motion_relative(
    libliui_desktop_session *session, double x, double y) {
    DesktopInputEvent event;
    event.kind = DesktopInputKind::pointer_relative;
    event.x = x;
    event.y = y;
    return enqueue_input(session, event);
}

extern "C" libliui_result
libliui_desktop_session_pointer_button(libliui_desktop_session *session,
                                       std::uint32_t button, int pressed) {
    DesktopInputEvent event;
    event.kind = DesktopInputKind::button;
    event.code = button;
    event.pressed = pressed != 0;
    return enqueue_input(session, event);
}

extern "C" libliui_result
libliui_desktop_session_pointer_scroll(libliui_desktop_session *session,
                                       double x, double y, int finish) {
    DesktopInputEvent event;
    event.kind = finish != 0 ? DesktopInputKind::scroll_stop
                             : DesktopInputKind::scroll;
    event.x = x;
    event.y = y;
    return enqueue_input(session, event);
}

extern "C" libliui_result
libliui_desktop_session_keycode(libliui_desktop_session *session,
                                std::uint32_t keycode, int pressed) {
    DesktopInputEvent event;
    event.kind = DesktopInputKind::keycode;
    event.code = keycode;
    event.pressed = pressed != 0;
    return enqueue_input(session, event);
}

extern "C" libliui_result
libliui_desktop_keycode_from_name(const char *name,
                                  std::uint32_t *out_keycode) {
    if (name == nullptr || out_keycode == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto code = keycode_for_name(name);
    if (!code) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_keycode = *code;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_desktop_session_key(libliui_desktop_session *session,
                            const char *name, int pressed) {
    std::uint32_t code = 0;
    const libliui_result result =
        libliui_desktop_keycode_from_name(name, &code);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    return libliui_desktop_session_keycode(session, code, pressed);
}

extern "C" libliui_result
libliui_desktop_session_keycombo(libliui_desktop_session *session,
                                 const char *combo) {
    if (session == nullptr || combo == nullptr || combo[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::vector<std::uint32_t> codes;
    std::string_view remaining(combo);
    while (true) {
        const std::size_t separator = remaining.find('+');
        const std::string_view token = remaining.substr(0, separator);
        const auto code = keycode_for_name(token);
        if (!code) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        codes.push_back(*code);
        if (separator == std::string_view::npos) {
            break;
        }
        remaining = remaining.substr(separator + 1);
        if (remaining.empty()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    if (codes.empty()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (std::size_t index = 0; index + 1 < codes.size(); ++index) {
        const libliui_result result = libliui_desktop_session_keycode(
            session, codes[index], 1);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const libliui_result press = libliui_desktop_session_keycode(
        session, codes.back(), 1);
    if (press != LIBLIUI_RESULT_OK) {
        return press;
    }
    const libliui_result release = libliui_desktop_session_keycode(
        session, codes.back(), 0);
    for (std::size_t index = codes.size() - 1; index > 0; --index) {
        (void)libliui_desktop_session_keycode(
            session, codes[index - 1], 0);
    }
    return release;
}

extern "C" libliui_result
libliui_desktop_session_text(libliui_desktop_session *session,
                             const char *utf8, std::uint32_t mode) {
    if (session == nullptr || utf8 == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    bool ascii = true;
    for (const unsigned char *cursor =
             reinterpret_cast<const unsigned char *>(utf8);
         *cursor != 0; ++cursor) {
        if (*cursor >= 0x80u) {
            ascii = false;
            break;
        }
    }
    if (mode == 0) {
        mode = ascii ? LIBLIUI_DESKTOP_TEXT_MODE_KEYBOARD
                     : LIBLIUI_DESKTOP_TEXT_MODE_TEXT;
    }
    if (mode != LIBLIUI_DESKTOP_TEXT_MODE_KEYBOARD &&
        mode != LIBLIUI_DESKTOP_TEXT_MODE_CLIPBOARD &&
        mode != LIBLIUI_DESKTOP_TEXT_MODE_TEXT) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8[0] == '\0') {
        return LIBLIUI_RESULT_OK;
    }
    if (mode == LIBLIUI_DESKTOP_TEXT_MODE_CLIPBOARD) {
        // Clipboard text injection overwrote the user's clipboard. Keep the
        // enum value for ABI/source compatibility but fail closed.
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (mode == LIBLIUI_DESKTOP_TEXT_MODE_TEXT) {
        if (!session->text_ready.load()) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        DesktopInputEvent event;
        event.kind = DesktopInputKind::text;
        event.text = utf8;
        return enqueue_input(session, std::move(event));
    }
    if ((session->input_ready_bits.load() &
         LIBLIUI_DESKTOP_INPUT_KEYBOARD) == 0) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    std::vector<std::pair<std::uint32_t, bool>> actions;
    for (const unsigned char *cursor =
             reinterpret_cast<const unsigned char *>(utf8);
         *cursor != 0; ++cursor) {
        if (*cursor >= 0x80u) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        const char character = static_cast<char>(*cursor);
        if (character == '\r') {
            continue;
        }
        std::uint32_t code = 0;
        bool shift = false;
        if (!ascii_key(character, code, shift)) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        actions.emplace_back(code, shift);
    }
    for (const auto &[code, shift] : actions) {
        if (shift) {
            const libliui_result result =
                libliui_desktop_session_keycode(
                    session, KEY_LEFTSHIFT, 1);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        const libliui_result press =
            libliui_desktop_session_keycode(session, code, 1);
        if (press != LIBLIUI_RESULT_OK) {
            if (shift) {
                (void)libliui_desktop_session_keycode(
                    session, KEY_LEFTSHIFT, 0);
            }
            return press;
        }
        const libliui_result release =
            libliui_desktop_session_keycode(session, code, 0);
        if (shift) {
            const libliui_result shift_release =
                libliui_desktop_session_keycode(
                    session, KEY_LEFTSHIFT, 0);
            if (release == LIBLIUI_RESULT_OK) {
                if (shift_release != LIBLIUI_RESULT_OK) {
                    return shift_release;
                }
            }
        }
        if (release != LIBLIUI_RESULT_OK) {
            return release;
        }
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_desktop_session_touch(libliui_desktop_session *session,
                              std::uint32_t id, double x, double y,
                              std::uint32_t phase) {
    if (phase > LIBLIUI_DESKTOP_TOUCH_CANCEL ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    DesktopInputEvent event;
    event.kind = DesktopInputKind::touch;
    event.code = id;
    event.x = x;
    event.y = y;
    event.touch_phase = phase;
    return enqueue_input(session, event);
}
