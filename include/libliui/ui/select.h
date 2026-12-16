#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_select_state {
    LIBLIUI_UI_SELECT_STATE_NONE = 0,
    LIBLIUI_UI_SELECT_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_SELECT_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_SELECT_STATE_DISABLED = 1u << 2
} libliui_ui_select_state;

/*
 * Draw-only select trigger. value is shown when present, otherwise
 * placeholder; both are single-line UTF-8. width <= 0 measures a content
 * width with a 160 px minimum and fixed 40 px height. The popup list and
 * selection events are not part of this subset.
 */
typedef struct libliui_ui_select_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_select_desc) */
    const char *value;
    uint32_t value_length;
    const char *placeholder;
    uint32_t placeholder_length;
    uint32_t state; /* bitmask of libliui_ui_select_state */
    float width;
} libliui_ui_select_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_select_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_select_desc *desc,
                          float *out_width,
                          float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_select_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_select_desc *desc,
                       libliui_rect rect);

#ifdef __cplusplus
}
#endif
