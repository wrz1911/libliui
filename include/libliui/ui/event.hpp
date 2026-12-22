#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <vector>

#include "libliui/core/input.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/event.h"

namespace libliui::ui {

using EventTarget = libliui_ui_event_target;
using EventHandler = libliui_ui_event_handler_fn;

[[nodiscard]] inline EventTarget make_event_target(
    EventHandler handler, void *userdata) noexcept {
    EventTarget target{};
    target.struct_size = sizeof(target);
    target.handler = handler;
    target.userdata = userdata;
    return target;
}

namespace detail {

inline std::expected<bool, Error> dispatch_native(
    std::span<const EventTarget> targets,
    const libliui_ui_event &event) {
    if (targets.size() >
        std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    bool handled = false;
    const libliui_result result = libliui_ui_event_dispatch(
        targets.empty() ? nullptr : targets.data(),
        static_cast<std::uint32_t>(targets.size()), &event, &handled);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return handled;
}

inline libliui_core_pointer_event to_native(
    const core::PointerEvent &event) noexcept {
    libliui_core_pointer_event native{};
    native.struct_size = sizeof(native);
    native.type = static_cast<std::uint32_t>(event.type);
    native.button = static_cast<std::uint32_t>(event.button);
    native.mods = event.mods;
    native.x = event.x;
    native.y = event.y;
    native.scroll_x = event.scroll_x;
    native.scroll_y = event.scroll_y;
    native.time = event.time;
    native.wheel = event.wheel;
    native.stop = event.stop;
    native.click_count = event.click_count;
    native.double_click = event.double_click;
    native.cancelled = event.cancelled;
    native.relative_x = event.relative_x;
    native.relative_y = event.relative_y;
    return native;
}

inline libliui_core_key_event to_native(
    const core::KeyEvent &event) noexcept {
    libliui_core_key_event native{};
    native.struct_size = sizeof(native);
    native.keysym = event.keysym;
    native.mods = event.mods;
    native.serial = event.serial;
    native.pressed = event.pressed;
    native.repeat = event.repeat;
    native.text = event.text.empty() ? nullptr : event.text.data();
    native.text_length =
        static_cast<std::uint32_t>(event.text.size());
    return native;
}

inline libliui_core_text_input_event to_native(
    const core::TextInputEvent &event) noexcept {
    libliui_core_text_input_event native{};
    native.struct_size = sizeof(native);
    native.preedit_cursor = event.preedit_cursor;
    native.preedit_cursor_end = event.preedit_cursor_end;
    native.delete_before = event.delete_before;
    native.delete_after = event.delete_after;
    native.preedit =
        event.preedit.empty() ? nullptr : event.preedit.data();
    native.preedit_length =
        static_cast<std::uint32_t>(event.preedit.size());
    native.commit =
        event.commit.empty() ? nullptr : event.commit.data();
    native.commit_length =
        static_cast<std::uint32_t>(event.commit.size());
    native.action = event.action;
    native.action_serial = event.action_serial;
    return native;
}

} // namespace detail

[[nodiscard]] inline std::expected<bool, Error> dispatch_event(
    std::span<const EventTarget> targets,
    const libliui_ui_event &event) {
    return detail::dispatch_native(targets, event);
}

[[nodiscard]] inline std::expected<bool, Error> dispatch_event(
    std::span<const EventTarget> targets,
    const core::PointerEvent &event) {
    const libliui_core_pointer_event native =
        detail::to_native(event);
    libliui_ui_event envelope{};
    envelope.struct_size = sizeof(envelope);
    envelope.type = LIBLIUI_UI_EVENT_POINTER;
    envelope.pointer = &native;
    return detail::dispatch_native(targets, envelope);
}

[[nodiscard]] inline std::expected<bool, Error> dispatch_event(
    std::span<const EventTarget> targets,
    const core::KeyEvent &event) {
    const libliui_core_key_event native = detail::to_native(event);
    libliui_ui_event envelope{};
    envelope.struct_size = sizeof(envelope);
    envelope.type = LIBLIUI_UI_EVENT_KEY;
    envelope.key = &native;
    return detail::dispatch_native(targets, envelope);
}

[[nodiscard]] inline std::expected<bool, Error> dispatch_event(
    std::span<const EventTarget> targets,
    const core::TextInputEvent &event) {
    libliui_core_text_input_event native =
        detail::to_native(event);
    std::vector<libliui_core_text_input_preedit_hint> hints;
    hints.reserve(event.preedit_hints.size());
    for (const core::TextInputPreeditHint &hint :
         event.preedit_hints) {
        libliui_core_text_input_preedit_hint public_hint{};
        public_hint.struct_size = sizeof(public_hint);
        public_hint.start = hint.start;
        public_hint.end = hint.end;
        public_hint.style = static_cast<std::uint32_t>(hint.style);
        hints.push_back(public_hint);
    }
    native.preedit_hints = hints.empty() ? nullptr : hints.data();
    native.preedit_hint_count =
        static_cast<std::uint32_t>(hints.size());
    libliui_ui_event envelope{};
    envelope.struct_size = sizeof(envelope);
    envelope.type = LIBLIUI_UI_EVENT_TEXT_INPUT;
    envelope.text_input = &native;
    return detail::dispatch_native(targets, envelope);
}

} // namespace libliui::ui
