#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/event.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Caller-owned, single-axis scroll behavior. Use two instances for 2D panning.
 * No overscroll/bounce is implied; offsets are clamped to [0, max_offset]. */
typedef struct libliui_ui_scroll_behavior_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_scroll_behavior_desc) */
    libliui_rect viewport;
    float viewport_size;
    float content_size;
    bool horizontal;
    bool inertia_enabled;
    float deceleration; /* px/s^2; 0 selects 2400 */
    bool scrollbar_enabled;
    libliui_rect scrollbar_track;
    libliui_rect scrollbar_thumb;
} libliui_ui_scroll_behavior_desc;

typedef struct libliui_ui_scroll_behavior_state {
    uint32_t struct_size; /* sizeof(libliui_ui_scroll_behavior_state) */
    float offset;
    float velocity; /* logical px/s */
    bool focused;
    bool dragging;          /* touch content drag */
    bool scrollbar_dragging;
    bool inertia;
    float drag_grab;
    float last_position;
    uint32_t last_time_ms;
} libliui_ui_scroll_behavior_state;

typedef struct libliui_ui_scroll_behavior_input {
    uint32_t struct_size; /* sizeof(libliui_ui_scroll_behavior_input) */
    /* Exactly one is non-NULL. event accepts pointer/key; touch is separate so
     * the existing libliui_ui_event ABI does not need a new envelope field. */
    const libliui_ui_event *event;
    const libliui_core_touch_event *touch;
} libliui_ui_scroll_behavior_input;

typedef struct libliui_ui_scroll_behavior_result {
    uint32_t struct_size; /* sizeof(libliui_ui_scroll_behavior_result) */
    bool handled;
    bool offset_changed;
    bool drag_started;
    bool drag_ended;
    bool inertia_started;
    bool inertia_stopped;
    bool request_frame;
    float offset;
    float velocity;
} libliui_ui_scroll_behavior_result;

LIBLIUI_UI_API libliui_result
libliui_ui_scroll_behavior_reset(libliui_ui_scroll_behavior_state *state);

LIBLIUI_UI_API libliui_result
libliui_ui_scroll_behavior_reduce(
    const libliui_ui_scroll_behavior_desc *desc,
    const libliui_ui_scroll_behavior_input *input,
    libliui_ui_scroll_behavior_state *state,
    libliui_ui_scroll_behavior_result *result);

/* Advances touch fling by delta_seconds. request_frame remains true while
 * inertia is active. Wheel/keyboard/scrollbar input is immediate. */
LIBLIUI_UI_API libliui_result
libliui_ui_scroll_behavior_advance(
    const libliui_ui_scroll_behavior_desc *desc,
    libliui_ui_scroll_behavior_state *state, float delta_seconds,
    libliui_ui_scroll_behavior_result *result);

#ifdef __cplusplus
}
#endif
