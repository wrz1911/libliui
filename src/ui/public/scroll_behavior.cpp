#include "libliui/ui/scroll_behavior.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <xkbcommon/xkbcommon-keysyms.h>

namespace {

bool valid_rect(libliui_rect rect) {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool contains(libliui_rect rect, float x, float y) {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width &&
           y < rect.y + rect.height;
}

bool valid_desc(const libliui_ui_scroll_behavior_desc *desc) {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           valid_rect(desc->viewport) &&
           std::isfinite(desc->viewport_size) && desc->viewport_size > 0.0f &&
           std::isfinite(desc->content_size) && desc->content_size >= 0.0f &&
           std::isfinite(desc->deceleration) && desc->deceleration >= 0.0f &&
           (!desc->scrollbar_enabled ||
            (valid_rect(desc->scrollbar_track) &&
             valid_rect(desc->scrollbar_thumb)));
}

bool valid_state(const libliui_ui_scroll_behavior_state *state) {
    return state != nullptr && state->struct_size >= sizeof(*state) &&
           std::isfinite(state->offset) && std::isfinite(state->velocity) &&
           std::isfinite(state->drag_grab) &&
           std::isfinite(state->last_position);
}

float maximum_offset(const libliui_ui_scroll_behavior_desc &desc) {
    return std::max(0.0f, desc.content_size - desc.viewport_size);
}

float coordinate(const libliui_ui_scroll_behavior_desc &desc, float x,
                 float y) {
    return desc.horizontal ? x : y;
}

float position(const libliui_ui_scroll_behavior_desc &desc,
               libliui_rect rect) {
    return desc.horizontal ? rect.x : rect.y;
}

float length(const libliui_ui_scroll_behavior_desc &desc,
             libliui_rect rect) {
    return desc.horizontal ? rect.width : rect.height;
}

void initialize_result(const libliui_ui_scroll_behavior_state &state,
                       libliui_ui_scroll_behavior_result &result) {
    result.handled = false;
    result.offset_changed = false;
    result.drag_started = false;
    result.drag_ended = false;
    result.inertia_started = false;
    result.inertia_stopped = false;
    result.request_frame = state.inertia;
    result.offset = state.offset;
    result.velocity = state.velocity;
}

void update_offset(const libliui_ui_scroll_behavior_desc &desc,
                   libliui_ui_scroll_behavior_state &state,
                   libliui_ui_scroll_behavior_result &result, float value) {
    const float offset =
        std::clamp(value, 0.0f, maximum_offset(desc));
    result.offset_changed |= offset != state.offset;
    state.offset = offset;
    result.offset = offset;
    result.handled = true;
}

void stop_inertia(libliui_ui_scroll_behavior_state &state,
                  libliui_ui_scroll_behavior_result &result) {
    if (state.inertia) {
        result.inertia_stopped = true;
    }
    state.inertia = false;
    state.velocity = 0.0f;
    result.request_frame = false;
}

void finish_result(libliui_ui_scroll_behavior_state &state,
                   libliui_ui_scroll_behavior_result &result) {
    result.offset = state.offset;
    result.velocity = state.velocity;
    result.request_frame = state.inertia;
}

void scrollbar_drag(const libliui_ui_scroll_behavior_desc &desc,
                    libliui_ui_scroll_behavior_state &state,
                    libliui_ui_scroll_behavior_result &result,
                    float pointer_position) {
    const float track_position = position(desc, desc.scrollbar_track);
    const float travel = std::max(
        0.0f, length(desc, desc.scrollbar_track) -
                  length(desc, desc.scrollbar_thumb));
    const float thumb = std::clamp(
        pointer_position - track_position - state.drag_grab, 0.0f, travel);
    const float offset = travel > 0.0f
                             ? thumb / travel * maximum_offset(desc)
                             : 0.0f;
    update_offset(desc, state, result, offset);
    state.velocity = 0.0f;
}

void reduce_pointer(const libliui_ui_scroll_behavior_desc &desc,
                    libliui_ui_scroll_behavior_state &state,
                    const libliui_core_pointer_event &pointer,
                    libliui_ui_scroll_behavior_result &result) {
    const float pointer_position = coordinate(desc, pointer.x, pointer.y);
    if (pointer.type == LIBLIUI_CORE_POINTER_SCROLL) {
        const float delta = desc.horizontal ? pointer.scroll_x
                                            : pointer.scroll_y;
        if (contains(desc.viewport, pointer.x, pointer.y) && delta != 0.0f) {
            stop_inertia(state, result);
            update_offset(desc, state, result, state.offset + delta);
            state.velocity = 0.0f;
        }
        return;
    }
    if (pointer.type == LIBLIUI_CORE_POINTER_PRESS &&
        pointer.button == LIBLIUI_CORE_POINTER_BUTTON_LEFT) {
        if (desc.scrollbar_enabled &&
            contains(desc.scrollbar_thumb, pointer.x, pointer.y)) {
            stop_inertia(state, result);
            state.scrollbar_dragging = true;
            state.dragging = false;
            state.drag_grab = pointer_position -
                              position(desc, desc.scrollbar_thumb);
            state.last_position = pointer_position;
            result.drag_started = true;
            result.handled = true;
        } else if (desc.scrollbar_enabled &&
                   contains(desc.scrollbar_track, pointer.x, pointer.y)) {
            stop_inertia(state, result);
            const float direction =
                pointer_position < position(desc, desc.scrollbar_thumb)
                    ? -1.0f
                    : 1.0f;
            update_offset(desc, state, result,
                          state.offset + direction * desc.viewport_size);
            state.velocity = 0.0f;
        } else if (contains(desc.viewport, pointer.x, pointer.y)) {
            state.focused = true;
            if (state.inertia) {
                stop_inertia(state, result);
                result.handled = true;
            }
        }
        return;
    }
    if ((pointer.type == LIBLIUI_CORE_POINTER_MOVE ||
         pointer.type == LIBLIUI_CORE_POINTER_RELEASE) &&
        state.scrollbar_dragging) {
        if (!pointer.cancelled) {
            scrollbar_drag(desc, state, result, pointer_position);
        }
        if (pointer.type == LIBLIUI_CORE_POINTER_RELEASE) {
            state.scrollbar_dragging = false;
            result.drag_ended = true;
            result.handled = true;
        }
    }
}

void touch_move(const libliui_ui_scroll_behavior_desc &desc,
                libliui_ui_scroll_behavior_state &state,
                const libliui_core_touch_event &touch,
                libliui_ui_scroll_behavior_result &result) {
    const float current = coordinate(desc, touch.x, touch.y);
    const float delta = current - state.last_position;
    float dt = touch.time > state.last_time_ms
                   ? static_cast<float>(touch.time - state.last_time_ms) /
                         1000.0f
                   : 1.0f / 60.0f;
    dt = std::clamp(dt, 1.0f / 240.0f, 1.0f / 30.0f);
    update_offset(desc, state, result, state.offset - delta);
    state.velocity = -delta / dt;
    if ((state.offset <= 0.0f && state.velocity < 0.0f) ||
        (state.offset >= maximum_offset(desc) && state.velocity > 0.0f)) {
        state.velocity = 0.0f;
    }
    state.last_position = current;
    state.last_time_ms = touch.time;
}

void reduce_touch(const libliui_ui_scroll_behavior_desc &desc,
                  libliui_ui_scroll_behavior_state &state,
                  const libliui_core_touch_event &touch,
                  libliui_ui_scroll_behavior_result &result) {
    if (touch.type == LIBLIUI_CORE_TOUCH_DOWN) {
        if (contains(desc.viewport, touch.x, touch.y) &&
            maximum_offset(desc) > 0.0f) {
            stop_inertia(state, result);
            state.focused = true;
            state.dragging = true;
            state.scrollbar_dragging = false;
            state.last_position = coordinate(desc, touch.x, touch.y);
            state.last_time_ms = touch.time;
            state.velocity = 0.0f;
            result.drag_started = true;
            result.handled = true;
        }
        return;
    }
    if (touch.type == LIBLIUI_CORE_TOUCH_MOVE && state.dragging) {
        touch_move(desc, state, touch, result);
        return;
    }
    if (touch.type == LIBLIUI_CORE_TOUCH_UP && state.dragging) {
        if (coordinate(desc, touch.x, touch.y) != state.last_position) {
            touch_move(desc, state, touch, result);
        }
        state.dragging = false;
        result.drag_ended = true;
        result.handled = true;
        if (desc.inertia_enabled && std::fabs(state.velocity) > 15.0f &&
            ((state.offset > 0.0f && state.offset < maximum_offset(desc)) ||
             (state.offset <= 0.0f && state.velocity > 0.0f) ||
             (state.offset >= maximum_offset(desc) && state.velocity < 0.0f))) {
            state.inertia = true;
            result.inertia_started = true;
        } else {
            state.inertia = false;
            state.velocity = 0.0f;
        }
        return;
    }
    if (touch.type == LIBLIUI_CORE_TOUCH_CANCEL) {
        const bool was_dragging = state.dragging;
        state.dragging = false;
        stop_inertia(state, result);
        result.drag_ended = was_dragging;
        result.handled = was_dragging || result.inertia_stopped;
    }
}

void reduce_key(const libliui_ui_scroll_behavior_desc &desc,
                libliui_ui_scroll_behavior_state &state,
                const libliui_core_key_event &key,
                libliui_ui_scroll_behavior_result &result) {
    if (!key.pressed || !state.focused) {
        return;
    }
    const std::uint32_t previous =
        desc.horizontal ? XKB_KEY_Left : XKB_KEY_Up;
    const std::uint32_t next =
        desc.horizontal ? XKB_KEY_Right : XKB_KEY_Down;
    float target = state.offset;
    if (key.keysym == XKB_KEY_Home) {
        target = 0.0f;
    } else if (key.keysym == XKB_KEY_End) {
        target = maximum_offset(desc);
    } else if (key.keysym == previous || key.keysym == next) {
        target += key.keysym == next ? 40.0f : -40.0f;
    } else if (key.keysym == XKB_KEY_Page_Up ||
               key.keysym == XKB_KEY_Page_Down) {
        target += (key.keysym == XKB_KEY_Page_Down ? 0.9f : -0.9f) *
                  desc.viewport_size;
    } else {
        return;
    }
    stop_inertia(state, result);
    update_offset(desc, state, result, target);
    state.velocity = 0.0f;
}

libliui_result validate_advance(
    const libliui_ui_scroll_behavior_desc *desc,
    const libliui_ui_scroll_behavior_state *state,
    const libliui_ui_scroll_behavior_result *result) {
    if (!valid_desc(desc) || !valid_state(state) || result == nullptr ||
        result->struct_size < sizeof(*result)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" libliui_result libliui_ui_scroll_behavior_reset(
    libliui_ui_scroll_behavior_state *state) {
    if (state == nullptr || state->struct_size < sizeof(*state)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    state->offset = 0.0f;
    state->velocity = 0.0f;
    state->focused = false;
    state->dragging = false;
    state->scrollbar_dragging = false;
    state->inertia = false;
    state->drag_grab = 0.0f;
    state->last_position = 0.0f;
    state->last_time_ms = 0;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_ui_scroll_behavior_reduce(
    const libliui_ui_scroll_behavior_desc *desc,
    const libliui_ui_scroll_behavior_input *input,
    libliui_ui_scroll_behavior_state *state,
    libliui_ui_scroll_behavior_result *result) {
    if (validate_advance(desc, state, result) != LIBLIUI_RESULT_OK ||
        input == nullptr || input->struct_size < sizeof(*input) ||
        (input->event == nullptr) == (input->touch == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (input->event != nullptr) {
        const auto *event = input->event;
        if (event->struct_size < sizeof(*event)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (event->type == LIBLIUI_UI_EVENT_POINTER) {
            if (event->pointer == nullptr ||
                event->pointer->struct_size < sizeof(*event->pointer) ||
                !std::isfinite(event->pointer->x) ||
                !std::isfinite(event->pointer->y) ||
                !std::isfinite(event->pointer->scroll_x) ||
                !std::isfinite(event->pointer->scroll_y)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        } else if (event->type == LIBLIUI_UI_EVENT_KEY) {
            if (event->key == nullptr ||
                event->key->struct_size < sizeof(*event->key)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        } else if (event->type != LIBLIUI_UI_EVENT_TEXT_INPUT) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } else if (input->touch->struct_size < sizeof(*input->touch) ||
               input->touch->type > LIBLIUI_CORE_TOUCH_CANCEL ||
               !std::isfinite(input->touch->x) ||
               !std::isfinite(input->touch->y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    initialize_result(*state, *result);
    const float clamped =
        std::clamp(state->offset, 0.0f, maximum_offset(*desc));
    if (clamped != state->offset) {
        update_offset(*desc, *state, *result, clamped);
    }
    if (input->touch != nullptr) {
        reduce_touch(*desc, *state, *input->touch, *result);
    } else if (input->event->type == LIBLIUI_UI_EVENT_POINTER) {
        reduce_pointer(*desc, *state, *input->event->pointer, *result);
    } else if (input->event->type == LIBLIUI_UI_EVENT_KEY) {
        reduce_key(*desc, *state, *input->event->key, *result);
    }
    finish_result(*state, *result);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_ui_scroll_behavior_advance(
    const libliui_ui_scroll_behavior_desc *desc,
    libliui_ui_scroll_behavior_state *state, float delta_seconds,
    libliui_ui_scroll_behavior_result *result) {
    if (validate_advance(desc, state, result) != LIBLIUI_RESULT_OK ||
        !std::isfinite(delta_seconds) || delta_seconds <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    initialize_result(*state, *result);
    if (!state->inertia) {
        finish_result(*state, *result);
        return LIBLIUI_RESULT_OK;
    }
    result->handled = true;
    const float velocity = state->velocity;
    update_offset(*desc, *state, *result,
                  state->offset + velocity * delta_seconds);
    const bool outward_boundary =
        (state->offset <= 0.0f && velocity < 0.0f) ||
        (state->offset >= maximum_offset(*desc) && velocity > 0.0f);
    const float deceleration =
        desc->deceleration > 0.0f ? desc->deceleration : 2400.0f;
    float speed = std::max(
        0.0f, std::fabs(velocity) - deceleration * delta_seconds);
    state->velocity = std::copysign(speed, velocity);
    if (outward_boundary || speed <= 15.0f) {
        stop_inertia(*state, *result);
    }
    finish_result(*state, *result);
    return LIBLIUI_RESULT_OK;
}
