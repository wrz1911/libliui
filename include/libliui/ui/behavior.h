#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/canvas.h"
#include "libliui/ui/event.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Public control behavior reducer. Drawing descriptors remain unchanged; the
 * caller owns persistent interaction state and all semantic values. */
typedef enum libliui_ui_behavior_kind {
    LIBLIUI_UI_BEHAVIOR_BUTTON = 1,
    LIBLIUI_UI_BEHAVIOR_TOGGLE,
    LIBLIUI_UI_BEHAVIOR_SLIDER,
    LIBLIUI_UI_BEHAVIOR_SELECT,
    LIBLIUI_UI_BEHAVIOR_TABS,
    LIBLIUI_UI_BEHAVIOR_SEGMENTED
} libliui_ui_behavior_kind;

typedef enum libliui_ui_behavior_geometry {
    LIBLIUI_UI_BEHAVIOR_GEOMETRY_NONE = 0,
    LIBLIUI_UI_BEHAVIOR_GEOMETRY_EQUAL_WIDTH = 1u << 0
} libliui_ui_behavior_geometry;

typedef struct libliui_ui_behavior_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_behavior_desc) */
    uint32_t kind;        /* libliui_ui_behavior_kind */
    libliui_rect bounds;
    bool disabled;
    bool checked;  /* current toggle value */
    bool open;     /* current select popup value */
    uint32_t item_count; /* select/tabs/segmented */
    int32_t selected;    /* current selected item, -1 for none */
    float value;   /* current normalized slider value, clamped to 0..1 */
    float step;    /* 0 = continuous pointer / 0.01 keyboard step */
    /* Optional exact item geometry in the same absolute/surface coordinate
     * space as bounds (not bounds-relative offsets), item_count entries.
     * Without it, multi-item pointer geometry requires EQUAL_WIDTH or an
     * explicit input.item_index. */
    const libliui_rect *item_rects;
    uint32_t geometry_flags; /* libliui_ui_behavior_geometry bits */
} libliui_ui_behavior_desc;

typedef struct libliui_ui_behavior_state {
    uint32_t struct_size; /* sizeof(libliui_ui_behavior_state) */
    bool hovered;
    bool pressed;
    bool dragging;
    bool focused;
    int32_t active_index; /* -1 when no pointer item is active */
} libliui_ui_behavior_state;

typedef struct libliui_ui_behavior_input {
    uint32_t struct_size; /* sizeof(libliui_ui_behavior_input) */
    const libliui_ui_event *event;
    /* Optional host hit-test override for select/tabs/segmented pointer
     * dispatch; use -1 for other kinds. Non-negative values support select
     * popup items outside the trigger and virtualized source indexes. */
    int32_t item_index;
} libliui_ui_behavior_input;

typedef struct libliui_ui_behavior_result {
    uint32_t struct_size; /* sizeof(libliui_ui_behavior_result) */
    bool handled;
    bool clicked;
    bool value_changed;
    bool open_changed;
    bool selection_changed;
    bool checked;   /* next toggle value, initialized from desc */
    bool open;      /* next select value, initialized from desc */
    int32_t selected; /* next selected item, initialized from desc */
    float value;    /* next slider value, initialized from desc */
    bool drag_started;
    bool drag_ended;
} libliui_ui_behavior_result;

LIBLIUI_UI_API libliui_result
libliui_ui_behavior_reset(libliui_ui_behavior_state *state);

/* On success, state is updated in place and result contains proposed value
 * changes. The reducer never draws, allocates, owns a widget tree, or writes
 * checked/open/selected/value back to caller storage. */
LIBLIUI_UI_API libliui_result
libliui_ui_behavior_reduce(const libliui_ui_behavior_desc *desc,
                           const libliui_ui_behavior_input *input,
                           libliui_ui_behavior_state *state,
                           libliui_ui_behavior_result *result);

#ifdef __cplusplus
}
#endif
