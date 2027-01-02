#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <linux/input-event-codes.h>

#include <libliui/core/log.hpp>
#include "libliui/core/window.h"
#include "ui/painter.hpp"
#include "wl/clipboard.hpp"
#include "wl/input.hpp"

namespace {

libliui_core_window *find_window(libliui_core_application *app, std::uint64_t id) noexcept {
    if (app == nullptr) {
        return nullptr;
    }
    const auto it = app->windows.find(id);
    return it == app->windows.end() ? nullptr : it->second.get();
}

void schedule_window_render(libliui_core_application *app, std::uint64_t id) noexcept;
void render_window(libliui_core_application *app, libliui_core_window *window) noexcept;

constexpr std::size_t callback_field_end(std::size_t offset, std::size_t size) noexcept {
    return offset + size;
}

#define LIBLIUI_CALLBACK_FIELD_END(field) \
    callback_field_end(offsetof(libliui_core_window_callbacks, field), \
                       sizeof(static_cast<libliui_core_window_callbacks *>(nullptr)->field))

constexpr std::size_t window_callbacks_base_size = LIBLIUI_CALLBACK_FIELD_END(close_userdata);
constexpr std::size_t text_input_state_base_size =
    offsetof(libliui_core_text_input_state, content_hint);
constexpr std::size_t text_input_event_base_size =
    offsetof(libliui_core_text_input_event, preedit_cursor_end);

libliui::gfx::OutputColorSpace output_color_space_for(
    libliui::wl::Window::ColorMode mode) noexcept {
    switch (mode) {
    case libliui::wl::Window::ColorMode::scrgb_linear:
        return libliui::gfx::OutputColorSpace::scrgb_linear;
    case libliui::wl::Window::ColorMode::bt2100_pq:
        return libliui::gfx::OutputColorSpace::bt2100_pq;
    case libliui::wl::Window::ColorMode::display_p3:
        return libliui::gfx::OutputColorSpace::display_p3;
    default:
        return libliui::gfx::OutputColorSpace::srgb;
    }
}

void copy_window_callbacks(libliui_core_window_callbacks &dst,
                           const libliui_core_window_callbacks *src) noexcept {
    dst = {};
    dst.struct_size = sizeof(dst);
    if (src == nullptr) {
        return;
    }
    dst.frame = src->frame;
    dst.frame_userdata = src->frame_userdata;
    dst.close = src->close;
    dst.close_userdata = src->close_userdata;
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(pointer_userdata)) {
        dst.pointer = src->pointer;
        dst.pointer_userdata = src->pointer_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(key_userdata)) {
        dst.key = src->key;
        dst.key_userdata = src->key_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(focus_userdata)) {
        dst.focus = src->focus;
        dst.focus_userdata = src->focus_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(text_input_userdata)) {
        dst.text_input = src->text_input;
        dst.text_input_userdata = src->text_input_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(paste_userdata)) {
        dst.paste = src->paste;
        dst.paste_userdata = src->paste_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(state_userdata)) {
        dst.state = src->state;
        dst.state_userdata = src->state_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(touch_userdata)) {
        dst.touch = src->touch;
        dst.touch_userdata = src->touch_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(tablet_userdata)) {
        dst.tablet = src->tablet;
        dst.tablet_userdata = src->tablet_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(tablet_pad_userdata)) {
        dst.tablet_pad = src->tablet_pad;
        dst.tablet_pad_userdata = src->tablet_pad_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(drag_userdata)) {
        dst.drag = src->drag;
        dst.drag_userdata = src->drag_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(drag_source_userdata)) {
        dst.drag_source = src->drag_source;
        dst.drag_source_userdata = src->drag_source_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(pointer_constraint_userdata)) {
        dst.pointer_constraint = src->pointer_constraint;
        dst.pointer_constraint_userdata = src->pointer_constraint_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(color_userdata)) {
        dst.color = src->color;
        dst.color_userdata = src->color_userdata;
    }
    if (src->struct_size >= LIBLIUI_CALLBACK_FIELD_END(text_input_language_userdata)) {
        dst.text_input_language = src->text_input_language;
        dst.text_input_language_userdata = src->text_input_language_userdata;
    }
}

#undef LIBLIUI_CALLBACK_FIELD_END

std::uint32_t public_pointer_type(libliui::wl::PointerEvent::Type type) noexcept {
    switch (type) {
        case libliui::wl::PointerEvent::enter:
            return LIBLIUI_CORE_POINTER_ENTER;
        case libliui::wl::PointerEvent::leave:
            return LIBLIUI_CORE_POINTER_LEAVE;
        case libliui::wl::PointerEvent::motion:
            return LIBLIUI_CORE_POINTER_MOVE;
        case libliui::wl::PointerEvent::press:
            return LIBLIUI_CORE_POINTER_PRESS;
        case libliui::wl::PointerEvent::release:
            return LIBLIUI_CORE_POINTER_RELEASE;
        case libliui::wl::PointerEvent::scroll:
            return LIBLIUI_CORE_POINTER_SCROLL;
        case libliui::wl::PointerEvent::relative_motion:
            return LIBLIUI_CORE_POINTER_RELATIVE_MOVE;
    }
    return LIBLIUI_CORE_POINTER_MOVE;
}

std::uint32_t public_touch_type(libliui::wl::TouchEvent::Type type) noexcept {
    switch (type) {
        case libliui::wl::TouchEvent::down:
            return LIBLIUI_CORE_TOUCH_DOWN;
        case libliui::wl::TouchEvent::move:
            return LIBLIUI_CORE_TOUCH_MOVE;
        case libliui::wl::TouchEvent::up:
            return LIBLIUI_CORE_TOUCH_UP;
        case libliui::wl::TouchEvent::cancel:
            return LIBLIUI_CORE_TOUCH_CANCEL;
    }
    return LIBLIUI_CORE_TOUCH_CANCEL;
}

std::uint32_t public_tablet_type(libliui::wl::TabletEvent::Type type) noexcept {
    switch (type) {
        case libliui::wl::TabletEvent::Type::proximity_in:
            return LIBLIUI_CORE_TABLET_PROXIMITY_IN;
        case libliui::wl::TabletEvent::Type::proximity_out:
            return LIBLIUI_CORE_TABLET_PROXIMITY_OUT;
        case libliui::wl::TabletEvent::Type::down:
            return LIBLIUI_CORE_TABLET_DOWN;
        case libliui::wl::TabletEvent::Type::up:
            return LIBLIUI_CORE_TABLET_UP;
        case libliui::wl::TabletEvent::Type::motion:
            return LIBLIUI_CORE_TABLET_MOTION;
        case libliui::wl::TabletEvent::Type::pressure:
            return LIBLIUI_CORE_TABLET_PRESSURE;
        case libliui::wl::TabletEvent::Type::distance:
            return LIBLIUI_CORE_TABLET_DISTANCE;
        case libliui::wl::TabletEvent::Type::tilt:
            return LIBLIUI_CORE_TABLET_TILT;
        case libliui::wl::TabletEvent::Type::rotation:
            return LIBLIUI_CORE_TABLET_ROTATION;
        case libliui::wl::TabletEvent::Type::slider:
            return LIBLIUI_CORE_TABLET_SLIDER;
        case libliui::wl::TabletEvent::Type::wheel:
            return LIBLIUI_CORE_TABLET_WHEEL;
        case libliui::wl::TabletEvent::Type::button:
            return LIBLIUI_CORE_TABLET_BUTTON;
    }
    return LIBLIUI_CORE_TABLET_MOTION;
}

std::uint32_t public_tablet_pad_type(
    libliui::wl::TabletPadEvent::Type type) noexcept {
    switch (type) {
        case libliui::wl::TabletPadEvent::Type::button:
            return LIBLIUI_CORE_TABLET_PAD_BUTTON;
        case libliui::wl::TabletPadEvent::Type::ring:
            return LIBLIUI_CORE_TABLET_PAD_RING;
        case libliui::wl::TabletPadEvent::Type::strip:
            return LIBLIUI_CORE_TABLET_PAD_STRIP;
        case libliui::wl::TabletPadEvent::Type::dial:
            return LIBLIUI_CORE_TABLET_PAD_DIAL;
        case libliui::wl::TabletPadEvent::Type::mode_switch:
            return LIBLIUI_CORE_TABLET_PAD_MODE_SWITCH;
    }
    return LIBLIUI_CORE_TABLET_PAD_BUTTON;
}

std::uint32_t public_drag_type(libliui::wl::DragEvent::Type type) noexcept {
    switch (type) {
        case libliui::wl::DragEvent::Type::enter:
            return LIBLIUI_CORE_DRAG_ENTER;
        case libliui::wl::DragEvent::Type::motion:
            return LIBLIUI_CORE_DRAG_MOTION;
        case libliui::wl::DragEvent::Type::leave:
            return LIBLIUI_CORE_DRAG_LEAVE;
        case libliui::wl::DragEvent::Type::drop:
            return LIBLIUI_CORE_DRAG_DROP;
    }
    return LIBLIUI_CORE_DRAG_ENTER;
}

std::uint32_t public_drag_source_type(
    libliui::wl::DragSourceEvent::Type type) noexcept {
    switch (type) {
        case libliui::wl::DragSourceEvent::Type::drop_performed:
            return LIBLIUI_CORE_DRAG_SOURCE_DROP_PERFORMED;
        case libliui::wl::DragSourceEvent::Type::finished:
            return LIBLIUI_CORE_DRAG_SOURCE_FINISHED;
        case libliui::wl::DragSourceEvent::Type::cancelled:
            return LIBLIUI_CORE_DRAG_SOURCE_CANCELLED;
    }
    return LIBLIUI_CORE_DRAG_SOURCE_FINISHED;
}

std::uint32_t public_pointer_constraint_type(
    libliui::wl::PointerConstraintEvent::Type type) noexcept {
    switch (type) {
        case libliui::wl::PointerConstraintEvent::Type::locked:
            return LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_LOCKED;
        case libliui::wl::PointerConstraintEvent::Type::unlocked:
            return LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_UNLOCKED;
        case libliui::wl::PointerConstraintEvent::Type::confined:
            return LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_CONFINED;
        case libliui::wl::PointerConstraintEvent::Type::unconfined:
            return LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_UNCONFINED;
    }
    return LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_UNLOCKED;
}

std::uint32_t public_pointer_button(std::uint32_t button) noexcept {
    switch (button) {
        case BTN_LEFT:
            return LIBLIUI_CORE_POINTER_BUTTON_LEFT;
        case BTN_RIGHT:
            return LIBLIUI_CORE_POINTER_BUTTON_RIGHT;
        case BTN_MIDDLE:
            return LIBLIUI_CORE_POINTER_BUTTON_MIDDLE;
        default:
            return LIBLIUI_CORE_POINTER_BUTTON_OTHER;
    }
}

std::optional<libliui::wl::Cursor> internal_cursor(libliui_core_cursor cursor) noexcept {
    switch (cursor) {
        case LIBLIUI_CORE_CURSOR_HIDDEN:
            return libliui::wl::Cursor::hidden;
        case LIBLIUI_CORE_CURSOR_ARROW:
            return libliui::wl::Cursor::arrow;
        case LIBLIUI_CORE_CURSOR_POINTER:
            return libliui::wl::Cursor::pointer;
        case LIBLIUI_CORE_CURSOR_TEXT:
            return libliui::wl::Cursor::text;
        case LIBLIUI_CORE_CURSOR_GRABBING:
            return libliui::wl::Cursor::grabbing;
        case LIBLIUI_CORE_CURSOR_N_RESIZE:
            return libliui::wl::Cursor::n_resize;
        case LIBLIUI_CORE_CURSOR_S_RESIZE:
            return libliui::wl::Cursor::s_resize;
        case LIBLIUI_CORE_CURSOR_E_RESIZE:
            return libliui::wl::Cursor::e_resize;
        case LIBLIUI_CORE_CURSOR_W_RESIZE:
            return libliui::wl::Cursor::w_resize;
        case LIBLIUI_CORE_CURSOR_NE_RESIZE:
            return libliui::wl::Cursor::ne_resize;
        case LIBLIUI_CORE_CURSOR_NW_RESIZE:
            return libliui::wl::Cursor::nw_resize;
        case LIBLIUI_CORE_CURSOR_SE_RESIZE:
            return libliui::wl::Cursor::se_resize;
        case LIBLIUI_CORE_CURSOR_SW_RESIZE:
            return libliui::wl::Cursor::sw_resize;
    }
    return std::nullopt;
}

void schedule_after_input(libliui_core_application *app, std::uint64_t id) noexcept {
    libliui_core_window *window = find_window(app, id);
    if (window == nullptr) {
        return;
    }
    window->dirty = true;
    if (window->ready) {
        schedule_window_render(app, id);
    }
}

void deliver_paste(libliui_core_application *app, std::uint64_t id, std::string text,
                   libliui_core_paste_source source) noexcept {
    libliui_core_window *target = find_window(app, id);
    if (target == nullptr) {
        return;
    }
    if (target->callbacks.paste != nullptr) {
        libliui_core_paste_event event{};
        event.struct_size = sizeof(event);
        event.text = text.empty() ? nullptr : text.data();
        event.text_length = static_cast<std::uint32_t>(text.size());
        event.source = static_cast<std::uint32_t>(source);
        try {
            target->callbacks.paste(target, &event, target->callbacks.paste_userdata);
        } catch (...) {
            // C callbacks must not propagate exceptions across the ABI.
        }
    }
    schedule_after_input(app, id);
}

void fill_window_state(const libliui_core_window &window, libliui_core_window_state &state) noexcept {
    state.flags = 0;
    state.scale = 1.0f;
    state.width = 0;
    state.height = 0;
    if (window.native == nullptr) {
        return;
    }
    const libliui::wl::Window &native = *window.native;
    if (native.maximized()) {
        state.flags |= LIBLIUI_CORE_WINDOW_STATE_MAXIMIZED;
    }
    if (native.fullscreen()) {
        state.flags |= LIBLIUI_CORE_WINDOW_STATE_FULLSCREEN;
    }
    if (native.activated()) {
        state.flags |= LIBLIUI_CORE_WINDOW_STATE_ACTIVATED;
    }
    if (native.tiled()) {
        state.flags |= LIBLIUI_CORE_WINDOW_STATE_TILED;
    }
    if (native.client_side_decorations()) {
        state.flags |= LIBLIUI_CORE_WINDOW_STATE_CLIENT_SIDE_DECORATIONS;
    }
    state.scale = static_cast<float>(native.scale());
    state.width = static_cast<std::uint32_t>(native.width());
    state.height = static_cast<std::uint32_t>(native.height());
}

void notify_window_state(libliui_core_window *window) noexcept {
    if (window == nullptr || window->native == nullptr || window->callbacks.state == nullptr) {
        return;
    }
    libliui_core_window_state state{};
    state.struct_size = sizeof(state);
    fill_window_state(*window, state);
    try {
        window->callbacks.state(window, &state, window->callbacks.state_userdata);
    } catch (...) {
        // C callbacks must not propagate exceptions across the ABI.
    }
}

libliui::wl::Window::Callbacks window_callbacks(libliui_core_application *app, std::uint64_t id) {
    const libliui_core_window *registered = find_window(app, id);
    const bool accepts_drop =
        registered != nullptr && registered->callbacks.drag != nullptr;
    return libliui::wl::Window::Callbacks{
        .configure =
            [app, id](std::optional<bool>) {
                if (libliui_core_window *window = find_window(app, id)) {
                    window->dirty = true;
                    if (window->ready) {
                        schedule_window_render(app, id);
                    }
                    notify_window_state(window);
                }
            },
        .close =
            [app, id] {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.close != nullptr) {
                    try {
                        window->callbacks.close(window->callbacks.close_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                } else {
                    (void)libliui_core_application_stop(app);
                }
            },
        .frame =
            [app, id] {
                if (libliui_core_window *window = find_window(app, id)) {
                    if (window->dirty && window->ready) {
                        schedule_window_render(app, id);
                    }
                }
            },
        .pointer =
            [app, id](const libliui::wl::PointerEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.pointer != nullptr) {
                    libliui_core_pointer_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.type = public_pointer_type(event.type);
                    public_event.button = (event.type == libliui::wl::PointerEvent::press ||
                                           event.type == libliui::wl::PointerEvent::release)
                                              ? public_pointer_button(event.button)
                                              : LIBLIUI_CORE_POINTER_BUTTON_NONE;
                    const libliui::wl::Input *input =
                        app->wayland != nullptr ? app->wayland->display.input.get() : nullptr;
                    public_event.mods = input != nullptr ? input->mods() : 0;
                    const float margin =
                        window->native != nullptr ? static_cast<float>(window->native->margin()) : 0.0f;
                    public_event.x = event.x - margin;
                    public_event.y = event.y - margin;
                    public_event.scroll_x = event.dx;
                    public_event.scroll_y = event.dy;
                    public_event.time = event.time;
                    public_event.wheel = event.wheel;
                    public_event.stop = event.stop;
                    public_event.cancelled = event.cancelled;
                    public_event.relative_x = event.relative_x;
                    public_event.relative_y = event.relative_y;
                    if (event.type == libliui::wl::PointerEvent::press) {
                        if (event.button == BTN_LEFT) {
                            constexpr std::uint32_t click_interval_ms = 400;
                            constexpr float click_distance = 6.0f;
                            const float dx = public_event.x - window->last_click_x;
                            const float dy = public_event.y - window->last_click_y;
                            const bool in_time =
                                window->last_click_count != 0 &&
                                static_cast<std::uint32_t>(event.time - window->last_click_time) <=
                                    click_interval_ms;
                            const bool near =
                                dx * dx + dy * dy <= click_distance * click_distance;
                            window->last_click_count =
                                in_time && near ? std::min(4u, window->last_click_count + 1) : 1;
                            window->last_click_time = event.time;
                            window->last_click_x = public_event.x;
                            window->last_click_y = public_event.y;
                            public_event.click_count = window->last_click_count;
                            public_event.double_click = public_event.click_count >= 2;
                        } else {
                            window->last_click_count = 0;
                        }
                    }
                    try {
                        window->callbacks.pointer(window, &public_event, window->callbacks.pointer_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .key =
            [app, id](const libliui::wl::KeyEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.key != nullptr) {
                    libliui_core_key_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.keysym = event.keysym;
                    public_event.mods = event.mods;
                    public_event.serial = event.serial;
                    public_event.pressed = event.pressed;
                    public_event.repeat = event.repeat;
                    public_event.text = event.text.empty() ? nullptr : event.text.data();
                    public_event.text_length = static_cast<std::uint32_t>(event.text.size());
                    try {
                        window->callbacks.key(window, &public_event, window->callbacks.key_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .focus =
            [app, id](bool focused) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.focus != nullptr) {
                    try {
                        window->callbacks.focus(window, focused, window->callbacks.focus_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .text_input =
            [app, id](const libliui::wl::TextInputEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.text_input != nullptr) {
                    libliui_core_text_input_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.preedit_cursor = event.preedit_cursor;
                    public_event.preedit_cursor_end =
                        event.preedit_cursor_end;
                    public_event.delete_before = event.delete_before;
                    public_event.delete_after = event.delete_after;
                    public_event.preedit = event.preedit.empty() ? nullptr : event.preedit.data();
                    public_event.preedit_length = static_cast<std::uint32_t>(event.preedit.size());
                    public_event.commit = event.commit.empty() ? nullptr : event.commit.data();
                    public_event.commit_length = static_cast<std::uint32_t>(event.commit.size());
                    public_event.action = event.action;
                    public_event.action_serial = event.action_serial;
                    std::vector<libliui_core_text_input_preedit_hint> hints;
                    if (!event.preedit_hints.empty()) {
                        hints.reserve(event.preedit_hints.size());
                        for (const auto &hint : event.preedit_hints) {
                            libliui_core_text_input_preedit_hint public_hint{};
                            public_hint.struct_size = sizeof(public_hint);
                            public_hint.start = hint.start;
                            public_hint.end = hint.end;
                            public_hint.style = hint.style;
                            hints.push_back(public_hint);
                        }
                        public_event.preedit_hints = hints.data();
                        public_event.preedit_hint_count =
                            static_cast<std::uint32_t>(hints.size());
                    }
                    try {
                        window->callbacks.text_input(
                            window, &public_event, window->callbacks.text_input_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .text_input_language =
            [app, id](std::string_view language) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.text_input_language != nullptr) {
                    const char *text = language.empty() ? nullptr : language.data();
                    const auto length =
                        static_cast<std::uint32_t>(language.size());
                    try {
                        window->callbacks.text_input_language(
                            window, text, length,
                            window->callbacks.text_input_language_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .touch =
            [app, id](const libliui::wl::TouchEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.touch != nullptr) {
                    libliui_core_touch_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.type = public_touch_type(event.type);
                    public_event.id = event.id;
                    const float margin = window->native != nullptr
                                             ? static_cast<float>(window->native->margin())
                                             : 0.0f;
                    public_event.x = event.x - margin;
                    public_event.y = event.y - margin;
                    public_event.serial = event.serial;
                    public_event.time = event.time;
                    try {
                        window->callbacks.touch(window, &public_event,
                                                window->callbacks.touch_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .tablet =
            [app, id](const libliui::wl::TabletEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.tablet != nullptr) {
                    libliui_core_tablet_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.type = public_tablet_type(event.type);
                    public_event.tool = event.tool;
                    public_event.tool_type = event.tool_type;
                    public_event.serial = event.serial;
                    public_event.time = event.time;
                    const float margin = window->native != nullptr
                                             ? static_cast<float>(window->native->margin())
                                             : 0.0f;
                    public_event.x = event.x - margin;
                    public_event.y = event.y - margin;
                    public_event.pressure = event.pressure;
                    public_event.distance = event.distance;
                    public_event.tilt_x = event.tilt_x;
                    public_event.tilt_y = event.tilt_y;
                    public_event.rotation = event.rotation;
                    public_event.slider = event.slider;
                    public_event.wheel_degrees = event.wheel_degrees;
                    public_event.wheel_clicks = event.wheel_clicks;
                    public_event.button = event.button;
                    public_event.pressed = event.pressed;
                    try {
                        window->callbacks.tablet(window, &public_event,
                                                 window->callbacks.tablet_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .tablet_pad =
            [app, id](const libliui::wl::TabletPadEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.tablet_pad != nullptr) {
                    libliui_core_tablet_pad_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.type = public_tablet_pad_type(event.type);
                    public_event.pad = event.pad;
                    public_event.group = event.group;
                    public_event.control = event.control;
                    public_event.time = event.time;
                    public_event.serial = event.serial;
                    public_event.button = event.button;
                    public_event.pressed = event.pressed;
                    public_event.mode = event.mode;
                    public_event.source = event.source;
                    public_event.value = event.value;
                    public_event.value120 = event.value120;
                    public_event.stop = event.stop;
                    try {
                        window->callbacks.tablet_pad(
                            window, &public_event,
                            window->callbacks.tablet_pad_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .drag =
            [app, id](const libliui::wl::DragEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.drag != nullptr) {
                    libliui_core_drag_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.type = public_drag_type(event.type);
                    const float margin = window->native != nullptr
                                             ? static_cast<float>(window->native->margin())
                                             : 0.0f;
                    public_event.x = event.x - margin;
                    public_event.y = event.y - margin;
                    public_event.serial = event.serial;
                    public_event.mime =
                        event.mime.empty() ? nullptr : event.mime.data();
                    public_event.mime_length =
                        static_cast<std::uint32_t>(event.mime.size());
                    public_event.text =
                        event.text.empty() ? nullptr : event.text.data();
                    public_event.text_length =
                        static_cast<std::uint32_t>(event.text.size());
                    try {
                        window->callbacks.drag(window, &public_event,
                                               window->callbacks.drag_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .drag_source =
            [app, id](const libliui::wl::DragSourceEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.drag_source != nullptr) {
                    libliui_core_drag_source_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.type = public_drag_source_type(event.type);
                    try {
                        window->callbacks.drag_source(
                            window, &public_event,
                            window->callbacks.drag_source_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .pointer_constraint =
            [app, id](const libliui::wl::PointerConstraintEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.pointer_constraint != nullptr) {
                    libliui_core_pointer_constraint_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.type =
                        public_pointer_constraint_type(event.type);
                    try {
                        window->callbacks.pointer_constraint(
                            window, &public_event,
                            window->callbacks.pointer_constraint_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
                schedule_after_input(app, id);
            },
        .color =
            [app, id](const libliui::wl::Window::ColorEvent &event) {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (event.applied) {
                    schedule_window_render(app, id);
                }
                if (window->callbacks.color != nullptr) {
                    libliui_core_color_event public_event{};
                    public_event.struct_size = sizeof(public_event);
                    public_event.mode = static_cast<std::uint32_t>(event.mode);
                    public_event.type =
                        event.applied
                            ? LIBLIUI_CORE_COLOR_EVENT_APPLIED
                            : LIBLIUI_CORE_COLOR_EVENT_FAILED;
                    public_event.cause = event.cause;
                    try {
                        window->callbacks.color(
                            window, &public_event,
                            window->callbacks.color_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                }
            },
        .accepts_drop = accepts_drop,
    };
}

void schedule_window_render(libliui_core_application *app, std::uint64_t id) noexcept {
    if (app == nullptr || app->loop == nullptr) {
        return;
    }
    libliui_core_window *window = find_window(app, id);
    if (window == nullptr) {
        return;
    }
    window->dirty = true;
    if (!window->ready || window->native == nullptr || window->render_scheduled) {
        return;
    }
    if (window->native->frame_pending()) {
        return;
    }

    window->render_scheduled = true;
    try {
        app->loop->defer([app, id] {
            libliui_core_window *scheduled = find_window(app, id);
            if (scheduled == nullptr) {
                return;
            }
            scheduled->render_scheduled = false;
            if (!scheduled->dirty || !scheduled->ready || scheduled->native == nullptr) {
                return;
            }
            if (scheduled->native->frame_pending()) {
                return;
            }
            render_window(app, scheduled);
        });
    } catch (...) {
        window->render_scheduled = false;
        app->faulted.store(true, std::memory_order_release);
    }
}

void render_window(libliui_core_application *app, libliui_core_window *window) noexcept {
    if (app == nullptr || app->wayland == nullptr || window == nullptr ||
        window->native == nullptr || window->target == nullptr) {
        return;
    }

    WaylandState &state = *app->wayland;
    if (app->pending_fonts) {
        const auto fonts = std::move(*app->pending_fonts);
        app->pending_fonts.reset();
        if (!state.reconfigure_fonts(fonts)) {
            app->faulted.store(true, std::memory_order_release);
            app->loop->quit();
            return;
        }
    }
    window->dirty = false;

    try {
        const std::uint32_t bw = window->native->buffer_width();
        const std::uint32_t bh = window->native->buffer_height();
        if (bw == 0 || bh == 0) {
            window->dirty = true;
            return;
        }

        state.renderer.set_output_color_space(
            *window->target,
            output_color_space_for(window->native->color_mode()));
        state.renderer.resize(*window->target, bw, bh);
        state.path_masks.begin_frame();
        state.atlas.begin_frame();
        state.shaper.begin_frame(libliui::text::Shaper::Surface::window);

        libliui::ui::Painter painter{state.atlas, state.shaper, state.fonts};
        painter.begin(static_cast<float>(window->native->scale()),
                      static_cast<float>(window->native->margin()),
                      static_cast<float>(window->native->margin()));

        libliui_core_canvas canvas{
            .painter = &painter,
            .renderer = &state.renderer,
            .path_masks = &state.path_masks,
            .width = static_cast<float>(window->native->width()),
            .height = static_cast<float>(window->native->height()),
            .scale = static_cast<float>(window->native->scale()),
            .active = true,
        };

        if (window->callbacks.frame != nullptr) {
            try {
                window->callbacks.frame(window, &canvas, window->callbacks.frame_userdata);
            } catch (const libliui::gfx::DeviceLostError &) {
                canvas.active = false;
                throw;
            } catch (const std::exception &error) {
                canvas.active = false;
                app->faulted.store(true, std::memory_order_release);
                app->loop->quit();
                libliui::log::error("window frame callback failed: {}", error.what());
                return;
            } catch (...) {
                canvas.active = false;
                app->faulted.store(true, std::memory_order_release);
                app->loop->quit();
                return;
            }
        }
        canvas.active = false;

        if (window->capture != nullptr) {
            libliui_core_window_capture_fn callback =
                std::exchange(window->capture, nullptr);
            void *userdata =
                std::exchange(window->capture_userdata, nullptr);
            const bool async = std::exchange(window->capture_async, false);
            auto capture_callback =
                [callback, userdata](uint8_t *pixels, uint32_t width,
                                     uint32_t height) {
                    try {
                        callback(userdata, pixels, width, height);
                    } catch (...) {
                        // C callbacks must not propagate across the ABI.
                    }
                };
            if (async) {
                state.renderer.capture_next_async(
                    *window->target, std::move(capture_callback));
            } else {
                state.renderer.capture_next(
                    *window->target, std::move(capture_callback));
            }
        }

        // Opaque black by default; transparent windows keep alpha 0 where
        // nothing is drawn (shadow margins, rounded corners).
        const std::array<float, 4> clear = window->transparent
                                               ? std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f}
                                               : std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f};
        state.renderer.draw(*window->target, painter.prims(), clear, [window] {
            window->native->prepare_present();
        });
        if (state.renderer.capture_pending()) {
            window->dirty = true;
        }
        window->device_lost_retries = 0;

        if (window->dirty) {
            schedule_window_render(app, window->id);
        }
    } catch (const libliui::gfx::DeviceLostError &error) {
        libliui::log::error("window render device lost: {}", error.what());
        if (window->device_lost_retries >= 3) {
            app->faulted.store(true, std::memory_order_release);
            app->loop->quit();
            return;
        }
        ++window->device_lost_retries;
        window->native->cancel_frame();
        if (!state.recover_gpu()) {
            app->faulted.store(true, std::memory_order_release);
            app->loop->quit();
            return;
        }
        window->dirty = true;
        schedule_window_render(app, window->id);
    } catch (const std::bad_alloc &) {
        app->faulted.store(true, std::memory_order_release);
        app->loop->quit();
    } catch (const std::exception &error) {
        libliui::log::error("window render failed: {}", error.what());
        app->faulted.store(true, std::memory_order_release);
        app->loop->quit();
    } catch (...) {
        app->faulted.store(true, std::memory_order_release);
        app->loop->quit();
    }
}

} // namespace

void refresh_background_blur_windows(libliui_core_application *app) noexcept {
    if (app == nullptr) {
        return;
    }
    for (const auto &[id, window] : app->windows) {
        if (window != nullptr && window->ready && window->native != nullptr &&
            window->background_blur && window->transparent) {
            schedule_window_render(app, id);
        }
    }
}

libliui_core_window::~libliui_core_window() {
    if (target != nullptr && app != nullptr && app->wayland != nullptr) {
        app->wayland->renderer.destroy_target(target);
        target = nullptr;
    }
}

extern "C" libliui_result
libliui_core_window_create(libliui_core_application *application,
                           const libliui_core_window_desc *desc,
                           const libliui_core_window_callbacks *callbacks,
                           libliui_core_window **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    if (application == nullptr || desc == nullptr || desc->struct_size < sizeof(*desc)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (application->wayland == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (application->owner != std::this_thread::get_id() ||
        application->finished.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (desc->width == 0 || desc->height == 0 ||
        desc->width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        desc->height > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->title == nullptr && desc->title_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (callbacks != nullptr && callbacks->struct_size < window_callbacks_base_size) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    try {
        auto window = std::make_unique<libliui_core_window>();
        window->app = application;
        window->id = application->next_window_id++;
        copy_window_callbacks(window->callbacks, callbacks);

        libliui_core_window *raw = window.get();
        const std::uint64_t id = window->id;
        application->windows.emplace(id, std::move(window));

        try {
            raw->native = std::make_unique<libliui::wl::Window>(
                application->wayland->display,
                window_callbacks(application, id),
                static_cast<int>(desc->width),
                static_cast<int>(desc->height));

            if (desc->title != nullptr && desc->title_length != 0) {
                raw->native->set_title(std::string(desc->title, desc->title_length));
            }

            raw->target = application->wayland->renderer.create_target(
                application->wayland->display.display, raw->native->surface());
            raw->ready = true;
            schedule_window_render(application, id);
        } catch (...) {
            application->windows.erase(id);
            throw;
        }

        *out = raw;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_create failed: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_core_window_popup_desc_init(
    libliui_core_window_popup_desc *desc) {
    if (desc == nullptr) return;
    *desc = {};
    desc->struct_size = sizeof(*desc);
    desc->anchor_width = 1;
    desc->anchor_height = 1;
    desc->adjustment = LIBLIUI_CORE_WINDOW_POPUP_ADJUST_SLIDE_X |
                       LIBLIUI_CORE_WINDOW_POPUP_ADJUST_SLIDE_Y |
                       LIBLIUI_CORE_WINDOW_POPUP_ADJUST_FLIP_X |
                       LIBLIUI_CORE_WINDOW_POPUP_ADJUST_FLIP_Y |
                       LIBLIUI_CORE_WINDOW_POPUP_ADJUST_RESIZE_X |
                       LIBLIUI_CORE_WINDOW_POPUP_ADJUST_RESIZE_Y;
}

extern "C" libliui_result libliui_core_window_create_popup(
    libliui_core_window *parent, const libliui_core_window_popup_desc *popup,
    const libliui_core_window_desc *desc,
    const libliui_core_window_callbacks *callbacks,
    libliui_core_window **out) {
    if (out == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    *out = nullptr;
    if (parent == nullptr || popup == nullptr || desc == nullptr ||
        popup->struct_size < sizeof(*popup) ||
        desc->struct_size < sizeof(*desc) ||
        popup->anchor_width <= 0 || popup->anchor_height <= 0 ||
        (popup->adjustment & ~0x3fu) != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *application = parent->app;
    if (application == nullptr || parent->native == nullptr ||
        find_window(application, parent->id) != parent) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (application->wayland == nullptr) return LIBLIUI_RESULT_UNSUPPORTED;
    if (application->owner != std::this_thread::get_id() ||
        application->finished.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (desc->width == 0 || desc->height == 0 ||
        desc->width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        desc->height > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        (desc->title == nullptr && desc->title_length != 0) ||
        (callbacks != nullptr &&
         callbacks->struct_size < window_callbacks_base_size)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        auto window = std::make_unique<libliui_core_window>();
        window->app = application;
        window->id = application->next_window_id++;
        window->popup_parent = parent;
        copy_window_callbacks(window->callbacks, callbacks);
        libliui_core_window *raw = window.get();
        const std::uint64_t id = window->id;
        application->windows.emplace(id, std::move(window));
        try {
            const libliui::wl::Window::PopupDesc converted{
                popup->anchor_x, popup->anchor_y,
                popup->anchor_width, popup->anchor_height,
                popup->offset_x, popup->offset_y, popup->adjustment};
            raw->native = std::make_unique<libliui::wl::Window>(
                application->wayland->display, window_callbacks(application, id),
                static_cast<int>(desc->width), static_cast<int>(desc->height),
                *parent->native, converted);
            raw->target = application->wayland->renderer.create_target(
                application->wayland->display.display, raw->native->surface());
            raw->ready = true;
            schedule_window_render(application, id);
        } catch (...) {
            application->windows.erase(id);
            throw;
        }
        *out = raw;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_create_popup failed: {}",
                            error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result libliui_core_window_popup_position(
    libliui_core_window *window, int32_t *out_x, int32_t *out_y) {
    if (window == nullptr || out_x == nullptr || out_y == nullptr ||
        window->native == nullptr || window->app == nullptr ||
        find_window(window->app, window->id) != window) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!window->native->is_popup()) return LIBLIUI_RESULT_INVALID_STATE;
    const auto [x, y] = window->native->popup_position();
    *out_x = x;
    *out_y = y;
    return LIBLIUI_RESULT_OK;
}

namespace {
bool valid_layer_text(const char *data, std::uint32_t length) noexcept {
    if (data == nullptr) return length == 0;
    if (length > 256) return false;
    return length == 0 || std::memchr(data, '\0', length) == nullptr;
}
} // namespace

extern "C" void libliui_core_layer_window_desc_init(
    libliui_core_layer_window_desc *desc) {
    if (desc == nullptr) return;
    *desc = {};
    desc->struct_size = sizeof(*desc);
    desc->layer = LIBLIUI_CORE_LAYER_ROLE_TOP;
    desc->keyboard_interactivity = LIBLIUI_CORE_LAYER_KEYBOARD_NONE;
}

extern "C" libliui_result libliui_core_window_create_layer(
    libliui_core_application *application,
    const libliui_core_layer_window_desc *layer_desc,
    const libliui_core_window_desc *desc,
    const libliui_core_window_callbacks *callbacks,
    libliui_core_window **out) {
    if (out == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    *out = nullptr;
    if (application == nullptr || layer_desc == nullptr || desc == nullptr ||
        layer_desc->struct_size < sizeof(*layer_desc) ||
        desc->struct_size < sizeof(*desc)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (application->wayland == nullptr ||
        application->wayland->display.layer_shell == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (application->owner != std::this_thread::get_id() ||
        application->finished.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (desc->width == 0 || desc->height == 0 ||
        desc->width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        desc->height > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (layer_desc->layer > LIBLIUI_CORE_LAYER_ROLE_OVERLAY ||
        (layer_desc->anchors & ~(LIBLIUI_CORE_LAYER_ANCHOR_TOP |
                                 LIBLIUI_CORE_LAYER_ANCHOR_BOTTOM |
                                 LIBLIUI_CORE_LAYER_ANCHOR_LEFT |
                                 LIBLIUI_CORE_LAYER_ANCHOR_RIGHT)) != 0 ||
        layer_desc->keyboard_interactivity >
            LIBLIUI_CORE_LAYER_KEYBOARD_ON_DEMAND ||
        !valid_layer_text(layer_desc->name_space, layer_desc->name_space_length) ||
        !valid_layer_text(layer_desc->output_name, layer_desc->output_name_length) ||
        (callbacks != nullptr &&
         callbacks->struct_size < window_callbacks_base_size)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (layer_desc->keyboard_interactivity ==
            LIBLIUI_CORE_LAYER_KEYBOARD_ON_DEMAND &&
        wl_proxy_get_version(reinterpret_cast<wl_proxy *>(
            application->wayland->display.layer_shell)) < 4) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (layer_desc->output_name != nullptr &&
        layer_desc->output_name_length != 0 &&
        application->wayland->display.find_output(std::string_view(
            layer_desc->output_name, layer_desc->output_name_length)) == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    try {
        auto window = std::make_unique<libliui_core_window>();
        window->app = application;
        window->id = application->next_window_id++;
        copy_window_callbacks(window->callbacks, callbacks);
        libliui_core_window *raw = window.get();
        const std::uint64_t id = window->id;
        application->windows.emplace(id, std::move(window));
        try {
            libliui::wl::Window::LayerDesc converted;
            converted.layer = layer_desc->layer;
            converted.anchors = layer_desc->anchors;
            converted.margin_top = layer_desc->margin_top;
            converted.margin_right = layer_desc->margin_right;
            converted.margin_bottom = layer_desc->margin_bottom;
            converted.margin_left = layer_desc->margin_left;
            converted.exclusive_zone = layer_desc->exclusive_zone;
            converted.keyboard_interactivity = layer_desc->keyboard_interactivity;
            if (layer_desc->name_space != nullptr &&
                layer_desc->name_space_length != 0) {
                converted.name_space.assign(
                    layer_desc->name_space, layer_desc->name_space_length);
            }
            if (layer_desc->output_name != nullptr &&
                layer_desc->output_name_length != 0) {
                converted.output_name.assign(
                    layer_desc->output_name, layer_desc->output_name_length);
            }
            raw->native = std::make_unique<libliui::wl::Window>(
                application->wayland->display, window_callbacks(application, id),
                static_cast<int>(desc->width), static_cast<int>(desc->height),
                converted);
            raw->target = application->wayland->renderer.create_target(
                application->wayland->display.display, raw->native->surface());
            raw->ready = true;
            schedule_window_render(application, id);
        } catch (...) {
            application->windows.erase(id);
            throw;
        }
        *out = raw;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::invalid_argument &error) {
        libliui::log::error("libliui_core_window_create_layer: {}", error.what());
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_create_layer failed: {}",
                            error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_core_window_destroy(libliui_core_window *window) {
    if (window == nullptr) {
        return;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr) {
        return;
    }
    std::vector<libliui_core_window *> children;
    for (const auto &[id, candidate] : app->windows) {
        if (candidate->popup_parent == window) children.push_back(candidate.get());
    }
    for (libliui_core_window *child : children) {
        libliui_core_window_destroy(child);
    }
    const auto it = app->windows.find(window->id);
    if (it != app->windows.end() && it->second.get() == window) {
        app->windows.erase(it);
    }
}

extern "C" libliui_result
libliui_core_window_capture_next(libliui_core_window *window,
                                 libliui_core_window_capture_fn callback,
                                 void *userdata) {
    if (window == nullptr || window->app == nullptr || callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready ||
        window->capture != nullptr ||
        (app->wayland != nullptr &&
         app->wayland->renderer.capture_pending())) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    window->capture = callback;
    window->capture_userdata = userdata;
    window->capture_async = false;
    schedule_window_render(app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_capture_next_async(libliui_core_window *window,
                                       libliui_core_window_capture_fn callback,
                                       void *userdata) {
    if (window == nullptr || window->app == nullptr || callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready ||
        window->capture != nullptr ||
        (app->wayland != nullptr &&
         app->wayland->renderer.capture_pending())) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    window->capture = callback;
    window->capture_userdata = userdata;
    window->capture_async = true;
    schedule_window_render(app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_inject_pointer(
    libliui_core_window *window, const libliui_core_pointer_event *event) {
    if (window == nullptr || event == nullptr ||
        event->struct_size < sizeof(*event) ||
        event->type > LIBLIUI_CORE_POINTER_RELATIVE_MOVE ||
        event->button > LIBLIUI_CORE_POINTER_BUTTON_OTHER ||
        event->click_count > 4 ||
        !std::isfinite(event->x) || !std::isfinite(event->y) ||
        !std::isfinite(event->scroll_x) ||
        !std::isfinite(event->scroll_y) ||
        !std::isfinite(event->relative_x) ||
        !std::isfinite(event->relative_y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui_core_pointer_event public_event = *event;
    public_event.struct_size = sizeof(public_event);
    if (window->callbacks.pointer != nullptr) {
        try {
            window->callbacks.pointer(window, &public_event,
                                      window->callbacks.pointer_userdata);
        } catch (...) {
            // C callbacks must not propagate exceptions across the ABI.
        }
    }
    schedule_after_input(window->app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_inject_key(libliui_core_window *window,
                               const libliui_core_key_event *event) {
    if (window == nullptr || event == nullptr ||
        event->struct_size < sizeof(*event) ||
        (event->text_length != 0 && event->text == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui_core_key_event public_event = *event;
    public_event.struct_size = sizeof(public_event);
    if (window->callbacks.key != nullptr) {
        try {
            window->callbacks.key(window, &public_event,
                                  window->callbacks.key_userdata);
        } catch (...) {
            // C callbacks must not propagate exceptions across the ABI.
        }
    }
    schedule_after_input(window->app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_inject_focus(libliui_core_window *window, bool focused) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->callbacks.focus != nullptr) {
        try {
            window->callbacks.focus(
                window, focused, window->callbacks.focus_userdata);
        } catch (...) {
            // C callbacks must not propagate exceptions across the ABI.
        }
    }
    schedule_after_input(window->app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_inject_text_input(
    libliui_core_window *window,
    const libliui_core_text_input_event *event) {
    if (window == nullptr || event == nullptr ||
        event->struct_size < text_input_event_base_size ||
        (event->preedit_length != 0 && event->preedit == nullptr) ||
        (event->commit_length != 0 && event->commit == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui_core_text_input_event public_event{};
    public_event.struct_size = sizeof(public_event);
    public_event.preedit_cursor = event->preedit_cursor;
    public_event.preedit_cursor_end = event->preedit_cursor;
    public_event.delete_before = event->delete_before;
    public_event.delete_after = event->delete_after;
    public_event.preedit = event->preedit;
    public_event.preedit_length = event->preedit_length;
    public_event.commit = event->commit;
    public_event.commit_length = event->commit_length;
    if (event->struct_size >=
        offsetof(libliui_core_text_input_event, preedit_cursor_end) +
            sizeof(event->preedit_cursor_end)) {
        public_event.preedit_cursor_end = event->preedit_cursor_end;
    }
    if (event->struct_size >=
        offsetof(libliui_core_text_input_event, action) +
            sizeof(event->action)) {
        public_event.action = event->action;
    }
    if (event->struct_size >=
        offsetof(libliui_core_text_input_event, action_serial) +
            sizeof(event->action_serial)) {
        public_event.action_serial = event->action_serial;
    }
    const bool has_hints =
        event->struct_size >=
        offsetof(libliui_core_text_input_event, preedit_hints) +
            sizeof(event->preedit_hints);
    const bool has_hint_count =
        event->struct_size >=
        offsetof(libliui_core_text_input_event, preedit_hint_count) +
            sizeof(event->preedit_hint_count);
    if (has_hints) {
        public_event.preedit_hints = event->preedit_hints;
    }
    if (has_hint_count) {
        public_event.preedit_hint_count = event->preedit_hint_count;
    }
    if (public_event.preedit_hint_count != 0 &&
        public_event.preedit_hints == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (public_event.preedit_hint_count != 0) {
        for (std::uint32_t index = 0;
             index < public_event.preedit_hint_count; ++index) {
            const libliui_core_text_input_preedit_hint &hint =
                public_event.preedit_hints[index];
            if (hint.struct_size < sizeof(hint) ||
                hint.start > hint.end) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
    }
    if (window->callbacks.text_input != nullptr) {
        try {
            window->callbacks.text_input(
                window, &public_event,
                window->callbacks.text_input_userdata);
        } catch (...) {
            // C callbacks must not propagate exceptions across the ABI.
        }
    }
    schedule_after_input(window->app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_inject_text_input_language(
    libliui_core_window *window, const char *language,
    uint32_t language_length) {
    if (window == nullptr ||
        (language_length != 0 && language == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->callbacks.text_input_language != nullptr) {
        try {
            window->callbacks.text_input_language(
                window, language, language_length,
                window->callbacks.text_input_language_userdata);
        } catch (...) {
            // C callbacks must not propagate exceptions across the ABI.
        }
    }
    schedule_after_input(window->app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_inject_touch(
    libliui_core_window *window,
    const libliui_core_touch_event *event) {
    if (window == nullptr || event == nullptr ||
        event->struct_size < sizeof(*event) ||
        event->type > LIBLIUI_CORE_TOUCH_CANCEL ||
        !std::isfinite(event->x) || !std::isfinite(event->y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui_core_touch_event public_event = *event;
    public_event.struct_size = sizeof(public_event);
    if (window->callbacks.touch != nullptr) {
        try {
            window->callbacks.touch(window, &public_event,
                                    window->callbacks.touch_userdata);
        } catch (...) {
            // C callbacks must not propagate exceptions across the ABI.
        }
    }
    schedule_after_input(window->app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_window_request_frame(libliui_core_window *window) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    schedule_window_render(app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_title(libliui_core_window *window,
                               const char *utf8,
                               std::uint32_t utf8_length) {
    if (window == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
        window->native->set_title(utf8 == nullptr ? std::string{} : std::string(utf8, utf8_length));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_set_title: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_set_app_id(libliui_core_window *window,
                               const char *utf8,
                               std::uint32_t utf8_length) {
    if (window == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
        window->native->set_app_id(utf8 == nullptr ? std::string{} : std::string(utf8, utf8_length));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_set_app_id: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_set_icon_name(libliui_core_window *window,
                                  const char *utf8,
                                  std::uint32_t utf8_length) {
    if (window == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        if (!window->native->set_icon_name(
                utf8 == nullptr ? std::string{} : std::string(utf8, utf8_length))) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_set_icon_name: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_set_icon_pixels(libliui_core_window *window,
                                    std::uint32_t width,
                                    std::uint32_t height,
                                    const std::uint32_t *argb_pixels,
                                    std::uint32_t pixel_count) {
    if (window == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (argb_pixels == nullptr || width == 0 || width != height || width > 4096 ||
        static_cast<std::uint64_t>(pixel_count) !=
            static_cast<std::uint64_t>(width) * height) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!window->native->icon_pixels_supported()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

    try {
        if (!window->native->set_icon_pixels(width, height, argb_pixels)) {
            libliui::log::error("libliui_core_window_set_icon_pixels: could not create icon buffer");
            return LIBLIUI_RESULT_PLATFORM;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_set_icon_pixels: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_request_activation(libliui_core_window *window,
                                       const char *token,
                                       std::uint32_t token_length) {
    if (window == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (token == nullptr && token_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!window->native->activation_supported()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

    try {
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
        window->native->activate(token == nullptr ? std::string{} : std::string(token, token_length));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_request_activation: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_get_state(libliui_core_window *window, libliui_core_window_state *out) {
    if (window == nullptr || out == nullptr || out->struct_size < sizeof(*out)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    fill_window_state(*window, *out);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_min_size(libliui_core_window *window, std::uint32_t width, std::uint32_t height) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        height > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    window->native->set_min_size(static_cast<int>(width), static_cast<int>(height));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_size(libliui_core_window *window, std::uint32_t width, std::uint32_t height) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (width == 0 || height == 0 ||
        width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        height > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    window->native->set_size(static_cast<int>(width), static_cast<int>(height));
    window->dirty = true;
    schedule_window_render(app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_window_minimize(libliui_core_window *window) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    window->native->minimize();
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_window_toggle_maximize(libliui_core_window *window) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    window->native->toggle_maximize();
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_window_move(libliui_core_window *window) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    window->native->move();
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_resize(libliui_core_window *window, std::uint32_t edges) {
    if (window == nullptr || edges == 0 ||
        (edges & ~static_cast<std::uint32_t>(
                      LIBLIUI_CORE_WINDOW_RESIZE_EDGE_TOP |
                      LIBLIUI_CORE_WINDOW_RESIZE_EDGE_BOTTOM |
                      LIBLIUI_CORE_WINDOW_RESIZE_EDGE_LEFT |
                      LIBLIUI_CORE_WINDOW_RESIZE_EDGE_RIGHT)) != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    window->native->resize(edges);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_show_menu(libliui_core_window *window, int32_t x, int32_t y) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    // Content coordinates in, surface coordinates for the compositor.
    const int margin = window->native->margin();
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    window->native->show_menu(static_cast<int>(x) + margin,
                              static_cast<int>(y) + margin);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_transparent(libliui_core_window *window, bool transparent) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->transparent != transparent) {
        window->transparent = transparent;
        window->native->set_background_blur(window->background_blur &&
                                            window->transparent);
        window->dirty = true;
        schedule_window_render(app, window->id);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_background_blur(libliui_core_window *window,
                                        bool enabled) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr ||
        !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->background_blur != enabled) {
        window->background_blur = enabled;
        window->native->set_background_blur(window->background_blur &&
                                            window->transparent);
        window->dirty = true;
        schedule_window_render(app, window->id);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_background_blur_radius(libliui_core_window *window,
                                               float radius) {
    if (window == nullptr || !std::isfinite(radius) || radius < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr ||
        !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const float clamped = std::min(radius, 4096.0f);
    if (window->background_blur_radius != clamped) {
        window->background_blur_radius = clamped;
        window->native->set_background_blur_radius(clamped);
        window->dirty = true;
        schedule_window_render(app, window->id);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" bool libliui_core_window_background_blur_active(
    libliui_core_window *window) {
    if (window == nullptr || window->app == nullptr ||
        window->app->owner != std::this_thread::get_id() ||
        window->native == nullptr) {
        return false;
    }
    return window->native->background_blur_active();
}

extern "C" libliui_result
libliui_core_window_set_fullscreen(libliui_core_window *window, bool fullscreen) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    window->native->set_fullscreen(fullscreen);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_decoration_mode(libliui_core_window *window,
                                        libliui_core_decoration_mode mode) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (mode != LIBLIUI_CORE_DECORATION_CLIENT_SIDE &&
        mode != LIBLIUI_CORE_DECORATION_SERVER_SIDE) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return window->native->set_decoration_mode(mode == LIBLIUI_CORE_DECORATION_CLIENT_SIDE)
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_UNSUPPORTED;
}

extern "C" libliui_result
libliui_core_window_set_shadow(libliui_core_window *window,
                               std::uint32_t margin,
                               std::uint32_t resize_border) {
    if (window == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (margin > 256 || resize_border > margin) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || window->native == nullptr || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native->is_layer()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    window->native->set_shadow(static_cast<int>(margin), static_cast<int>(resize_border));
    window->dirty = true;
    schedule_window_render(app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_text_input(libliui_core_window *window,
                                   const libliui_core_text_input_state *state) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (state != nullptr && state->struct_size < text_input_state_base_size) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (state != nullptr && state->surrounding == nullptr && state->surrounding_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready || app->wayland == nullptr ||
        app->wayland->display.input == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        libliui::wl::TextInputState internal_state;
        if (state != nullptr) {
            internal_state.enabled = state->enabled;
            const int margin = window->native != nullptr ? window->native->margin() : 0;
            internal_state.x = state->x + margin;
            internal_state.y = state->y + margin;
            internal_state.w = state->w;
            internal_state.h = state->h;
            if (state->surrounding_length != 0) {
                internal_state.surrounding.assign(state->surrounding, state->surrounding_length);
            }
            internal_state.cursor = state->cursor;
            internal_state.anchor = state->anchor;
            if (state->struct_size >=
                offsetof(libliui_core_text_input_state, content_hint) +
                    sizeof(state->content_hint)) {
                internal_state.content_hint = state->content_hint;
            }
            if (state->struct_size >=
                offsetof(libliui_core_text_input_state, content_purpose) +
                    sizeof(state->content_purpose)) {
                internal_state.content_purpose = state->content_purpose;
            }
            if (state->struct_size >=
                offsetof(libliui_core_text_input_state, change_cause) +
                    sizeof(state->change_cause)) {
                internal_state.change_cause = state->change_cause;
            }
            if (state->struct_size >=
                offsetof(libliui_core_text_input_state,
                         available_actions) +
                    sizeof(state->available_actions)) {
                internal_state.available_actions =
                    state->available_actions;
            }
            if (state->struct_size >=
                offsetof(libliui_core_text_input_state, field_id) +
                    sizeof(state->field_id)) {
                internal_state.field_id = state->field_id;
            }
        }
        app->wayland->display.input->set_text_input(
            internal_state, window->native.get());
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_set_input_panel_visible(libliui_core_window *window,
                                            bool visible) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready ||
        app->wayland == nullptr ||
        app->wayland->display.input == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    auto &input = *app->wayland->display.input;
    if (!input.text_input_supports_v2()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (!input.text_input_focused(window->native.get())) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    input.set_input_panel_visible(visible);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_cursor(libliui_core_window *window, libliui_core_cursor cursor) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::optional<libliui::wl::Cursor> internal = internal_cursor(cursor);
    if (!internal) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready || app->wayland == nullptr ||
        app->wayland->display.input == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    libliui::wl::Input &input = *app->wayland->display.input;
    if (window->native != nullptr &&
        input.pointer_focus() == static_cast<const libliui::wl::SurfaceSink *>(window->native.get())) {
        input.set_cursor(*internal);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_pointer_constraint(
    libliui_core_window *window,
    libliui_core_pointer_constraint constraint) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (constraint != LIBLIUI_CORE_POINTER_CONSTRAINT_NONE &&
        constraint != LIBLIUI_CORE_POINTER_CONSTRAINT_CONFINED &&
        constraint != LIBLIUI_CORE_POINTER_CONSTRAINT_LOCKED) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready ||
        app->wayland == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (constraint == LIBLIUI_CORE_POINTER_CONSTRAINT_NONE) {
        window->native->set_pointer_constraint(
            libliui::wl::PointerConstraint::none);
        return LIBLIUI_RESULT_OK;
    }
    if (app->wayland->display.pointer_constraints == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (app->wayland->display.input == nullptr ||
        app->wayland->display.input->pointer() == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const auto internal =
        constraint == LIBLIUI_CORE_POINTER_CONSTRAINT_LOCKED
            ? libliui::wl::PointerConstraint::locked
            : libliui::wl::PointerConstraint::confined;
    return window->native->set_pointer_constraint(internal)
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_PLATFORM;
}

extern "C" libliui_result
libliui_core_window_set_color_mode(libliui_core_window *window,
                                   libliui_core_color_mode mode) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (mode != LIBLIUI_CORE_COLOR_MODE_DEFAULT &&
        mode != LIBLIUI_CORE_COLOR_MODE_SCRGB_LINEAR &&
        mode != LIBLIUI_CORE_COLOR_MODE_BT2100_PQ &&
        mode != LIBLIUI_CORE_COLOR_MODE_DISPLAY_P3) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready ||
        app->wayland == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const auto internal =
        mode == LIBLIUI_CORE_COLOR_MODE_DEFAULT
            ? libliui::wl::Window::ColorMode::default_mode
        : mode == LIBLIUI_CORE_COLOR_MODE_SCRGB_LINEAR
            ? libliui::wl::Window::ColorMode::scrgb_linear
        : mode == LIBLIUI_CORE_COLOR_MODE_BT2100_PQ
            ? libliui::wl::Window::ColorMode::bt2100_pq
            : libliui::wl::Window::ColorMode::display_p3;
    if (internal != libliui::wl::Window::ColorMode::default_mode &&
        !window->native->color_mode_supported(internal)) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return window->native->set_color_mode(internal)
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_PLATFORM;
}

extern "C" libliui_result
libliui_core_window_set_color_description(
    libliui_core_window *window,
    const libliui_core_color_description *description) {
    if (window == nullptr || window->app == nullptr ||
        description == nullptr ||
        description->struct_size < sizeof(*description) ||
        description->primaries == 0 || description->transfer == 0 ||
        (description->flags &
         ~LIBLIUI_CORE_COLOR_DESCRIPTION_FLAG_LUMINANCES) != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if ((description->flags &
         LIBLIUI_CORE_COLOR_DESCRIPTION_FLAG_LUMINANCES) != 0 &&
        static_cast<std::uint64_t>(description->min_luminance_x10000) >
            static_cast<std::uint64_t>(description->max_luminance) * 10000u) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready ||
        app->wayland == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui::wl::Window::ColorDescription internal{};
    internal.primaries = description->primaries;
    internal.transfer = description->transfer;
    internal.has_luminances =
        (description->flags &
         LIBLIUI_CORE_COLOR_DESCRIPTION_FLAG_LUMINANCES) != 0;
    internal.min_luminance_x10000 = description->min_luminance_x10000;
    internal.max_luminance = description->max_luminance;
    internal.reference_luminance = description->reference_luminance;
    if (!window->native->color_description_supported(internal)) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return window->native->set_color_description(internal)
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_PLATFORM;
}

extern "C" libliui_result
libliui_core_window_set_color_icc(libliui_core_window *window,
                                  const void *icc_data,
                                  std::uint32_t icc_length) {
    constexpr std::uint32_t max_icc_length = 32u * 1024u * 1024u;
    if (window == nullptr || window->app == nullptr || icc_data == nullptr ||
        icc_length == 0 || icc_length > max_icc_length) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready ||
        app->wayland == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!window->native->color_icc_supported()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return window->native->set_color_icc(
               static_cast<const std::uint8_t *>(icc_data), icc_length)
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_PLATFORM;
}

extern "C" libliui_result
libliui_core_window_copy_text(libliui_core_window *window,
                              const char *utf8,
                              std::uint32_t utf8_length) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready || app->wayland == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland->display.clipboard == nullptr || app->wayland->display.input == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const std::uint32_t serial = app->wayland->display.input->serial();
    if (serial == 0) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        const std::string text = utf8 != nullptr ? std::string(utf8, utf8_length) : std::string{};
        return app->wayland->display.clipboard->set_text(text, serial)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_PLATFORM;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_copy_text: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_request_paste_text(libliui_core_window *window) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready || app->wayland == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->callbacks.paste == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland->display.clipboard == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

    try {
        const std::uint64_t id = window->id;
        app->wayland->display.clipboard->get_text([app, id](std::string text) {
            deliver_paste(app, id, std::move(text), LIBLIUI_CORE_PASTE_REGULAR);
        });
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_request_paste_text: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_copy_text_primary(libliui_core_window *window,
                                      const char *utf8,
                                      std::uint32_t utf8_length) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready || app->wayland == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland->display.clipboard == nullptr || app->wayland->display.input == nullptr ||
        app->wayland->display.primary_selection == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const std::uint32_t serial = app->wayland->display.input->serial();
    if (serial == 0) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        const std::string text = utf8 != nullptr ? std::string(utf8, utf8_length) : std::string{};
        return app->wayland->display.clipboard->set_primary_text(text, serial)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_PLATFORM;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_copy_text_primary: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_request_paste_text_primary(libliui_core_window *window) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready || app->wayland == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->callbacks.paste == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland->display.clipboard == nullptr ||
        app->wayland->display.primary_selection == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

    try {
        const std::uint64_t id = window->id;
        app->wayland->display.clipboard->get_primary_text([app, id](std::string text) {
            deliver_paste(app, id, std::move(text), LIBLIUI_CORE_PASTE_PRIMARY);
        });
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_request_paste_text_primary: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_start_drag(libliui_core_window *window,
                               const char *mime,
                               std::uint32_t mime_length,
                               const char *data,
                               std::uint32_t data_length) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (mime == nullptr || mime_length == 0 ||
        (data == nullptr && data_length != 0) ||
        std::memchr(mime, '\0', mime_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready ||
        app->wayland == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland->display.clipboard == nullptr ||
        app->wayland->display.data_device_manager == nullptr ||
        app->wayland->display.input == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (app->wayland->display.clipboard->drag_source_active()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native == nullptr ||
        app->wayland->display.input->pointer_focus() != window->native.get()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const std::uint32_t serial =
        app->wayland->display.input->pointer_press_serial();
    if (serial == 0) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        std::string mime_text(mime, mime_length);
        std::string payload =
            data != nullptr ? std::string(data, data_length) : std::string{};
        return app->wayland->display.clipboard->start_drag(
                   window->native.get(), window->native->surface(),
                   std::move(mime_text), std::move(payload), serial)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_PLATFORM;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_start_drag: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
