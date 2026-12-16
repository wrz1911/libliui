#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/button.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only split button: main action area plus a separately stateful arrow
 * area. label must be non-empty; icon is optional. main_state/arrow_state use
 * libliui_ui_button_state; DISABLED in either state disables the whole control.
 * height <= 0 uses the public Button default (40 px). No menu or click events.
 */
typedef struct libliui_ui_split_button_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_split_button_desc) */
    const char *label;
    uint32_t label_length;
    const char *icon;
    uint32_t icon_length;
    uint32_t kind; /* libliui_ui_button_kind */
    uint32_t main_state;
    uint32_t arrow_state;
    float height;
} libliui_ui_split_button_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_split_button_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_split_button_desc *desc,
                                float *out_width,
                                float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_split_button_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_split_button_desc *desc,
                             libliui_rect rect);

#ifdef __cplusplus
}
#endif
