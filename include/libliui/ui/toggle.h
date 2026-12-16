#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_toggle_state {
    LIBLIUI_UI_TOGGLE_STATE_NONE = 0,
    LIBLIUI_UI_TOGGLE_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_TOGGLE_STATE_PRESSED = 1u << 1,
    LIBLIUI_UI_TOGGLE_STATE_FOCUSED = 1u << 2,
    LIBLIUI_UI_TOGGLE_STATE_DISABLED = 1u << 3
} libliui_ui_toggle_state;

/*
 * A drawing/measurement description for a toggle switch. height <= 0 selects
 * the 28 px small control height; the usual width is 1.75 * height.
 */
typedef struct libliui_ui_toggle_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_toggle_desc) */
    bool on;
    uint32_t state; /* bitmask of libliui_ui_toggle_state */
    float height;
} libliui_ui_toggle_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_toggle_measure(const libliui_ui_toggle_desc *desc,
                          float *out_width,
                          float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_toggle_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_toggle_desc *desc,
                       libliui_rect rect);

#ifdef __cplusplus
}
#endif
