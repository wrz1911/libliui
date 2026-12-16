#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_slider_state {
    LIBLIUI_UI_SLIDER_STATE_NONE = 0,
    LIBLIUI_UI_SLIDER_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_SLIDER_STATE_PRESSED = 1u << 1,
    LIBLIUI_UI_SLIDER_STATE_FOCUSED = 1u << 2,
    LIBLIUI_UI_SLIDER_STATE_DISABLED = 1u << 3
} libliui_ui_slider_state;

/*
 * Drawing/measurement description for a horizontal slider. value is clamped
 * to [0, 1]; width <= 0 selects 160 px and height <= 0 selects 28 px.
 */
typedef struct libliui_ui_slider_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_slider_desc) */
    float value;
    float width;
    float height;
    uint32_t state; /* bitmask of libliui_ui_slider_state */
    bool accent;
} libliui_ui_slider_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_slider_measure(const libliui_ui_slider_desc *desc,
                          float *out_width,
                          float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_slider_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_slider_desc *desc,
                       libliui_rect rect);

#ifdef __cplusplus
}
#endif
