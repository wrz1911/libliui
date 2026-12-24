#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/scroll_behavior.h"

namespace libliui::ui {

struct ScrollBehaviorDesc {
    core::Rect viewport{};
    float viewport_size = 100.0f;
    float content_size = 0.0f;
    bool horizontal = false;
    bool inertia_enabled = true;
    float deceleration = 2400.0f;
    bool scrollbar_enabled = false;
    core::Rect scrollbar_track{};
    core::Rect scrollbar_thumb{};
};

struct ScrollBehaviorState {
    float offset = 0.0f;
    float velocity = 0.0f;
    bool focused = false;
    bool dragging = false;
    bool scrollbar_dragging = false;
    bool inertia = false;
    float drag_grab = 0.0f;
    float last_position = 0.0f;
    std::uint32_t last_time_ms = 0;
};

struct ScrollBehaviorResult {
    bool handled = false;
    bool offset_changed = false;
    bool drag_started = false;
    bool drag_ended = false;
    bool inertia_started = false;
    bool inertia_stopped = false;
    bool request_frame = false;
    float offset = 0.0f;
    float velocity = 0.0f;
};

namespace detail {
inline libliui_ui_scroll_behavior_desc to_public_scroll_behavior(
    const ScrollBehaviorDesc &desc) {
    libliui_ui_scroll_behavior_desc output{};
    output.struct_size = sizeof(output);
    output.viewport = libliui_rect{desc.viewport.x, desc.viewport.y,
                                   desc.viewport.width, desc.viewport.height};
    output.viewport_size = desc.viewport_size;
    output.content_size = desc.content_size;
    output.horizontal = desc.horizontal;
    output.inertia_enabled = desc.inertia_enabled;
    output.deceleration = desc.deceleration;
    output.scrollbar_enabled = desc.scrollbar_enabled;
    output.scrollbar_track = libliui_rect{
        desc.scrollbar_track.x, desc.scrollbar_track.y,
        desc.scrollbar_track.width, desc.scrollbar_track.height};
    output.scrollbar_thumb = libliui_rect{
        desc.scrollbar_thumb.x, desc.scrollbar_thumb.y,
        desc.scrollbar_thumb.width, desc.scrollbar_thumb.height};
    return output;
}

inline libliui_ui_scroll_behavior_state to_public_scroll_state(
    const ScrollBehaviorState &state) {
    libliui_ui_scroll_behavior_state output{};
    output.struct_size = sizeof(output);
    output.offset = state.offset;
    output.velocity = state.velocity;
    output.focused = state.focused;
    output.dragging = state.dragging;
    output.scrollbar_dragging = state.scrollbar_dragging;
    output.inertia = state.inertia;
    output.drag_grab = state.drag_grab;
    output.last_position = state.last_position;
    output.last_time_ms = state.last_time_ms;
    return output;
}

inline ScrollBehaviorState from_public_scroll_state(
    const libliui_ui_scroll_behavior_state &state) {
    return ScrollBehaviorState{state.offset, state.velocity, state.focused,
                               state.dragging, state.scrollbar_dragging,
                               state.inertia, state.drag_grab,
                               state.last_position, state.last_time_ms};
}

inline ScrollBehaviorResult from_public_scroll_result(
    const libliui_ui_scroll_behavior_result &result) {
    return ScrollBehaviorResult{result.handled, result.offset_changed,
                                result.drag_started, result.drag_ended,
                                result.inertia_started,
                                result.inertia_stopped, result.request_frame,
                                result.offset, result.velocity};
}

inline std::expected<ScrollBehaviorResult, Error> reduce_scroll_input(
    const ScrollBehaviorDesc &desc, ScrollBehaviorState &state,
    const libliui_ui_event *event, const libliui_core_touch_event *touch) {
    const auto public_desc = to_public_scroll_behavior(desc);
    auto public_state = to_public_scroll_state(state);
    libliui_ui_scroll_behavior_input input{};
    input.struct_size = sizeof(input);
    input.event = event;
    input.touch = touch;
    libliui_ui_scroll_behavior_result public_result{};
    public_result.struct_size = sizeof(public_result);
    const libliui_result result = libliui_ui_scroll_behavior_reduce(
        &public_desc, &input, &public_state, &public_result);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    state = from_public_scroll_state(public_state);
    return from_public_scroll_result(public_result);
}
} // namespace detail

inline std::expected<void, Error> reset_scroll_behavior(
    ScrollBehaviorState &state) {
    libliui_ui_scroll_behavior_state public_state{};
    public_state.struct_size = sizeof(public_state);
    const libliui_result result =
        libliui_ui_scroll_behavior_reset(&public_state);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    state = {};
    return {};
}

inline std::expected<ScrollBehaviorResult, Error> reduce_scroll_behavior(
    const ScrollBehaviorDesc &desc, ScrollBehaviorState &state,
    const libliui_ui_event &event) {
    return detail::reduce_scroll_input(desc, state, &event, nullptr);
}

inline std::expected<ScrollBehaviorResult, Error> reduce_scroll_behavior(
    const ScrollBehaviorDesc &desc, ScrollBehaviorState &state,
    const libliui_core_touch_event &touch) {
    return detail::reduce_scroll_input(desc, state, nullptr, &touch);
}

inline std::expected<ScrollBehaviorResult, Error> advance_scroll_behavior(
    const ScrollBehaviorDesc &desc, ScrollBehaviorState &state,
    float delta_seconds) {
    const auto public_desc = detail::to_public_scroll_behavior(desc);
    auto public_state = detail::to_public_scroll_state(state);
    libliui_ui_scroll_behavior_result public_result{};
    public_result.struct_size = sizeof(public_result);
    const libliui_result result = libliui_ui_scroll_behavior_advance(
        &public_desc, &public_state, delta_seconds, &public_result);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    state = detail::from_public_scroll_state(public_state);
    return detail::from_public_scroll_result(public_result);
}

} // namespace libliui::ui
