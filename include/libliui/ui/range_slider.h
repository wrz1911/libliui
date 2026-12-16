#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_range_slider_state {
    LIBLIUI_UI_RANGE_SLIDER_STATE_NONE = 0,
    LIBLIUI_UI_RANGE_SLIDER_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_RANGE_SLIDER_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_RANGE_SLIDER_STATE_DISABLED = 1u << 2
} libliui_ui_range_slider_state;

/*
 * Draw-only dual-thumb range slider. minimum < maximum and
 * minimum <= low <= high <= maximum must hold. width <= 0 uses 240 px.
 * Track uses LINE, active segment uses ACCENT, thumbs use SURFACE/ACCENT.
 * No dragging, keyboard or text-value semantics.
 */
typedef struct libliui_ui_range_slider_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_range_slider_desc) */
    double low;
    double high;
    double minimum;
    double maximum;
    uint32_t state; /* bitmask of libliui_ui_range_slider_state */
    float width;
} libliui_ui_range_slider_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_range_slider_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_range_slider_desc *desc,
                                float *out_width,
                                float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_range_slider_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_range_slider_desc *desc,
                             libliui_rect rect);

#ifdef __cplusplus
}
#endif
