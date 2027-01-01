#include <algorithm>
#include <deque>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <sys/epoll.h>

#include <linux/input-event-codes.h>
#include <nlohmann/json.hpp>

#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "core/loop.hpp"
#include "libliui/agency/agency.h"
#include "libliui/agency_host/host.h"
#include "libliui/ui_agency/auto_projection.hpp"
#include "libliui/ui_agency/projection.h"
#include "gfx/context.hpp"
#include "gfx/renderer.hpp"
#include "text/atlas.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/pointer_input.hpp"
#include "ui/tablet_pointer.hpp"
#include "ui/accessibility.hpp"
#include "ui/theme.hpp"
#include "ui/touch_pointer.hpp"
#include "ui/ui.hpp"
#include "wl/clipboard.hpp"
#include "wl/display.hpp"
#include "wl/window.hpp"

#include "../common/agency_frame_snapshot.hpp"

namespace {

using libliui::ui::Align;
using libliui::ui::ButtonKind;
using libliui::ui::Color;
using libliui::ui::FrameInput;
using libliui::ui::Id;
using libliui::ui::Painter;
using libliui::ui::Rect;
using libliui::ui::TextStyle;
using libliui::ui::Theme;

struct AgentPendingPrompt {
    libliui_agency_authorization authorization{};
    std::uint32_t selected_capabilities = 0;
};

struct NotepadState {
    enum class Dialog { none, open, save_as, about, find };

    std::string path = "notes.txt";
    std::string text;
    std::string saved_text;
    std::string status = "就绪";
    bool dark = false;
    bool text_shadow = false;
    bool word_wrap = false;
    bool show_status = true;
    float font_size = 14.0f;
    float oversample = 2.0f;
    Dialog dialog = Dialog::none;
    std::string dialog_path;
    std::vector<std::string> undo;
    std::vector<std::string> redo;
    std::string find_text;
    std::size_t find_cursor = 0;
    bool initial_focus = false;
    bool agent_protocol_available = false;
    bool agent_protocol_enabled = false;
    bool agent_protocol_ask = false;
    bool agent_protocol_remember = false;
    bool settings_panel_open = false;
    std::vector<libliui_agency_client_info> agent_clients;
    std::optional<AgentPendingPrompt> agent_prompt;
    std::deque<AgentPendingPrompt> agent_prompt_queue;
    bool agent_prompt_auto_open_suppressed = false;
    bool shadow_panel_open = false;
    bool shadow_panel_dragging = false;
    float shadow_panel_x = 720.0f;
    float shadow_panel_y = 72.0f;
    float shadow_panel_grab_x = 0.0f;
    float shadow_panel_grab_y = 0.0f;
};

namespace {
void sync_agent_prompt_front(NotepadState &state) {
    if (state.agent_prompt_queue.empty()) {
        state.agent_prompt.reset();
    } else if (!state.agent_prompt.has_value() ||
               state.agent_prompt->authorization.request_id !=
                   state.agent_prompt_queue.front().authorization.request_id) {
        // Only load a different card's default capabilities; never overwrite the
        // user's live selected_capabilities toggles on the currently shown card.
        state.agent_prompt = state.agent_prompt_queue.front();
    }
}

void decide_one_authorization(libliui_agency_host *host,
                              const AgentPendingPrompt &prompt, bool allow) {
    if (host != nullptr) {
        (void)libliui_agency_host_decide_authorization(
            host, prompt.authorization.request_id,
            allow ? LIBLIUI_AGENCY_AUTHORIZATION_ALLOW
                  : LIBLIUI_AGENCY_AUTHORIZATION_DENY,
            allow ? prompt.selected_capabilities : 0u);
    }
}

void clear_agent_prompt_queue_decide(NotepadState &state,
                                     libliui_agency_host *host, bool allow) {
    for (const AgentPendingPrompt &p : state.agent_prompt_queue) {
        decide_one_authorization(host, p, allow);
    }
    state.agent_prompt_queue.clear();
    state.agent_prompt.reset();
}

void resolve_front_agent_prompt(NotepadState &state,
                                libliui_agency_host *host, bool allow) {
    if (state.agent_prompt.has_value()) {
        decide_one_authorization(host, *state.agent_prompt, allow);
    }
    if (!state.agent_prompt_queue.empty()) {
        state.agent_prompt_queue.pop_front();
    }
    sync_agent_prompt_front(state);
}

void close_settings_panel_keep_queue(NotepadState &state) {
    state.settings_panel_open = false;
    state.agent_prompt.reset();
    state.agent_prompt_auto_open_suppressed = true;
}
} // namespace


struct AgentProtocolConfig {
    bool remember = false;
    bool enabled = false;
    bool ask = false;
};

std::filesystem::path agent_protocol_config_path() {
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && xdg[0] != '\0') {
        return std::filesystem::path(xdg) / "libliui" /
               "notepad-agent-protocol.conf";
    }
    const char *home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0') {
        return std::filesystem::path(home) / ".config" / "libliui" /
               "notepad-agent-protocol.conf";
    }
    return {};
}

AgentProtocolConfig load_agent_protocol_config() {
    AgentProtocolConfig config;
    const std::filesystem::path path = agent_protocol_config_path();
    if (path.empty()) {
        return config;
    }
    std::ifstream input(path);
    if (!input) {
        return config;
    }
    std::string line;
    while (std::getline(input, line)) {
        if (line == "remember=1") {
            config.remember = true;
        } else if (line == "enabled=1") {
            config.enabled = true;
        } else if (line == "ask=1") {
            config.ask = true;
        }
    }
    return config;
}

void save_agent_protocol_config(const NotepadState &state) {
    const std::filesystem::path path = agent_protocol_config_path();
    if (path.empty()) {
        return;
    }
    std::error_code error;
    if (!state.agent_protocol_remember) {
        std::filesystem::remove(path, error);
        return;
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), error);
        if (error) {
            return;
        }
    }
    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        return;
    }
    output << "remember=1\n"
           << "enabled=" << (state.agent_protocol_enabled ? 1 : 0)
           << "\nask=" << (state.agent_protocol_ask ? 1 : 0) << "\n";
    output.close();
    std::filesystem::permissions(
        path,
        std::filesystem::perms::owner_read |
            std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace, error);
}

struct NotepadAgencyRuntime {
    libliui_agency_host *host = nullptr;
    libliui_ui_agency *bridge = nullptr;
    libliui::ui::Ui *ui = nullptr;
    libliui::wl::Window *window = nullptr;
    NotepadState *state = nullptr;
    std::function<void()> *schedule_render = nullptr;
    std::function<void()> save_document;
    std::function<void()> new_document;
    libliui_example::AgencyFrameSnapshot frame_snapshot;
    std::optional<libliui::ui_agency::AutoProjection<libliui::ui::Ui>>
        automatic_projection;

    ~NotepadAgencyRuntime() {
        automatic_projection.reset();
        frame_snapshot.detach();
        if (bridge != nullptr) {
            libliui_ui_agency_destroy(bridge);
        }
        if (host != nullptr) {
            libliui_agency_host_destroy(host);
        }
    }
};

libliui_result LIBLIUI_CALL notepad_ui_action_args(
    void *userdata, std::uint64_t ui_id, const char *action,
    const char *args_json) {
    auto *runtime = static_cast<NotepadAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->ui == nullptr || action == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const std::string_view action_name(action);
    if (action_name == "focus") {
        runtime->ui->focus_id(static_cast<Id>(ui_id));
    } else if (action_name == "click" || action_name == "toggle") {
        runtime->ui->request_activate(static_cast<Id>(ui_id));
    } else if (action_name == "set_text_selection") {
        try {
            const nlohmann::json args =
                nlohmann::json::parse(args_json != nullptr ? args_json : "{}");
            if (!args.is_object() || !args.contains("caret") ||
                !args.contains("anchor") ||
                !args["caret"].is_number_integer() ||
                !args["anchor"].is_number_integer()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const auto caret = args["caret"].get<std::int64_t>();
            const auto anchor = args["anchor"].get<std::int64_t>();
            if (caret < 0 || anchor < 0) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            runtime->ui->request_text_selection(
                static_cast<Id>(ui_id), static_cast<std::size_t>(caret),
                static_cast<std::size_t>(anchor));
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } else if (action_name == "set_text") {
        try {
            const nlohmann::json args =
                nlohmann::json::parse(args_json != nullptr ? args_json : "{}");
            if (!args.is_object() || !args.contains("text") ||
                !args["text"].is_string()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            runtime->ui->request_text(
                static_cast<Id>(ui_id),
                args["text"].get<std::string>());
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } else if (action_name == "set_value") {
        try {
            const nlohmann::json args =
                nlohmann::json::parse(args_json != nullptr ? args_json : "{}");
            if (!args.is_object() || !args.contains("value") ||
                !args["value"].is_number()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const double value = args["value"].get<double>();
            if (!std::isfinite(value)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            // The shadow panel slider has Ui numeric semantics 0..100;
            // request_value() consumes the normalized 0..1 value.
            runtime->ui->request_value(
                static_cast<Id>(ui_id),
                std::clamp(value / 100.0, 0.0, 1.0));
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } else if (action_name == "scroll") {
        try {
            const nlohmann::json args =
                nlohmann::json::parse(args_json != nullptr ? args_json : "{}");
            if (!args.is_object() || !args.contains("start") ||
                !args.contains("end") || !args["start"].is_number_integer() ||
                !args["end"].is_number_integer()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const auto start = args["start"].get<std::int64_t>();
            const auto end = args["end"].get<std::int64_t>();
            std::int64_t type = 6;
            if (args.contains("type")) {
                if (!args["type"].is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                type = args["type"].get<std::int64_t>();
            }
            if (start < 0 || end < 0 || type < 0 || type > 6) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const bool to_point = args.value("to_point", false);
            const float x = args.value("x", 0.0);
            const float y = args.value("y", 0.0);
            runtime->ui->request_text_scroll(
                static_cast<Id>(ui_id), static_cast<std::size_t>(start),
                static_cast<std::size_t>(end), to_point,
                static_cast<libliui::ui::TextScrollType>(type), x, y);
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } else {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (runtime->schedule_render != nullptr &&
        *runtime->schedule_render) {
        (*runtime->schedule_render)();
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result LIBLIUI_CALL notepad_input(
    void *userdata, const char *event_json) {
    auto *runtime = static_cast<NotepadAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->window == nullptr ||
        event_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (runtime->state != nullptr &&
        (runtime->state->settings_panel_open ||
         runtime->state->agent_prompt.has_value())) {
        // Host-owned consent surfaces are not reachable through injected
        // input. Real user input and AT-SPI continue on their own paths.
        return LIBLIUI_RESULT_OK;
    }
    try {
        const nlohmann::json event = nlohmann::json::parse(event_json);
        if (!event.is_object() || !event.contains("type") ||
            !event["type"].is_string()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::string type = event["type"].get<std::string>();
        if (type == "pointer") {
            libliui::wl::PointerEvent pointer{};
            const std::string phase =
                event.value("phase", std::string("move"));
            if (phase == "enter") {
                pointer.type = libliui::wl::PointerEvent::enter;
            } else if (phase == "leave") {
                pointer.type = libliui::wl::PointerEvent::leave;
            } else if (phase == "move" || phase == "motion") {
                pointer.type = libliui::wl::PointerEvent::motion;
            } else if (phase == "press") {
                pointer.type = libliui::wl::PointerEvent::press;
            } else if (phase == "release") {
                pointer.type = libliui::wl::PointerEvent::release;
            } else if (phase == "scroll") {
                pointer.type = libliui::wl::PointerEvent::scroll;
            } else if (phase == "relative_motion") {
                pointer.type = libliui::wl::PointerEvent::relative_motion;
            } else {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const double x = event.value("x", 0.0);
            const double y = event.value("y", 0.0);
            const double dx = event.value("scroll_x", 0.0);
            const double dy = event.value("scroll_y", 0.0);
            if (!std::isfinite(x) || !std::isfinite(y) ||
                !std::isfinite(dx) || !std::isfinite(dy)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (event.contains("button")) {
                if (!event["button"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string button =
                    event["button"].get<std::string>();
                if (button == "left") {
                    pointer.button = BTN_LEFT;
                } else if (button == "right") {
                    pointer.button = BTN_RIGHT;
                } else if (button == "middle") {
                    pointer.button = BTN_MIDDLE;
                } else {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
            }
            pointer.x = static_cast<float>(x) +
                        static_cast<float>(runtime->window->margin());
            pointer.y = static_cast<float>(y) +
                        static_cast<float>(runtime->window->margin());
            pointer.dx = static_cast<float>(dx);
            pointer.dy = static_cast<float>(dy);
            pointer.wheel = event.value("wheel", false);
            pointer.stop = event.value("stop", false);
            pointer.cancelled = event.value("cancelled", false);
            pointer.serial = event.value("serial", 0u);
            pointer.time = event.value("time", 0u);
            pointer.relative_x = event.value("relative_x", 0.0f);
            pointer.relative_y = event.value("relative_y", 0.0f);
            pointer.mods = event.value("mods", 0u);
            pointer.click_count = event.value("click_count", 0u);
            pointer.double_click = event.value("double_click", false);
            runtime->window->inject_pointer(pointer);
            return LIBLIUI_RESULT_OK;
        }
        if (type == "touch") {
            libliui::wl::TouchEvent touch{};
            const std::string phase =
                event.value("phase", std::string("move"));
            if (phase == "down") {
                touch.type = libliui::wl::TouchEvent::down;
            } else if (phase == "move") {
                touch.type = libliui::wl::TouchEvent::move;
            } else if (phase == "up") {
                touch.type = libliui::wl::TouchEvent::up;
            } else if (phase == "cancel") {
                touch.type = libliui::wl::TouchEvent::cancel;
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
            touch.x = static_cast<float>(x) +
                      static_cast<float>(runtime->window->margin());
            touch.y = static_cast<float>(y) +
                      static_cast<float>(runtime->window->margin());
            touch.serial = event.value("serial", 0u);
            touch.time = event.value("time", 0u);
            runtime->window->inject_touch(touch);
            return LIBLIUI_RESULT_OK;
        }
        if (type == "key") {
            libliui::wl::KeyEvent key{};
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
            key.text = event.value("text", std::string());
            runtime->window->inject_key(key);
            return LIBLIUI_RESULT_OK;
        }
        if (type == "text" || type == "ime") {
            libliui::wl::TextInputEvent text{};
            const std::string fallback =
                type == "text" ? event.value("text", std::string())
                               : std::string();
            text.commit = event.value("commit", fallback);
            text.preedit = event.value("preedit", std::string());
            text.preedit_cursor = event.value("preedit_cursor", -1);
            text.delete_before = event.value("delete_before", 0u);
            text.delete_after = event.value("delete_after", 0u);
            runtime->window->inject_text_input(text);
            return LIBLIUI_RESULT_OK;
        }
        return LIBLIUI_RESULT_UNSUPPORTED;
    } catch (...) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

libliui_result LIBLIUI_CALL notepad_command_result(
    void *userdata, const char *name, const char *args_json,
    char **out_result_json,
                                     char **out_error_message) {
    (void)out_error_message;
    (void)args_json;
    auto *runtime = static_cast<NotepadAgencyRuntime *>(userdata);
    if (runtime == nullptr || name == nullptr ||
        out_result_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_result_json = nullptr;
    try {
        nlohmann::json result = nlohmann::json::object();
        if (std::strcmp(name, "document.new") == 0) {
            if (!runtime->new_document) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            runtime->new_document();
            result["document"] = "new";
            result["path"] = runtime->state != nullptr
                                 ? runtime->state->path
                                 : std::string("notes.txt");
        } else if (std::strcmp(name, "document.save") == 0) {
            if (!runtime->save_document) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            runtime->save_document();
            result["path"] = runtime->state != nullptr
                                 ? runtime->state->path
                                 : std::string("notes.txt");
            result["saved"] = runtime->state != nullptr &&
                              runtime->state->status.starts_with("已保存");
            if (runtime->state != nullptr) {
                result["status"] = runtime->state->status;
            }
        } else {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        const std::string text = result.dump();
        char *out = static_cast<char *>(std::malloc(text.size() + 1));
        if (out == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(out, text.c_str(), text.size() + 1);
        *out_result_json = out;
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

libliui_result LIBLIUI_CALL notepad_world_action(void *userdata,
                                                  const char *node,
                                                  const char *action,
                                                  const char *args_json) {
    auto *runtime = static_cast<NotepadAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->bridge == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return libliui_ui_agency_dispatch_action_args(
        runtime->bridge, node, action, args_json, notepad_ui_action_args,
        runtime);
}

bool read_file(const std::string &path, std::string &text, std::string &error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "无法打开 " + path;
        return false;
    }
    text.assign(std::istreambuf_iterator<char>(input),
                std::istreambuf_iterator<char>());
    if (!input.good() && !input.eof()) {
        error = "读取失败 " + path;
        return false;
    }
    return true;
}

bool write_file(const std::string &path, std::string_view text,
                std::string &error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = "无法保存 " + path;
        return false;
    }
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) {
        error = "写入失败 " + path;
        return false;
    }
    return true;
}

std::string count_text(std::string_view text) {
    const std::size_t lines =
        static_cast<std::size_t>(
            std::count(text.begin(), text.end(), '\n')) +
        1;
    return std::to_string(text.size()) + " 字节 · " +
           std::to_string(lines) + " 行";
}

std::string capability_summary(std::uint32_t capabilities) {
    static constexpr std::array<std::pair<std::uint32_t, const char *>, 6>
        names{{
            {LIBLIUI_AGENCY_CAPABILITY_OBSERVE, "observe"},
            {LIBLIUI_AGENCY_CAPABILITY_ACT, "act"},
            {LIBLIUI_AGENCY_CAPABILITY_INPUT, "input"},
            {LIBLIUI_AGENCY_CAPABILITY_COMMAND, "command"},
            {LIBLIUI_AGENCY_CAPABILITY_TIME, "time"},
            {LIBLIUI_AGENCY_CAPABILITY_RENDER, "render"},
        }};
    std::string out;
    for (const auto &[bit, name] : names) {
        if ((capabilities & bit) == 0) {
            continue;
        }
        if (!out.empty()) {
            out += "/";
        }
        out += name;
    }
    return out.empty() ? std::string("-") : out;
}

} // namespace

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    bool atspi_requested = false;
    std::optional<std::string> agency_socket;
    std::optional<std::string> agency_auth_mode;
    float initial_oversample = 2.0f;
    std::string initial_path = "notes.txt";
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
            continue;
        }
        if (argument == "--atspi") {
            atspi_requested = true;
            continue;
        }
        if (argument == "--agency" && i + 1 < argc) {
            agency_socket = std::string(argv[++i]);
            continue;
        }
        if (argument == "--agency-auth" && i + 1 < argc) {
            std::string mode(argv[++i]);
            if (mode != "off" && mode != "auto" && mode != "ask") {
                std::fprintf(stderr, "invalid --agency-auth value (off|auto|ask)\n");
                return 2;
            }
            agency_auth_mode = std::move(mode);
            continue;
        }
        if (argument == "--text-oversample" && i + 1 < argc) {
            char *end = nullptr;
            const float value = std::strtof(argv[++i], &end);
            if (end == argv[i] || *end != '\0' || !(value >= 1.0f) ||
                value > 4.0f) {
                std::fprintf(stderr, "invalid --text-oversample value (1..4)\n");
                return 2;
            }
            initial_oversample = value;
            continue;
        }
        if (!argument.empty() && argument.front() == '-') {
            std::fprintf(stderr,
                         "usage: %s [--quit-after-ms N] [--atspi] "
                         "[--agency SOCKET] [--agency-auth off|auto|ask] "
                         "[--text-oversample 1..4] "
                         "[file]\n",
                         argv[0]);
            return 2;
        }
        initial_path = std::string(argument);
    }

    try {
        NotepadState state;
        state.path = initial_path;
        state.oversample = initial_oversample;
        state.agent_protocol_available = agency_socket.has_value();
        if (agency_socket) {
            const AgentProtocolConfig persisted =
                load_agent_protocol_config();
            state.agent_protocol_remember = persisted.remember;
            if (persisted.remember) {
                state.agent_protocol_enabled = persisted.enabled;
                state.agent_protocol_ask = persisted.ask;
            }
            if (agency_auth_mode) {
                if (*agency_auth_mode == "off") {
                    state.agent_protocol_enabled = false;
                    state.agent_protocol_ask = false;
                } else if (*agency_auth_mode == "auto") {
                    state.agent_protocol_enabled = true;
                    state.agent_protocol_ask = false;
                } else {
                    state.agent_protocol_enabled = true;
                    state.agent_protocol_ask = true;
                }
            }
        }
        std::string error;
        if (std::filesystem::exists(state.path)) {
            if (read_file(state.path, state.text, error)) {
                state.saved_text = state.text;
                state.status = "已打开 " + state.path;
            } else {
                state.status = error;
            }
        } else if (state.path == "notes.txt") {
            state.text =
                "Notepad · 原生切片\n\n"
                "这是一个用 libliui 构建的记事本 Demo。\n\n"
                "它使用：\n"
                "· 经典菜单式布局\n"
                "· 字形 1–4× 内部超采样\n"
                "· 预模糊字形阴影\n"
                "· IME / 剪贴板 / 文本选择\n\n"
                "Ctrl+S 保存 · Ctrl+O 打开 · Ctrl+N 新建\n"
                "菜单：文件 / 编辑 / 格式 / 查看 / 帮助\n"
                "格式：自动换行 / 字体大小 / 文本超采样\n";
            state.saved_text = state.text;
            state.status = "新建文档";
        }

        libliui::Loop loop;
        libliui::wl::Display display(loop);
        libliui::gfx::Context gpu(display.display);
        libliui::gfx::Renderer renderer(gpu);
        libliui::text::Fonts fonts{libliui::text::FontSpec{}};
        libliui::text::Shaper shaper(fonts);
        libliui::text::Atlas atlas(renderer, fonts);
        Painter painter(atlas, shaper, fonts);
        libliui::ui::Ui ui;
        libliui::ui::PointerInput pointer_input;
        libliui::ui::TouchPointer touch_pointer;
        libliui::ui::TabletPointer tablet_pointer;

        if (atspi_requested || agency_socket.has_value()) {
            ui.set_accessibility_enabled(true);
        }

        FrameInput input;
        const Theme dark_base = Theme::dark_theme();
        const Theme light_base = Theme::light();
        const auto epoch = std::chrono::steady_clock::now();
        libliui_agency_world *frame_world = nullptr;
        const auto now_seconds = [&] {
            if (frame_world != nullptr) {
                return libliui_agency_world_time(frame_world) / 1000.0;
            }
            return std::chrono::duration<double>(
                       std::chrono::steady_clock::now() - epoch)
                .count();
        };

        bool dirty = true;
        bool render_scheduled = false;
        std::string last_title;
        std::optional<std::string> pending_paste;
        std::unique_ptr<libliui::wl::Window> window;
        std::unique_ptr<NotepadAgencyRuntime> agency;
        libliui::gfx::Target *target = nullptr;
        std::function<void()> schedule_render;
        std::function<void()> render_frame;

        const auto save = [&] {
            std::string save_error;
            state.status = write_file(state.path, state.text, save_error)
                               ? "已保存 " + state.path
                               : save_error;
            if (state.status.starts_with("已保存")) {
                state.saved_text = state.text;
            }
            if (window) {
                schedule_render();
            }
        };
        const auto open = [&] {
            std::string next;
            std::string open_error;
            if (read_file(state.path, next, open_error)) {
                state.text = std::move(next);
                state.saved_text = state.text;
                state.undo.clear();
                state.redo.clear();
                state.find_cursor = 0;
                state.status = "已打开 " + state.path;
            } else {
                state.status = open_error;
            }
            if (window) {
                schedule_render();
            }
        };
        const auto new_document = [&] {
            state.text.clear();
            state.saved_text.clear();
            state.undo.clear();
            state.redo.clear();
            state.find_cursor = 0;
            state.path = "notes.txt";
            state.status = "新建文档";
            if (window) {
                schedule_render();
            }
        };
        const auto toggle_theme = [&] {
            state.dark = !state.dark;
            if (window) {
                schedule_render();
            }
        };
        const auto undo = [&] {
            if (state.undo.empty()) {
                state.status = "没有可撤销的操作";
                if (window) {
                    schedule_render();
                }
                return;
            }
            state.redo.push_back(state.text);
            state.text = std::move(state.undo.back());
            state.undo.pop_back();
            state.status = "已撤销";
            if (window) {
                schedule_render();
            }
        };
        const auto redo = [&] {
            if (state.redo.empty()) {
                state.status = "没有可重做的操作";
                if (window) {
                    schedule_render();
                }
                return;
            }
            state.undo.push_back(state.text);
            state.text = std::move(state.redo.back());
            state.redo.pop_back();
            state.status = "已重做";
            if (window) {
                schedule_render();
            }
        };
        const auto request_dialog = [&](NotepadState::Dialog dialog) {
            state.dialog = dialog;
            if (dialog == NotepadState::Dialog::open ||
                dialog == NotepadState::Dialog::save_as) {
                state.dialog_path = state.path;
            }
            if (window) {
                schedule_render();
            }
        };
        const auto set_dark = [&](bool value) {
            state.dark = value;
            if (window) {
                schedule_render();
            }
        };
        const auto set_word_wrap = [&](bool value) {
            state.word_wrap = value;
            if (window) {
                schedule_render();
            }
        };
        const auto set_status = [&](bool value) {
            state.show_status = value;
            if (window) {
                schedule_render();
            }
        };
        const auto set_oversample = [&](float value) {
            state.oversample = value;
            if (window) {
                schedule_render();
            }
        };
        const auto set_font_size = [&](float value) {
            state.font_size = value;
            if (window) {
                schedule_render();
            }
        };
        std::vector<libliui::wl::KeyEvent> pending_keys;
        const auto inject_key = [&](std::uint32_t keysym,
                                    std::uint32_t mods) {
            libliui::wl::KeyEvent key;
            key.keysym = keysym;
            key.mods = mods;
            key.pressed = true;
            pending_keys.push_back(key);
            if (window) {
                schedule_render();
            }
        };
        const auto find_next = [&] {
            if (state.find_text.empty()) {
                request_dialog(NotepadState::Dialog::find);
                return;
            }
            const std::string &needle = state.find_text;
            const std::size_t start =
                std::min(state.find_cursor, state.text.size());
            std::size_t found = state.text.find(needle, start);
            if (found == std::string::npos && start > 0) {
                found = state.text.find(needle);
            }
            if (found == std::string::npos) {
                state.status = "找不到“" + needle + "”";
                state.find_cursor = 0;
            } else {
                state.find_cursor = found + needle.size();
                ui.request_text_selection(ui.id("editor"), found,
                                          found + needle.size());
                state.status = "已找到“" + needle + "”";
            }
            if (window) {
                schedule_render();
            }
        };

        libliui::wl::Window::Callbacks callbacks{
            .configure = [&](std::optional<bool>) {},
            .close = [&] { loop.quit(); },
            .frame = [&] {
                if (dirty) {
                    schedule_render();
                }
            },
            .pointer = [&](const libliui::wl::PointerEvent &event) {
                libliui::wl::PointerEvent local = event;
                if (window) {
                    const float margin = static_cast<float>(window->margin());
                    local.x -= margin;
                    local.y -= margin;
                }
                pointer_input.on_pointer(local);
                schedule_render();
            },
            .key = [&](const libliui::wl::KeyEvent &event) {
                if (event.pressed && event.keysym == XKB_KEY_F3) {
                    find_next();
                    return;
                }
                if (event.pressed && (event.mods & libliui::wl::mod_ctrl)) {
                    const bool shift =
                        (event.mods & libliui::wl::mod_shift) != 0;
                    if (event.keysym == XKB_KEY_s && shift) {
                        request_dialog(NotepadState::Dialog::save_as);
                        return;
                    }
                    if (event.keysym == XKB_KEY_s) {
                        save();
                        return;
                    }
                    if (event.keysym == XKB_KEY_o) {
                        request_dialog(NotepadState::Dialog::open);
                        return;
                    }
                    if (event.keysym == XKB_KEY_n) {
                        new_document();
                        return;
                    }
                    if (event.keysym == XKB_KEY_z) {
                        undo();
                        return;
                    }
                    if (event.keysym == XKB_KEY_y) {
                        redo();
                        return;
                    }
                    if (event.keysym == XKB_KEY_t) {
                        toggle_theme();
                        return;
                    }
                }
                input.keys.push_back(event);
                schedule_render();
            },
            .focus = [&](bool) {},
            .text_input = [&](const libliui::wl::TextInputEvent &event) {
                input.delete_before += event.delete_before;
                input.delete_after += event.delete_after;
                input.commit += event.commit;
                // text-input-v3 resets preedit state on every done event.
                // An empty preedit is therefore authoritative and must reach
                // the editor as an empty value, not as "no update"; otherwise
                // switching an IME back to English leaves the old composition
                // visible in the field.
                input.preedit.emplace(event.preedit);
                input.preedit_cursor = event.preedit_cursor;
                input.preedit_cursor_end = event.preedit_cursor_end;
                input.preedit_hints = event.preedit_hints;
                input.text_input_action = event.action;
                schedule_render();
            },
            .touch = [&](const libliui::wl::TouchEvent &event) {
                libliui::wl::TouchEvent local = event;
                if (window) {
                    const float margin = static_cast<float>(window->margin());
                    local.x -= margin;
                    local.y -= margin;
                }
                touch_pointer.on_touch(local);
                schedule_render();
            },
            .tablet = [&](const libliui::wl::TabletEvent &event) {
                libliui::wl::TabletEvent local = event;
                if (window) {
                    const float margin = static_cast<float>(window->margin());
                    local.x -= margin;
                    local.y -= margin;
                }
                tablet_pointer.on_tablet(local);
                schedule_render();
            },
            .tablet_pad = [&](const libliui::wl::TabletPadEvent &) {},
            .drag = [&](const libliui::wl::DragEvent &) {},
            .drag_source = [&](const libliui::wl::DragSourceEvent &) {},
            .pointer_constraint =
                [&](const libliui::wl::PointerConstraintEvent &) {},
        };

        window = std::make_unique<libliui::wl::Window>(
            display, std::move(callbacks), 1100, 720);
        window->set_app_id("libliui-notepad");
        window->set_decoration_mode(false);
        window->set_title("Notepad");
        target = renderer.create_target(display.display, window->surface());

        render_frame = [&] {
            if (!window || target == nullptr) {
                return;
            }
            dirty = false;
            const std::uint32_t bw = window->buffer_width();
            const std::uint32_t bh = window->buffer_height();
            if (bw == 0 || bh == 0) {
                return;
            }
            renderer.resize(*target, bw, bh);
            atlas.begin_frame();
            shaper.begin_frame(libliui::text::Shaper::Surface::window);
            painter.begin(static_cast<float>(window->scale()),
                          static_cast<float>(window->margin()),
                          static_cast<float>(window->margin()));
            painter.set_text_oversample(state.oversample);
            Theme theme = state.dark ? dark_base : light_base;
            theme.font_size = state.font_size;
            const float w = static_cast<float>(window->width());
            const float h = static_cast<float>(window->height());
            const float menu_h = 30.0f;
            const float status_h = state.show_status ? 26.0f : 0.0f;
            const Rect editor{12.0f, menu_h + 4.0f, w - 24.0f,
                              h - menu_h - 8.0f - status_h};
            const bool is_dirty = state.text != state.saved_text;

            painter.rect({0.0f, 0.0f, w, h}, theme.bg, 0.0f);
            painter.rect({0.0f, 0.0f, w, menu_h}, theme.surface, 0.0f);
            painter.rect({0.0f, menu_h - 1.0f, w, 1.0f}, theme.border,
                         0.0f);
            if (state.show_status) {
                painter.rect({0.0f, h - status_h, w, status_h},
                             theme.surface, 0.0f);
                painter.rect({0.0f, h - status_h, w, 1.0f}, theme.border,
                             0.0f);
            }

            input.actions.clear();
            input.mods = display.input ? display.input->mods() : 0;
            if (!pending_keys.empty()) {
                input.keys.insert(input.keys.begin(),
                                  pending_keys.begin(), pending_keys.end());
                pending_keys.clear();
            }
            if (pending_paste) {
                input.paste = std::move(*pending_paste);
                pending_paste.reset();
            }
            pointer_input.apply(input);
            touch_pointer.apply(input);
            tablet_pointer.apply(input);
            ui.begin(painter, theme, w, h, now_seconds(), input);
            ui.accessibility_window(ui.id("notepad-window"), {0, 0, w, h},
                                    "Notepad");
            // Appearance changes go through the default transition (the
            // framework contract): shadow alpha, blur and offset grow/fade
            // together instead of popping in on a single frame.
            const float shadow_mix = ui.appearance(
                ui.id("notepad-shadow-mix"),
                state.text_shadow ? 1.0f : 0.0f);
            const float shadow_alpha =
                (state.dark ? 0.72f : 0.42f) * shadow_mix;
            ui.set_text_area_shadow(
                shadow_mix > 0.001f,
                Color{0.0f, 0.0f, 0.0f, shadow_alpha}, 0.0f,
                2.0f * shadow_mix,
                std::max(0.5f, 3.0f * shadow_mix));
            if (!state.initial_focus) {
                ui.focus_id(ui.id("editor"));
                state.initial_focus = true;
            }
            bool changed = false;

            const auto menu_separator = [] { return libliui::ui::MenuItem{}; };
            if (state.dialog != NotepadState::Dialog::none &&
                !ui.modal_open()) {
                const auto mode = state.dialog;
                if (mode == NotepadState::Dialog::about) {
                    ui.open_modal(430.0f, 180.0f,
                                  [&, theme](libliui::ui::Ui &modal,
                                             Rect inner) {
                                      TextStyle about_title =
                                          theme.style(
                                              libliui::ui::type::display,
                                              theme.text);
                                      if (shadow_mix > 0.001f) {
                                          about_title.shadow_color =
                                              Color{0.0f, 0.0f, 0.0f,
                                                    0.45f * shadow_mix};
                                          about_title.shadow_offset_y =
                                              2.0f * shadow_mix;
                                          about_title.shadow_blur =
                                              std::max(0.5f,
                                                       4.0f * shadow_mix);
                                      }
                                      modal.painter().text(
                                          inner.x, inner.y + 34.0f,
                                          "Notepad", about_title);
                                      modal.label(
                                          {inner.x, inner.y + 48.0f,
                                           inner.w, 22.0f},
                                          "libliui 原生 Notepad Demo",
                                          theme.style(
                                              libliui::ui::type::body,
                                              theme.text_dim));
                                      modal.label(
                                          {inner.x, inner.y + 76.0f,
                                           inner.w, 40.0f},
                                          "菜单式布局 · 原生编辑 · IME · 超采样",
                                          theme.style(
                                              libliui::ui::type::body,
                                              theme.text));
                                      if (modal.button(
                                              modal.id("about-ok"),
                                              {inner.right() - 88.0f,
                                               inner.bottom() - 36.0f,
                                               88.0f, 34.0f},
                                              "确定")) {
                                          state.dialog =
                                              NotepadState::Dialog::none;
                                          modal.close_modal();
                                          if (window) {
                                              schedule_render();
                                          }
                                      }
                                  },
                                  false, "关于 Notepad");
                } else if (mode == NotepadState::Dialog::find) {
                    ui.open_modal(
                        430.0f, 170.0f,
                        [&, theme](libliui::ui::Ui &modal, Rect inner) {
                            modal.label(
                                {inner.x, inner.y, inner.w, 24.0f},
                                "查找",
                                theme.style(libliui::ui::type::heading,
                                            theme.text));
                            const bool submitted = modal.text_box(
                                modal.id("find-text"),
                                {inner.x, inner.y + 34.0f, inner.w, 36.0f},
                                state.find_text, "查找内容");
                            const bool confirm = modal.button(
                                modal.id("find-ok"),
                                {inner.right() - 180.0f,
                                 inner.bottom() - 36.0f, 86.0f, 34.0f},
                                "查找下一个");
                            const bool cancel = modal.button(
                                modal.id("find-cancel"),
                                {inner.right() - 86.0f,
                                 inner.bottom() - 36.0f, 86.0f, 34.0f},
                                "取消");
                            if (confirm || submitted) {
                                state.find_cursor = 0;
                                state.dialog =
                                    NotepadState::Dialog::none;
                                modal.close_modal();
                                find_next();
                                if (window) {
                                    schedule_render();
                                }
                            } else if (cancel) {
                                state.dialog =
                                    NotepadState::Dialog::none;
                                modal.close_modal();
                                if (window) {
                                    schedule_render();
                                }
                            }
                        },
                        false, "查找");
                } else {
                    const bool save_as =
                        mode == NotepadState::Dialog::save_as;
                    ui.open_modal(
                        470.0f, 190.0f,
                        [&, save_as, theme](libliui::ui::Ui &modal,
                                            Rect inner) {
                            modal.label(
                                {inner.x, inner.y, inner.w, 24.0f},
                                save_as ? "另存为" : "打开",
                                theme.style(libliui::ui::type::heading,
                                            theme.text));
                            modal.label(
                                {inner.x, inner.y + 26.0f, inner.w, 20.0f},
                                "文件路径",
                                theme.style(libliui::ui::type::caption,
                                            theme.text_dim));
                            const bool submitted = modal.text_box(
                                modal.id("dialog-path"),
                                {inner.x, inner.y + 50.0f, inner.w, 36.0f},
                                state.dialog_path, "输入文件路径");
                            const bool confirm = modal.button(
                                modal.id("dialog-ok"),
                                {inner.right() - 180.0f,
                                 inner.bottom() - 36.0f, 86.0f, 34.0f},
                                save_as ? "保存" : "打开");
                            const bool cancel = modal.button(
                                modal.id("dialog-cancel"),
                                {inner.right() - 86.0f,
                                 inner.bottom() - 36.0f, 86.0f, 34.0f},
                                "取消");
                            if (confirm || submitted) {
                                state.path = state.dialog_path;
                                if (save_as) {
                                    save();
                                } else {
                                    open();
                                }
                                state.dialog =
                                    NotepadState::Dialog::none;
                                modal.close_modal();
                                if (window) {
                                    schedule_render();
                                }
                            } else if (cancel) {
                                state.dialog =
                                    NotepadState::Dialog::none;
                                modal.close_modal();
                                if (window) {
                                    schedule_render();
                                }
                            }
                        },
                        false, save_as ? "另存为" : "打开");
                }
            }

            const auto menu_button = [&](std::string_view key,
                                         std::string_view label, float x,
                                         float width,
                                         std::vector<libliui::ui::MenuItem> items) {
                const Rect r{x, 2.0f, width, 26.0f};
                if (ui.button(ui.id(key), r, label,
                              ButtonKind::ghost)) {
                    ui.open_menu(x, menu_h, std::move(items));
                }
            };

            std::vector<libliui::ui::MenuItem> file_menu;
            file_menu.push_back({.label = "新建",
                                 .action = [&] { new_document(); }});
            file_menu.push_back(
                {.label = "打开...",
                 .action = [&] {
                     request_dialog(NotepadState::Dialog::open);
                 }});
            file_menu.push_back(
                {.label = "保存", .action = [&] { save(); }});
            file_menu.push_back(
                {.label = "另存为...",
                 .action = [&] {
                     request_dialog(NotepadState::Dialog::save_as);
                 }});
            file_menu.push_back(menu_separator());
            file_menu.push_back(
                {.label = "退出", .action = [&] { loop.quit(); }});
            menu_button("menu-file", "文件", 8.0f, 56.0f,
                        std::move(file_menu));

            std::vector<libliui::ui::MenuItem> edit_menu;
            edit_menu.push_back(
                {.label = "撤销", .action = [&] { undo(); },
                 .disabled = state.undo.empty()});
            edit_menu.push_back(
                {.label = "重做", .action = [&] { redo(); },
                 .disabled = state.redo.empty()});
            edit_menu.push_back(menu_separator());
            edit_menu.push_back(
                {.label = "剪切",
                 .action = [&] {
                     inject_key(XKB_KEY_x, libliui::wl::mod_ctrl);
                 }});
            edit_menu.push_back(
                {.label = "复制",
                 .action = [&] {
                     inject_key(XKB_KEY_c, libliui::wl::mod_ctrl);
                 }});
            edit_menu.push_back(
                {.label = "粘贴",
                 .action = [&] {
                     inject_key(XKB_KEY_v, libliui::wl::mod_ctrl);
                 }});
            edit_menu.push_back(
                {.label = "删除",
                 .action = [&] { inject_key(XKB_KEY_Delete, 0); }});
            edit_menu.push_back(menu_separator());
            edit_menu.push_back(
                {.label = "全选",
                 .action = [&] {
                     inject_key(XKB_KEY_a, libliui::wl::mod_ctrl);
                 }});
            edit_menu.push_back(menu_separator());
            edit_menu.push_back(
                {.label = "查找...",
                 .action = [&] {
                     request_dialog(NotepadState::Dialog::find);
                 }});
            edit_menu.push_back(
                {.label = "查找下一个", .action = [&] { find_next(); }});
            menu_button("menu-edit", "编辑", 64.0f, 56.0f,
                        std::move(edit_menu));

            std::vector<libliui::ui::MenuItem> sizes;
            for (const float size : {12.0f, 14.0f, 18.0f, 24.0f}) {
                const std::string label =
                    (size == 12.0f ? "小 " : size == 14.0f ? "中 "
                     : size == 18.0f ? "大 " : "特大 ") +
                    std::to_string(static_cast<int>(size));
                sizes.push_back(
                    {.label = label,
                     .action = [&, size] { set_font_size(size); },
                     .checked = state.font_size == size});
            }
            std::vector<libliui::ui::MenuItem> oversample_items;
            for (const float factor : {1.0f, 2.0f, 3.0f, 4.0f}) {
                oversample_items.push_back(
                    {.label = std::to_string(static_cast<int>(factor)) + "×",
                     .action = [&, factor] { set_oversample(factor); },
                     .checked = state.oversample == factor});
            }
            std::vector<libliui::ui::MenuItem> format_menu;
            format_menu.push_back(
                {.label = "自动换行",
                 .action = [&] { set_word_wrap(!state.word_wrap); },
                 .checked = state.word_wrap});
            format_menu.push_back(menu_separator());
            format_menu.push_back(
                {.label = "字体大小", .submenu = true,
                 .children = std::move(sizes)});
            format_menu.push_back(
                {.label = "文本超采样", .submenu = true,
                 .children = std::move(oversample_items)});
            format_menu.push_back(menu_separator());
            format_menu.push_back(
                {.label = "阴影...",
                 .action = [&] {
                     state.shadow_panel_open = true;
                     close_settings_panel_keep_queue(state);
                     if (window) {
                         schedule_render();
                     }
                 }});
            menu_button("menu-format", "格式", 120.0f, 56.0f,
                        std::move(format_menu));

            std::vector<libliui::ui::MenuItem> view_menu;
            view_menu.push_back(
                {.label = "状态栏",
                 .action = [&] { set_status(!state.show_status); },
                 .checked = state.show_status});
            view_menu.push_back(
                {.label = "暗色主题",
                 .action = [&] { set_dark(!state.dark); },
                 .checked = state.dark});
            view_menu.push_back(menu_separator());
            view_menu.push_back(
                {.label = "设置...",
                 .action = [&] {
                     state.settings_panel_open = true;
                     state.agent_prompt_auto_open_suppressed = false;
                     sync_agent_prompt_front(state);
                     state.shadow_panel_open = false;
                     if (window) {
                         schedule_render();
                     }
                 }});
            menu_button("menu-view", "查看", 176.0f, 56.0f,
                        std::move(view_menu));

            std::vector<libliui::ui::MenuItem> help_menu;
            help_menu.push_back(
                {.label = "关于 Notepad",
                 .action = [&] {
                     request_dialog(NotepadState::Dialog::about);
                 }});
            menu_button("menu-help", "帮助", 232.0f, 56.0f,
                        std::move(help_menu));

            constexpr float shadow_panel_w = 360.0f;
            constexpr float shadow_panel_h = 256.0f;
            if (state.shadow_panel_open) {
                state.shadow_panel_x = std::clamp(
                    state.shadow_panel_x, 8.0f,
                    std::max(8.0f, w - shadow_panel_w - 8.0f));
                state.shadow_panel_y = std::clamp(
                    state.shadow_panel_y, 8.0f,
                    std::max(8.0f, h - shadow_panel_h - 8.0f));
                ui.set_popover(
                    {state.shadow_panel_x, state.shadow_panel_y,
                     shadow_panel_w, shadow_panel_h},
                    [&](libliui::ui::Ui &panel, Rect r) {
                        const Theme &t = panel.theme();
                        panel.painter().shadow(
                            {r.x, r.y + 6.0f, r.w, r.h}, 14.0f, 28.0f,
                            t.shadow.with_alpha(0.75f));
                        panel.painter().rect(r, t.elevated, 14.0f,
                                             t.surface_edge(1.3f), 1.0f);
                        const auto drag = panel.interact(
                            panel.id("notepad-shadow-drag"),
                            {r.x, r.y, r.w - 40.0f, 36.0f}, false, false);
                        if (drag.pressed) {
                            state.shadow_panel_dragging = true;
                            state.shadow_panel_grab_x =
                                input.x - state.shadow_panel_x;
                            state.shadow_panel_grab_y =
                                input.y - state.shadow_panel_y;
                        }
                        if (state.shadow_panel_dragging) {
                            if (input.left_down) {
                                state.shadow_panel_x = std::clamp(
                                    input.x - state.shadow_panel_grab_x,
                                    8.0f,
                                    std::max(8.0f,
                                             w - shadow_panel_w - 8.0f));
                                state.shadow_panel_y = std::clamp(
                                    input.y - state.shadow_panel_grab_y,
                                    8.0f,
                                    std::max(8.0f,
                                             h - shadow_panel_h - 8.0f));
                                changed = true;
                            } else {
                                state.shadow_panel_dragging = false;
                            }
                        }
                        if (drag.hovered || state.shadow_panel_dragging) {
                            panel.cursor = libliui::wl::Cursor::pointer;
                        }
                        panel.label(
                            {r.x + 16.0f, r.y + 6.0f, r.w - 64.0f, 24.0f},
                            "字体渲染与阴影 · 拖动标题栏",
                            t.style(libliui::ui::type::heading, t.text));
                        if (panel.button(
                                panel.id("notepad-shadow-close"),
                                {r.right() - 36.0f, r.y + 5.0f, 28.0f,
                                 28.0f},
                                "×", ButtonKind::ghost)) {
                            state.shadow_panel_open = false;
                            state.shadow_panel_dragging = false;
                            changed = true;
                        }
                        const TextStyle body =
                            t.style(libliui::ui::type::body, t.text);
                        float font_t = std::clamp(
                            (state.font_size - 10.0f) / 22.0f, 0.0f,
                            1.0f);
                        panel.label(
                            {r.x + 16.0f, r.y + 44.0f, 100.0f, 24.0f},
                            "字号 " + std::to_string(
                                           static_cast<int>(
                                               std::lround(
                                                   state.font_size))),
                            body);
                        if (panel.slider(
                                panel.id("notepad-shadow-font"),
                                {r.x + 120.0f, r.y + 46.0f,
                                 r.w - 144.0f, 22.0f},
                                font_t)) {
                            // Font sizes are integer UI values. Snapping avoids
                            // rebuilding every glyph and shadow for thousands
                            // of fractional sizes while the slider is dragged.
                            state.font_size =
                                std::round(10.0f + font_t * 22.0f);
                            changed = true;
                        }
                        int selected = std::clamp(
                            static_cast<int>(
                                std::lround(state.oversample)) -
                                1,
                            0, 3);
                        const std::array<std::string_view, 4> choices{
                            "1×", "2×", "3×", "4×"};
                        panel.label(
                            {r.x + 16.0f, r.y + 82.0f, 100.0f, 24.0f},
                            "超采样", body);
                        if (panel.segmented(
                                panel.id("notepad-shadow-oversample"),
                                {r.x + 120.0f, r.y + 82.0f,
                                 r.w - 144.0f, 28.0f},
                                choices, selected)) {
                            state.oversample =
                                static_cast<float>(selected + 1);
                            changed = true;
                        }
                        bool shadow_on = state.text_shadow;
                        panel.label(
                            {r.x + 16.0f, r.y + 122.0f, 180.0f, 24.0f},
                            "文本阴影", body);
                        if (panel.toggle(
                                panel.id("notepad-shadow-toggle"),
                                {r.right() - 64.0f, r.y + 120.0f, 48.0f,
                                 24.0f},
                                shadow_on)) {
                            state.text_shadow = shadow_on;
                            changed = true;
                        }
                        panel.label(
                            {r.x + 16.0f, r.y + 154.0f, r.w - 32.0f,
                             18.0f},
                            "预览",
                            t.style(libliui::ui::type::caption,
                                    t.text_dim));
                        const Rect preview{r.x + 16.0f, r.y + 176.0f,
                                           r.w - 32.0f, 64.0f};
                        panel.painter().rect(preview, t.surface, 8.0f);
                        TextStyle preview_style =
                            t.style(libliui::ui::type::body, t.text);
                        if (shadow_mix > 0.001f) {
                            preview_style.shadow_color =
                                Color{0.0f, 0.0f, 0.0f, shadow_alpha};
                            preview_style.shadow_offset_y =
                                2.0f * shadow_mix;
                            preview_style.shadow_blur =
                                std::max(0.5f, 3.0f * shadow_mix);
                        }
                        panel.painter().text(
                            preview.x + 12.0f, preview.y + 42.0f,
                            "字体 Aa 阴影", preview_style);
                    },
                    true, true);
            }

            constexpr float settings_panel_w = 440.0f;
            const bool has_prompt = state.agent_prompt.has_value();
            const std::size_t visible_clients = std::min<std::size_t>(
                state.agent_clients.size(), 4);
            const float clients_y = has_prompt ? 404.0f : 228.0f;
            const float settings_panel_h =
                clients_y + 24.0f +
                (visible_clients == 0
                     ? 24.0f
                     : 32.0f * static_cast<float>(visible_clients)) +
                8.0f;
            if (state.settings_panel_open) {
                const float settings_x = std::clamp(
                    w - settings_panel_w - 16.0f, 8.0f,
                    std::max(8.0f, w - settings_panel_w - 8.0f));
                ui.set_popover(
                    {settings_x, 40.0f, settings_panel_w,
                     settings_panel_h},
                    [&](libliui::ui::Ui &panel, Rect r) {
                        panel.set_accessibility_host_only(true);
                        const Theme &t = panel.theme();
                        panel.painter().shadow(
                            {r.x, r.y + 6.0f, r.w, r.h}, 14.0f, 28.0f,
                            t.shadow.with_alpha(0.75f));
                        panel.painter().rect(r, t.elevated, 14.0f,
                                             t.surface_edge(1.3f), 1.0f);
                        panel.label(
                            {r.x + 16.0f, r.y + 8.0f, r.w - 64.0f,
                             24.0f},
                            "设置",
                            t.style(libliui::ui::type::heading, t.text));
                        if (panel.button(
                                panel.id("notepad-settings-close"),
                                {r.right() - 36.0f, r.y + 7.0f, 28.0f,
                                 28.0f},
                                "×", ButtonKind::ghost)) {
                            close_settings_panel_keep_queue(state);
                            changed = true;
                        }
                        const TextStyle body =
                            t.style(libliui::ui::type::body, t.text);
                        const TextStyle caption =
                            t.style(libliui::ui::type::caption,
                                    t.text_dim);

                        panel.label(
                            {r.x + 16.0f, r.y + 44.0f, r.w - 32.0f,
                             22.0f},
                            "Agent 协议授权", body);
                        const int current_mode =
                            !state.agent_protocol_enabled
                                ? 0
                                : (state.agent_protocol_ask ? 2 : 1);
                        int selected_mode = current_mode;
                        static constexpr std::array<std::string_view, 3>
                            policy_labels{"关闭", "自动允许", "逐连接"};
                        if (panel.segmented(
                                panel.id("notepad-agent-policy"),
                                {r.x + 16.0f, r.y + 72.0f, r.w - 32.0f,
                                 28.0f},
                                policy_labels, selected_mode) &&
                            selected_mode != current_mode) {
                            if (selected_mode == 0) {
                                state.agent_protocol_enabled = false;
                                state.agent_protocol_ask = false;
                                clear_agent_prompt_queue_decide(
                                    state, agency ? agency->host : nullptr,
                                    false);
                                if (current_mode != 0 && agency) {
                                    (void)libliui_agency_host_disconnect_all(
                                        agency->host);
                                }
                            } else if (selected_mode == 1) {
                                state.agent_protocol_enabled = true;
                                state.agent_protocol_ask = false;
                                clear_agent_prompt_queue_decide(
                                    state, agency ? agency->host : nullptr,
                                    true);
                                state.agent_prompt_auto_open_suppressed = false;
                            } else {
                                state.agent_protocol_enabled = true;
                                state.agent_protocol_ask = true;
                            }
                            changed = true;
                            save_agent_protocol_config(state);
                        }
                        panel.label(
                            {r.x + 16.0f, r.y + 108.0f, r.w - 32.0f,
                             24.0f},
                            state.agent_protocol_available
                                ? "关闭：拒绝新连接并断开已有会话。自动允许：直接批准 hello 请求。"
                                : "当前未提供 Agent 协议通道（--agency SOCKET）。",
                            caption);
                        panel.label(
                            {r.x + 16.0f, r.y + 134.0f, r.w - 32.0f,
                             24.0f},
                            state.agent_protocol_available
                                ? "逐连接：每个请求在本面板等待允许或拒绝，并可缩减能力。"
                                : "仍可选择策略并保存，但当前不会启动服务。",
                            caption);

                        panel.label(
                            {r.x + 16.0f, r.y + 164.0f, r.w - 104.0f,
                             24.0f},
                            "记住设置", body);
                        bool remember_on =
                            state.agent_protocol_remember;
                        if (panel.toggle(
                                panel.id("notepad-agent-remember-toggle"),
                                {r.right() - 64.0f, r.y + 164.0f, 48.0f,
                                 24.0f},
                                remember_on)) {
                            state.agent_protocol_remember = remember_on;
                            changed = true;
                            save_agent_protocol_config(state);
                        }
                        panel.accessibility_description(
                            "记住这些开关到下次启动");
                        panel.label(
                            {r.x + 16.0f, r.y + 194.0f, r.w - 32.0f,
                             24.0f},
                            "只记住这些开关；逐连接授权本身不保存。",
                            caption);

                        if (state.agent_prompt.has_value()) {
                            AgentPendingPrompt &prompt =
                                *state.agent_prompt;
                            const libliui_agency_authorization &auth =
                                prompt.authorization;
                            panel.label(
                                {r.x + 16.0f, r.y + 228.0f, r.w - 32.0f,
                                 20.0f},
                                "待授权 Agent 请求", body);
                            const std::string request_summary =
                                "PID " +
                                std::to_string(auth.peer.pid) + " · " +
                                (auth.profile[0] != 0
                                     ? std::string(auth.profile)
                                     : std::string("agent")) +
                                " · 请求：" +
                                capability_summary(
                                    auth.requested_capabilities);
                            panel.label(
                                {r.x + 16.0f, r.y + 252.0f, r.w - 32.0f,
                                 24.0f},
                                request_summary, caption);
                            static constexpr std::array<
                                std::pair<std::uint32_t, const char *>, 6>
                                capability_names{{
                                    {LIBLIUI_AGENCY_CAPABILITY_OBSERVE,
                                     "observe"},
                                    {LIBLIUI_AGENCY_CAPABILITY_ACT, "act"},
                                    {LIBLIUI_AGENCY_CAPABILITY_INPUT,
                                     "input"},
                                    {LIBLIUI_AGENCY_CAPABILITY_COMMAND,
                                     "command"},
                                    {LIBLIUI_AGENCY_CAPABILITY_TIME,
                                     "time"},
                                    {LIBLIUI_AGENCY_CAPABILITY_RENDER,
                                     "render"},
                                }};
                            std::size_t shown = 0;
                            for (const auto &[bit, name] :
                                 capability_names) {
                                if ((auth.requested_capabilities & bit) ==
                                    0) {
                                    continue;
                                }
                                const std::size_t column = shown % 2;
                                const std::size_t row = shown / 2;
                                const float cell_x =
                                    r.x + 16.0f +
                                    208.0f *
                                        static_cast<float>(column);
                                const float cell_y =
                                    r.y + 280.0f +
                                    28.0f * static_cast<float>(row);
                                panel.label(
                                    {cell_x, cell_y, 140.0f, 22.0f},
                                    name, caption);
                                bool selected =
                                    (prompt.selected_capabilities & bit) !=
                                    0;
                                const std::string toggle_id =
                                    "notepad-agent-cap-" +
                                    std::string(name);
                                if (panel.toggle(
                                        panel.id(toggle_id),
                                        {cell_x + 150.0f, cell_y, 44.0f,
                                         20.0f},
                                        selected)) {
                                    if (selected) {
                                        prompt.selected_capabilities |= bit;
                                    } else {
                                        prompt.selected_capabilities &= ~bit;
                                    }
                                    changed = true;
                                }
                                panel.accessibility_description(
                                    "允许 " + std::string(name) +
                                    " 能力");
                                ++shown;
                            }
                            if (auth.requested_capabilities == 0) {
                                panel.label(
                                    {r.x + 16.0f, r.y + 280.0f,
                                     r.w - 32.0f, 24.0f},
                                    "请求不包含任何能力", caption);
                            }
                            const std::uint64_t request_id =
                                auth.request_id;
                            const std::uint32_t selected_capabilities =
                                prompt.selected_capabilities;
                            if (panel.button(
                                    panel.id("notepad-agent-allow"),
                                    {r.x + 16.0f, r.y + 368.0f, 88.0f,
                                     28.0f},
                                    "允许", ButtonKind::primary)) {
                                resolve_front_agent_prompt(
                                    state, agency ? agency->host : nullptr, true);
                                (void)request_id;
                                (void)selected_capabilities;
                                changed = true;
                            } else if (panel.button(
                                           panel.id("notepad-agent-deny"),
                                           {r.x + 112.0f, r.y + 368.0f,
                                            88.0f, 28.0f},
                                           "拒绝", ButtonKind::ghost)) {
                                resolve_front_agent_prompt(
                                    state, agency ? agency->host : nullptr, false);
                                changed = true;
                            }
                        }

                        panel.label(
                            {r.x + 16.0f, r.y + clients_y, r.w - 32.0f,
                             24.0f},
                            "当前 Agent 连接", caption);
                        if (visible_clients == 0) {
                            panel.label(
                                {r.x + 16.0f, r.y + clients_y + 24.0f,
                                 r.w - 32.0f, 24.0f},
                                "当前没有 Agent 连接", caption);
                        }
                        for (std::size_t i = 0; i < visible_clients; ++i) {
                            const libliui_agency_client_info &client =
                                state.agent_clients[i];
                            const float row_y =
                                r.y + clients_y + 24.0f +
                                32.0f * static_cast<float>(i);
                            std::string status;
                            if (client.state ==
                                LIBLIUI_AGENCY_CLIENT_STATE_PENDING) {
                                status = "待授权";
                            } else if (client.profile[0] != 0) {
                                status = client.profile;
                            } else {
                                status = "已连接";
                            }
                            const std::string summary =
                                "PID " +
                                std::to_string(client.peer.pid) +
                                " · " + status + " · " +
                                capability_summary(client.capabilities);
                            panel.label(
                                {r.x + 16.0f, row_y, r.w - 96.0f, 24.0f},
                                summary, caption);
                            const std::string disconnect_id =
                                "notepad-agent-disconnect-" +
                                std::to_string(client.client_id);
                            if (panel.button(
                                    panel.id(disconnect_id),
                                    {r.right() - 72.0f, row_y,
                                     56.0f, 22.0f},
                                    "断开", ButtonKind::ghost)) {
                                if (agency) {
                                    (void)libliui_agency_host_disconnect_client(
                                        agency->host, client.client_id);
                                }
                                changed = true;
                            }
                        }
                        panel.set_accessibility_host_only(false);
                    },
                    true, true);
            }

            if (state.dialog == NotepadState::Dialog::none &&
                !state.settings_panel_open && !ui.menu_open() &&
                !ui.modal_open()) {
                float context_x = 0.0f;
                float context_y = 0.0f;
                if (ui.context_click(editor, &context_x, &context_y)) {
                    ui.focus_id(ui.id("editor"));
                    std::vector<libliui::ui::MenuItem> editor_menu;
                    editor_menu.push_back(
                        {.label = "撤销", .action = [&] { undo(); },
                         .disabled = state.undo.empty()});
                    editor_menu.push_back(
                        {.label = "重做", .action = [&] { redo(); },
                         .disabled = state.redo.empty()});
                    editor_menu.push_back(menu_separator());
                    editor_menu.push_back(
                        {.label = "剪切",
                         .action = [&] {
                             inject_key(XKB_KEY_x,
                                        libliui::wl::mod_ctrl);
                         }});
                    editor_menu.push_back(
                        {.label = "复制",
                         .action = [&] {
                             inject_key(XKB_KEY_c,
                                        libliui::wl::mod_ctrl);
                         }});
                    editor_menu.push_back(
                        {.label = "粘贴",
                         .action = [&] {
                             inject_key(XKB_KEY_v,
                                        libliui::wl::mod_ctrl);
                         }});
                    editor_menu.push_back(
                        {.label = "删除",
                         .action = [&] {
                             inject_key(XKB_KEY_Delete, 0);
                         }});
                    editor_menu.push_back(menu_separator());
                    editor_menu.push_back(
                        {.label = "全选",
                         .action = [&] {
                             inject_key(XKB_KEY_a,
                                        libliui::wl::mod_ctrl);
                         }});
                    ui.open_menu(context_x, context_y,
                                 std::move(editor_menu));
                }
            }

            const std::string before_edit = state.text;
            ui.text_area(ui.id("editor"), editor, state.text,
                         "开始写作……", true, state.word_wrap);
            if (state.text != before_edit) {
                state.undo.push_back(before_edit);
                if (state.undo.size() > 100) {
                    state.undo.erase(state.undo.begin());
                }
                state.redo.clear();
                state.find_cursor = 0;
                changed = true;
            }
            const bool dirty_now = state.text != state.saved_text;
            if (state.show_status) {
                ui.label(
                    {12.0f, h - status_h + 4.0f, w - 24.0f, 20.0f},
                    state.status + "  ·  " + count_text(state.text) +
                        (dirty_now ? "  ·  未保存" : ""),
                    theme.style(libliui::ui::type::caption,
                                theme.text_dim));
            }
            ui.end();
            if (ui.copy) {
                if (display.clipboard) {
                    (void)display.clipboard->set_text(
                        *ui.copy, display.input ? display.input->serial() : 0);
                }
                ui.copy.reset();
            }
            if (ui.want_paste) {
                ui.want_paste = false;
                if (display.clipboard) {
                    display.clipboard->get_text([&](std::string value) {
                        pending_paste = std::move(value);
                        schedule_render();
                    });
                }
            }
            if (display.input) {
                (void)display.input->set_text_input(ui.text_input,
                                                    window.get());
                display.input->set_cursor(ui.cursor);
            }
            input.consumed();
            if (agency && agency->frame_snapshot.attached() &&
                agency->frame_snapshot.take_want()) {
                renderer.capture_next(
                    *target,
                    [snapshot = &agency->frame_snapshot](
                        std::uint8_t *pixels, std::uint32_t width,
                        std::uint32_t height) {
                        snapshot->set_frame(pixels, width, height);
                    });
            }
            const std::array<float, 4> clear{0.0f, 0.0f, 0.0f, 1.0f};
            renderer.draw(*target, painter.prims(), clear, [&] {
                window->prepare_present();
            });
            const std::string window_title =
                state.path + (is_dirty ? " *" : "") + " - Notepad";
            if (window_title != last_title) {
                window->set_title(window_title);
                last_title = window_title;
            }
            if (changed || ui.needs_redraw() || ui.animating()) {
                schedule_render();
            }
            const double wake = ui.wake_at();
            if (std::isfinite(wake)) {
                const double delay = std::max(0.001, wake - now_seconds());
                loop.after(
                    std::chrono::milliseconds(
                        static_cast<std::int64_t>(delay * 1000.0)),
                    [&] { schedule_render(); });
            }
        };

        schedule_render = [&] {
            dirty = true;
            if (!window || target == nullptr || render_scheduled ||
                window->frame_pending()) {
                return;
            }
            render_scheduled = true;
            loop.defer([&] {
                render_scheduled = false;
                if (!dirty || !window || target == nullptr ||
                    window->frame_pending()) {
                    return;
                }
                render_frame();
            });
        };

        std::function<void()> poll_agency;
        if (agency_socket || atspi_requested) {
            auto runtime = std::make_unique<NotepadAgencyRuntime>();
            runtime->ui = &ui;
            runtime->window = window.get();
            runtime->state = &state;
            runtime->schedule_render = &schedule_render;
            runtime->save_document = save;
            runtime->new_document = new_document;

            libliui_agency_grant grant{};
            grant.struct_size =
                static_cast<std::uint32_t>(sizeof(grant));
            grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
            grant.capabilities =
                LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                LIBLIUI_AGENCY_CAPABILITY_ACT |
                LIBLIUI_AGENCY_CAPABILITY_INPUT |
                LIBLIUI_AGENCY_CAPABILITY_TIME |
                LIBLIUI_AGENCY_CAPABILITY_COMMAND |
                LIBLIUI_AGENCY_CAPABILITY_RENDER;
            libliui_agency_server_desc server_desc{};
            if (agency_socket) {
                server_desc.struct_size =
                    static_cast<std::uint32_t>(sizeof(server_desc));
                server_desc.socket_path = agency_socket->c_str();
                server_desc.grant = &grant;
                server_desc.max_clients = 4;
                server_desc.flags =
                    LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO;
            }

            libliui_agency_host_desc host_desc{};
            host_desc.struct_size =
                static_cast<std::uint32_t>(sizeof(host_desc));
            host_desc.app_name = "libliui Notepad";
            host_desc.app_version = "0.1";
            host_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
            host_desc.server = agency_socket
                                   ? &server_desc
                                   : nullptr;
            host_desc.atspi_application_name =
                atspi_requested ? "libliui notepad" : nullptr;
            if (libliui_agency_host_create(&host_desc, &runtime->host) ==
                    LIBLIUI_RESULT_OK &&
                runtime->host != nullptr) {
                libliui_agency_world *world =
                    libliui_agency_host_world(runtime->host);
                libliui_ui_agency_desc bridge_desc{};
                bridge_desc.struct_size =
                    static_cast<std::uint32_t>(sizeof(bridge_desc));
                bridge_desc.id_prefix = "notepad";
                bridge_desc.flags = LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS;
                if (world != nullptr) {
                    libliui_ui_agency_create(world, &bridge_desc,
                                             &runtime->bridge);
                    if (runtime->bridge != nullptr && runtime->ui != nullptr) {
                        runtime->automatic_projection.emplace(
                            *runtime->ui, runtime->bridge);
                    }
                }
                if (world != nullptr && runtime->bridge != nullptr) {
                    static constexpr const char *kNoArgs = "{}";
                    if (agency_socket) {
                        (void)runtime->frame_snapshot.attach(world);
                        runtime->frame_snapshot.set_refresh(
                            [&] { schedule_render(); });
                    }
                    const libliui_agency_command_desc new_command{
                        .struct_size = sizeof(libliui_agency_command_desc),
                        .name = "document.new",
                        .description = "Start a new Notepad document",
                        .arguments_json = kNoArgs,
                        .example_json = kNoArgs};
                    const libliui_agency_command_desc save_command{
                        .struct_size = sizeof(libliui_agency_command_desc),
                        .name = "document.save",
                        .description = "Save the current Notepad document",
                        .arguments_json = kNoArgs,
                        .example_json = kNoArgs};
                    (void)libliui_agency_world_add_command(world,
                                                           &new_command);
                    (void)libliui_agency_world_add_command(world,
                                                           &save_command);
                    std::uint64_t command_route_token = 0;
                    (void)libliui_agency_world_add_command_result_handler(
                        world, notepad_command_result, runtime.get(),
                        &command_route_token);
                    (void)libliui_agency_world_set_action_handler(
                        world, notepad_world_action, runtime.get());
                    (void)libliui_agency_world_set_input_handler(
                        world, notepad_input, runtime.get());
                    if (atspi_requested &&
                        !libliui_agency_host_atspi_available(runtime->host)) {
                        std::fprintf(stderr,
                                     "atspi unavailable: libliui notepad\n");
                    }
                    if (libliui_agency_host_has_server(runtime->host) ||
                        libliui_agency_host_atspi_available(runtime->host)) {
                        frame_world = world;
                        agency = std::move(runtime);
                        poll_agency = [&] {
                            if (!agency) {
                                return;
                            }
                            libliui_agency_world *current =
                                libliui_agency_host_world(agency->host);
                            if (current == nullptr) {
                                return;
                            }
                            const double time_before =
                                libliui_agency_world_time(current);
                            const int paused_before =
                                libliui_agency_world_is_paused(current);
                            (void)libliui_agency_host_tick(agency->host);
                            const auto drain_pending = [&](bool allow) {
                                for (;;) {
                                    libliui_agency_authorization
                                        *authorization = nullptr;
                                    if (libliui_agency_host_next_authorization(
                                            agency->host, &authorization) !=
                                            LIBLIUI_RESULT_OK ||
                                        authorization == nullptr) {
                                        break;
                                    }
                                    (void)libliui_agency_host_decide_authorization(
                                        agency->host,
                                        authorization->request_id,
                                        allow
                                            ? LIBLIUI_AGENCY_AUTHORIZATION_ALLOW
                                            : LIBLIUI_AGENCY_AUTHORIZATION_DENY,
                                        allow ? authorization
                                                    ->requested_capabilities
                                              : 0u);
                                    libliui_agency_authorization_destroy(
                                        authorization);
                                }
                            };
                            if (!state.agent_protocol_enabled) {
                                clear_agent_prompt_queue_decide(
                                    state, agency->host, false);
                                drain_pending(false);
                                state.agent_prompt_auto_open_suppressed = false;
                            } else if (!state.agent_protocol_ask) {
                                clear_agent_prompt_queue_decide(
                                    state, agency->host, true);
                                drain_pending(true);
                                state.agent_prompt_auto_open_suppressed = false;
                            } else {
                                for (;;) {
                                    libliui_agency_authorization *authorization = nullptr;
                                    if (libliui_agency_host_next_authorization(
                                            agency->host, &authorization) !=
                                            LIBLIUI_RESULT_OK ||
                                        authorization == nullptr) {
                                        break;
                                    }
                                    AgentPendingPrompt prompt;
                                    prompt.authorization = *authorization;
                                    prompt.selected_capabilities =
                                        authorization->requested_capabilities;
                                    state.agent_prompt_queue.push_back(prompt);
                                    libliui_agency_authorization_destroy(
                                        authorization);
                                }
                                if (!state.settings_panel_open) {
                                    state.agent_prompt.reset();
                                    if (!state.agent_prompt_queue.empty() &&
                                        !state.agent_prompt_auto_open_suppressed) {
                                        state.settings_panel_open = true;
                                        sync_agent_prompt_front(state);
                                    }
                                } else {
                                    sync_agent_prompt_front(state);
                                }
                                if (state.agent_prompt_queue.empty()) {
                                    state.agent_prompt_auto_open_suppressed = false;
                                }
                            }
                            if (state.settings_panel_open) {
                                libliui_agency_client_info *clients = nullptr;
                                std::uint32_t count = 0;
                                if (libliui_agency_host_list_clients(
                                        agency->host, &clients, &count) ==
                                    LIBLIUI_RESULT_OK) {
                                    state.agent_clients.clear();
                                    if (count != 0 && clients != nullptr) {
                                        state.agent_clients.assign(
                                            clients, clients + count);
                                    }
                                    libliui_agency_client_info_array_destroy(
                                        clients);
                                } else {
                                    state.agent_clients.clear();
                                }
                            }
                            if (libliui_agency_world_time(current) !=
                                    time_before ||
                                libliui_agency_world_is_paused(current) !=
                                    paused_before) {
                                schedule_render();
                            }
                            loop.after(std::chrono::milliseconds(16),
                                       poll_agency);
                        };
                        loop.after(std::chrono::milliseconds(16), poll_agency);
                    }
                }
            } else {
                std::fprintf(stderr, "notepad agency world unavailable\n");
            }
        }

        if (quit_after_ms > 0) {
            loop.after(std::chrono::milliseconds(quit_after_ms),
                       [&] { loop.quit(); });
        }
        schedule_render();
        loop.run();
        if (target != nullptr) {
            renderer.destroy_target(target);
            target = nullptr;
        }
        window.reset();
        return 0;
    } catch (const std::exception &exception) {
        std::fprintf(stderr, "notepad failed: %s\n", exception.what());
        return 1;
    }
}
