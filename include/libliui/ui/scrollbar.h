#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_scrollbar_orientation {
    LIBLIUI_UI_SCROLLBAR_VERTICAL = 0,
    LIBLIUI_UI_SCROLLBAR_HORIZONTAL = 1
} libliui_ui_scrollbar_orientation;

typedef enum libliui_ui_scrollbar_state {
    LIBLIUI_UI_SCROLLBAR_STATE_NONE = 0,
    LIBLIUI_UI_SCROLLBAR_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_SCROLLBAR_STATE_DRAGGING = 1u << 1,
    LIBLIUI_UI_SCROLLBAR_STATE_DISABLED = 1u << 2
} libliui_ui_scrollbar_state;

/*
 * Draw-only scrollbar. length <= 0 uses 200, thickness <= 0 uses 12.
 * value and extent are fractions in [0, 1]; extent is clamped to [0.05, 1].
 * No wheel/drag input or scrolling behavior is part of this subset.
 */
typedef struct libliui_ui_scrollbar_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_scrollbar_desc) */
    uint32_t orientation;
    uint32_t state;
    float length;
    float thickness;
    float value;
    float extent;
} libliui_ui_scrollbar_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_scrollbar_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_scrollbar_desc *desc,
                             float *out_width,
                             float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_scrollbar_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_scrollbar_desc *desc,
                          libliui_rect rect);

#ifdef __cplusplus
}
#endif
