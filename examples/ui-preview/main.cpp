#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include <sys/epoll.h>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "core/loop.hpp"
#include "core/system_appearance.hpp"
#include "gfx/context.hpp"
#include "libliui/agency/agency.h"
#include "libliui/agency_host/host.h"
#include "libliui/ui_agency/auto_projection.hpp"
#include "libliui/ui_agency/projection.h"
#include "gfx/renderer.hpp"
#include "text/atlas.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/accessibility.hpp"
#include "ui/layout.hpp"
#include "ui/painter.hpp"
#include "ui/pointer_input.hpp"
#include "ui/tablet_pointer.hpp"
#include "ui/theme.hpp"
#include "ui/touch_pointer.hpp"
#include "ui/ui.hpp"
#include "wl/display.hpp"
#include "wl/window.hpp"

#include "../common/agency_frame_snapshot.hpp"

namespace {

using namespace libliui;
using ui::Align;
using ui::ButtonKind;
using ui::Color;
using ui::FrameInput;
using ui::Id;
using ui::Painter;
using ui::Rect;
using ui::TextStyle;
using ui::Theme;
using ui::Ui;

namespace layout = libliui::ui::layout;

constexpr float preview_margin = 24.0f;
constexpr float preview_top = 94.0f;
constexpr float preview_gap = 20.0f;
constexpr float preview_panel_height = 562.0f;
constexpr float preview_min_panel_width = 460.0f;

struct PanelState {
    std::string name;
    std::string notes;
    float value = 0.35f;
    bool enabled = true;
    int tab = 0;
    int segment = 1;
    std::string search;
};

void draw_panel(Ui &ui, const Theme &theme, Rect panel, Id base, PanelState &state, std::string_view mode, bool dark) {
    const Theme &saved = ui.use_theme(theme);
    ui.push_id(base);

    ui.label({panel.x + 24, panel.y + 26, panel.w - 48, 20}, mode, theme.style(ui::type::caption, theme.text_dim));
    ui.label({panel.x + 24, panel.y + 50, panel.w - 48, 38}, "通用控件", theme.style(ui::type::display, theme.accent));

    Rect r{panel.x + 24, panel.y + 100, panel.w - 48, panel.h - 124};
    struct ButtonSpec {
        const char *label;
        ButtonKind kind;
    };
    constexpr ButtonSpec button_specs[] = {
        {"保存", ButtonKind::primary},
        {"取消", ButtonKind::secondary},
        {"重置", ButtonKind::ghost},
        {"应用", ButtonKind::tonal},
    };
    const Rect buttons_area = ui::cut_top(r, 40);
    std::vector<layout::MeasuredItem> button_items;
    button_items.reserve(std::size(button_specs));
    for (const auto &spec : button_specs) {
        layout::MeasuredItem item;
        item.item = layout::with_hit_target({.min_width = 88.0f});
        item.measure = [&ui, &spec](layout::MeasureContext) {
            return ui.measure_button(spec.label, false, 40.0f);
        };
        button_items.push_back(std::move(item));
    }
    const layout::Result button_row = layout::flow_measured(
        buttons_area, button_items, layout::FlowOptions{.wrap = true, .gap = 8.0f, .cross_gap = 8.0f});
    for (std::size_t i = 0; i < std::size(button_specs); ++i) {
        (void)ui.button(ui.id(button_specs[i].label), button_row.rects[i], button_specs[i].label,
                        button_specs[i].kind);
    }

    Rect row = ui::cut_top(r, 42);
    const Rect toggle_rect{row.x, row.y + 7, 49, 28};
    if (ui.toggle(ui.id("enabled"), toggle_rect, state.enabled)) {
    }
    ui.label({toggle_rect.x + 50, row.y + 8, 90, 24}, "启用动画", theme.style(ui::type::label, theme.text));
    const Rect slider_rect{row.x + 150, row.y + 7, std::max(80.0f, row.w - 160), 28};
    if (ui.slider(ui.id("value"), slider_rect, state.value)) {
    }

    Rect tabs_rect = ui::cut_top(r, 38);
    static constexpr std::array<std::string_view, 3> tab_labels{"概览", "动画", "输入"};
    if (ui.tabs(ui.id("tabs"), tabs_rect, tab_labels, state.tab)) {
    }
    Rect segments_rect = ui::cut_top(r, 38);
    static constexpr std::array<std::string_view, 3> segments{"小", "中", "大"};
    if (ui.segmented(ui.id("segments"), segments_rect, segments, state.segment)) {
    }

    Rect text_row = ui::cut_top(r, 44);
    (void)ui.text_box(ui.id("name"), text_row, state.name, "输入名称", "search", "Ctrl K");
    Rect search_row = ui::cut_top(r, 44);
    (void)ui.text_box(ui.id("search"), search_row, state.search, "搜索控件", "search");

    Rect area = ui::cut_top(r, 116);
    ui.text_area(ui.id("notes"), area, state.notes, "写下你的想法", true);

    Rect footer = ui::cut_top(r, 52);
    if (ui.icon_button(ui.id("settings"), ui::cut_left(footer, 40), "settings", 18, false, "设置")) {
    }
    (void)ui.chip(ui.id("chip-a"), ui::cut_left(footer, 88), "已选中", true, "check");
    (void)ui.chip(ui.id("chip-b"), ui::cut_left(footer, 84), "可切换", false);
    ui.spinner({footer.x + 8, footer.y + 10, 26, 26}, dark ? theme.accent : theme.accent, 2.0f);
    ui.skeleton({footer.x + 52, footer.y + 14, 120, 14}, 7.0f);
    (void)ui.link(ui.id("link"), {footer.x + 190, footer.y + 10, 120, 32}, "查看文档", theme.style(ui::type::label, theme.accent));

    if (state.tab == 0) {
        ui.label({panel.x + 24, panel.y + panel.h - 32, panel.w - 48, 18}, "HiDPI · CJK · Vulkan 1.3 · sd-event", theme.style(ui::type::caption, theme.faint()));
    }

    ui.pop_id();
    ui.use_theme(saved);
}

struct PreviewAgencyRuntime {
    libliui_agency_host *host = nullptr;
    wl::Window *window = nullptr;
    libliui_ui_agency *bridge = nullptr;
    Ui *ui = nullptr;
    std::function<void()> *schedule_render = nullptr;
    std::function<void()> flush_pending_ui_requests;
    libliui_example::AgencyFrameSnapshot frame_snapshot;
    std::optional<libliui::ui_agency::AutoProjection<Ui>>
        automatic_projection;

    ~PreviewAgencyRuntime() {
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

libliui_result LIBLIUI_CALL preview_input(
    void *userdata, const char *event_json) {
    auto *runtime = static_cast<PreviewAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->window == nullptr ||
        event_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const nlohmann::json event = nlohmann::json::parse(event_json);
        if (!event.is_object() || !event.contains("type") ||
            !event["type"].is_string()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::string type = event["type"].get<std::string>();
        if (type == "pointer") {
            wl::PointerEvent pointer{};
            const std::string phase =
                event.value("phase", std::string("move"));
            if (phase == "enter") {
                pointer.type = wl::PointerEvent::enter;
            } else if (phase == "leave") {
                pointer.type = wl::PointerEvent::leave;
            } else if (phase == "move" || phase == "motion") {
                pointer.type = wl::PointerEvent::motion;
            } else if (phase == "press") {
                pointer.type = wl::PointerEvent::press;
            } else if (phase == "release") {
                pointer.type = wl::PointerEvent::release;
            } else if (phase == "scroll") {
                pointer.type = wl::PointerEvent::scroll;
            } else if (phase == "relative_motion") {
                pointer.type = wl::PointerEvent::relative_motion;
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
            wl::KeyEvent key{};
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
            wl::TextInputEvent text{};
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

libliui_result LIBLIUI_CALL preview_ui_action_args(
    void *userdata, std::uint64_t ui_id, const char *action,
    const char *args_json) {
    auto *runtime = static_cast<PreviewAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->ui == nullptr || action == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const std::string_view action_name(action);
    if (action_name == "focus") {
        runtime->ui->focus_id(static_cast<Id>(ui_id));
    } else if (action_name == "click" || action_name == "toggle") {
        runtime->ui->request_activate(static_cast<Id>(ui_id));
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
            // Ui exposes slider numeric semantics as 0..100; request_value()
            // consumes the normalized 0..1 value.
            runtime->ui->request_value(
                static_cast<Id>(ui_id),
                std::clamp(value / 100.0, 0.0, 1.0));
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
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
            runtime->ui->request_text_scroll(
                static_cast<Id>(ui_id), static_cast<std::size_t>(start),
                static_cast<std::size_t>(end),
                args.value("to_point", false),
                static_cast<ui::TextScrollType>(type),
                args.value("x", 0.0), args.value("y", 0.0));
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

libliui_result LIBLIUI_CALL preview_world_action(
    void *userdata, const char *node, const char *action,
    const char *args_json) {
    auto *runtime = static_cast<PreviewAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->bridge == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const libliui_result value = libliui_ui_agency_dispatch_action_args(
        runtime->bridge, node, action, args_json, preview_ui_action_args,
        runtime);
    // LAP 0.3: Ui request_* helpers queue for the next frame; drain the queued
    // semantic requests and run ui.end() (AutoProjection -> World) synchronously
    // before returning so act embeds real changes / semantic_changed=true.
    if (value == LIBLIUI_RESULT_OK && runtime->flush_pending_ui_requests) {
        runtime->flush_pending_ui_requests();
    }
    return value;
}

} // namespace

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    unsigned window_width = 1120;
    bool atspi_requested = false;
    std::optional<std::string> agency_socket;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
            continue;
        }
        if (arg == "--width" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value < 720ul || value > 1800ul) {
                std::fprintf(stderr, "invalid --width value (720..1800)\n");
                return 2;
            }
            window_width = static_cast<unsigned>(value);
            continue;
        }
        if (arg == "--atspi") {
            atspi_requested = true;
            continue;
        }
        if (arg == "--agency" && i + 1 < argc) {
            agency_socket = std::string(argv[++i]);
            continue;
        }
        std::fprintf(stderr,
                     "usage: %s [--quit-after-ms N] [--width N] [--atspi] "
                     "[--agency SOCKET]\n",
                     argv[0]);
        return 2;
    }

    try {
        Loop loop;
        wl::Display display(loop);
        gfx::Context gpu(display.display);
        gfx::Renderer renderer(gpu);

        text::Fonts fonts{text::FontSpec{}};
        text::Shaper shaper{fonts};
        text::Atlas atlas{renderer, fonts};
        Painter painter{atlas, shaper, fonts};
        Ui ui;
        ui::TouchPointer touch_pointer;
        ui::PointerInput pointer_input;
        ui::TabletPointer tablet_pointer;
        if (atspi_requested || agency_socket.has_value()) {
            ui.set_accessibility_enabled(true);
        }
        FrameInput input;
        const system::Appearance appearance =
            system::read_appearance().value_or(system::Appearance{});
        const Theme dark_base = Theme::dark_theme();
        const Theme light_base = Theme::light();
        Theme dark = dark_base;
        Theme light = light_base;
        const auto apply_appearance = [&](system::Appearance value) {
            dark = dark_base;
            light = light_base;
            if (value.high_contrast) {
                dark = ui::high_contrast_theme(dark);
                light = ui::high_contrast_theme(light);
            }
            if (value.reduced_motion) {
                dark.motion = 0.0f;
                light.motion = 0.0f;
            }
        };
        apply_appearance(appearance);
        PanelState left_state{.name = "", .notes = "天地玄黄，宇宙洪荒。\n日月盈昃，辰宿列张。"};
        PanelState right_state{.name = "奇门", .notes = "先画图，发现缺口，再补库级能力。", .value = 0.65f, .enabled = false, .tab = 1, .search = "动画"};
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
        std::unique_ptr<wl::Window> window;
        std::unique_ptr<PreviewAgencyRuntime> agency;
        gfx::Target *target = nullptr;
        std::function<void()> schedule_render;
        std::function<void()> render_frame;

        wl::Window::Callbacks callbacks{
            .configure =
                [&](std::optional<bool>) {
                    dirty = true;
                    if (window && schedule_render) {
                        schedule_render();
                    }
                },
            .close =
                [&] {
                    loop.quit();
                },
            .frame =
                [&] {
                    if (dirty) {
                        schedule_render();
                    }
                },
            .pointer =
                [&](const wl::PointerEvent &event) {
                    wl::PointerEvent local = event;
                    if (window) {
                        const float margin = static_cast<float>(window->margin());
                        local.x -= margin;
                        local.y -= margin;
                    }
                    pointer_input.on_pointer(local);
                    dirty = true;
                    if (window && schedule_render) {
                        schedule_render();
                    }
                },
            .key =
                [&](const wl::KeyEvent &event) {
                    if (event.pressed && event.keysym == XKB_KEY_Escape) {
                        loop.quit();
                    }
                },
            .focus = [&](bool) {},
            .text_input = [&](const wl::TextInputEvent &event) {
                input.delete_before += event.delete_before;
                input.delete_after += event.delete_after;
                input.commit += event.commit;
                input.preedit.emplace(event.preedit);
                input.preedit_cursor = event.preedit_cursor;
                input.preedit_cursor_end = event.preedit_cursor_end;
                input.preedit_hints = event.preedit_hints;
                input.text_input_action = event.action;
                dirty = true;
                if (window && schedule_render) {
                    schedule_render();
                }
            },
            .touch =
                [&](const wl::TouchEvent &event) {
                    wl::TouchEvent local = event;
                    if (window) {
                        const float margin = static_cast<float>(window->margin());
                        local.x -= margin;
                        local.y -= margin;
                    }
                    touch_pointer.on_touch(local);
                    dirty = true;
                    if (window && schedule_render) {
                        schedule_render();
                    }
                },
            .tablet =
                [&](const wl::TabletEvent &event) {
                    wl::TabletEvent local = event;
                    if (window) {
                        const float margin = static_cast<float>(window->margin());
                        local.x -= margin;
                        local.y -= margin;
                    }
                    tablet_pointer.on_tablet(local);
                    dirty = true;
                    if (window && schedule_render) {
                        schedule_render();
                    }
                },
        };

        const float available_width = static_cast<float>(window_width) - preview_margin * 2.0f;
        layout::Breakpoints preview_breakpoints;
        preview_breakpoints.compact_max = preview_min_panel_width * 2.0f + preview_gap;
        const bool stacked =
            layout::width_class(available_width, preview_breakpoints) == layout::WidthClass::compact;
        const float window_height = stacked
                                        ? preview_top + preview_panel_height * 2.0f + preview_gap + preview_margin
                                        : preview_top + preview_panel_height + preview_margin;
        window = std::make_unique<wl::Window>(display, std::move(callbacks), static_cast<int>(window_width),
                                              static_cast<int>(window_height));
        window->set_title("libliui_ui · 通用控件预览");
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
            shaper.begin_frame(text::Shaper::Surface::window);
            painter.begin(static_cast<float>(window->scale()),
                          static_cast<float>(window->margin()),
                          static_cast<float>(window->margin()));

            const float w = static_cast<float>(window->width());
            const float h = static_cast<float>(window->height());
            painter.rect({0, 0, w, h}, dark.bg, 0.0f);
            painter.text(28.0f, 48.0f, "libliui_ui", dark.style(ui::type::display, dark.text));
            painter.text(28.0f, 74.0f, "即时模式 · 动画 · 控件 · 文本编辑 · 只保留通用能力", dark.style(ui::type::caption, dark.text_dim));

            const Rect panel_area{preview_margin,
                                  preview_top,
                                  w - preview_margin * 2.0f,
                                  h - preview_top - preview_margin};
            const std::array<layout::Item, 2> panel_items{{
                {.height = preview_panel_height},
                {.height = preview_panel_height},
            }};
            layout::GridOptions panel_options;
            panel_options.min_cell_width = preview_min_panel_width;
            panel_options.gap = preview_gap;
            panel_options.row_gap = preview_gap;
            const layout::Result panels = layout::grid(panel_area, panel_items, panel_options);
            if (panels.rects.size() != 2) {
                return;
            }
            const Rect &left = panels.rects[0];
            const Rect &right = panels.rects[1];
            painter.rect(left, dark.surface, dark.radius_window(0.0f), dark.line(1.2f), 1.0f);
            painter.rect(right, light.surface, light.radius_window(0.0f), light.line(1.2f), 1.0f);

            input.actions.clear();
            input.mods = display.input ? display.input->mods() : 0;
            pointer_input.apply(input);
            touch_pointer.apply(input);
            tablet_pointer.apply(input);
            ui.begin(painter, dark, w, h, now_seconds(), input);
            ui.accessibility_window(ui.id("preview-window"), {0, 0, w, h},
                                    "libliui_ui · 通用控件预览");
            draw_panel(ui, dark, left, ui.id("left"), left_state, "Dark · Obsidian", true);
            draw_panel(ui, light, right, ui.id("right"), right_state, "Light · Paper", false);
            ui.end();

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
            input.consumed();
            const std::array<float, 4> clear{0.0f, 0.0f, 0.0f, 1.0f};
            renderer.draw(*target, painter.prims(), clear, [&] {
                window->prepare_present();
            });

            if (dirty) {
                schedule_render();
            }
        };

        schedule_render = [&] {
            dirty = true;
            if (!window || target == nullptr || render_scheduled || window->frame_pending()) {
                return;
            }
            render_scheduled = true;
            loop.defer([&] {
                render_scheduled = false;
                if (!dirty || !window || target == nullptr || window->frame_pending()) {
                    return;
                }
                render_frame();
            });
        };

        std::unique_ptr<system::AppearanceWatcher> appearance_watcher =
            system::AppearanceWatcher::create(
                loop, appearance, [&](system::Appearance next) {
                    apply_appearance(next);
                    dirty = true;
                    schedule_render();
                });

        std::function<void()> poll_agency;
        if (agency_socket || atspi_requested) {
            auto runtime = std::make_unique<PreviewAgencyRuntime>();
            runtime->ui = &ui;
            runtime->window = window.get();
            runtime->schedule_render = &schedule_render;
            runtime->flush_pending_ui_requests = [&]() {
                if (!window || target == nullptr) {
                    return;
                }
                painter.begin(static_cast<float>(window->scale()),
                              static_cast<float>(window->margin()),
                              static_cast<float>(window->margin()));
                const float w = static_cast<float>(window->width());
                const float h = static_cast<float>(window->height());
                const Rect panel_area{preview_margin,
                                      preview_top,
                                      w - preview_margin * 2.0f,
                                      h - preview_top - preview_margin};
                const std::array<layout::Item, 2> panel_items{{
                    {.height = preview_panel_height},
                    {.height = preview_panel_height},
                }};
                layout::GridOptions panel_options;
                panel_options.min_cell_width = preview_min_panel_width;
                panel_options.gap = preview_gap;
                panel_options.row_gap = preview_gap;
                const layout::Result panels = layout::grid(panel_area, panel_items, panel_options);
                if (panels.rects.size() != 2) {
                    return;
                }
                const Rect &left = panels.rects[0];
                const Rect &right = panels.rects[1];
                input.actions.clear();
                input.mods = 0;
                ui.begin(painter, dark, w, h, now_seconds(), input);
                ui.accessibility_window(ui.id("preview-window"), {0, 0, w, h},
                                        "libliui_ui · 通用控件预览");
                draw_panel(ui, dark, left, ui.id("left"), left_state, "Dark · Obsidian", true);
                draw_panel(ui, light, right, ui.id("right"), right_state, "Light · Paper", false);
                ui.end();
                input.consumed();
            };

            libliui_agency_grant grant{};
            grant.struct_size =
                static_cast<std::uint32_t>(sizeof(grant));
            grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
            grant.capabilities =
                LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                LIBLIUI_AGENCY_CAPABILITY_ACT |
                LIBLIUI_AGENCY_CAPABILITY_INPUT |
                LIBLIUI_AGENCY_CAPABILITY_TIME |
                LIBLIUI_AGENCY_CAPABILITY_RENDER;
            libliui_agency_server_desc server_desc{};
            if (agency_socket) {
                server_desc.struct_size =
                    static_cast<std::uint32_t>(sizeof(server_desc));
                server_desc.socket_path = agency_socket->c_str();
                server_desc.grant = &grant;
                server_desc.max_clients = 4;
            }

            libliui_agency_host_desc host_desc{};
            host_desc.struct_size =
                static_cast<std::uint32_t>(sizeof(host_desc));
            host_desc.app_name = "libliui UI preview";
            host_desc.app_version = "0.1";
            host_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
            host_desc.server = agency_socket ? &server_desc : nullptr;
            host_desc.atspi_application_name =
                atspi_requested ? "libliui preview" : nullptr;
            if (libliui_agency_host_create(&host_desc, &runtime->host) ==
                    LIBLIUI_RESULT_OK &&
                runtime->host != nullptr) {
                libliui_agency_world *world =
                    libliui_agency_host_world(runtime->host);
                libliui_ui_agency_desc bridge_desc{};
                bridge_desc.struct_size =
                    static_cast<std::uint32_t>(sizeof(bridge_desc));
                bridge_desc.id_prefix = "preview";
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
                    if (agency_socket) {
                        (void)runtime->frame_snapshot.attach(world);
                        runtime->frame_snapshot.set_refresh(
                            [&] { schedule_render(); });
                    }
                    (void)libliui_agency_world_set_action_handler(
                        world, preview_world_action, runtime.get());
                    (void)libliui_agency_world_set_input_handler(
                        world, preview_input, runtime.get());
                    if (atspi_requested &&
                        !libliui_agency_host_atspi_available(runtime->host)) {
                        std::fprintf(stderr,
                                     "atspi unavailable: libliui preview\n");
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
                std::fprintf(stderr, "ui preview agency world unavailable\n");
            }
        }

        if (quit_after_ms > 0) {
            loop.after(std::chrono::milliseconds(quit_after_ms), [&] {
                loop.quit();
            });
        }

        schedule_render();
        loop.run();

        if (target != nullptr) {
            renderer.destroy_target(target);
            target = nullptr;
        }
        window.reset();
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "libliui UI preview failed: %s\n", error.what());
        return 1;
    }
}
