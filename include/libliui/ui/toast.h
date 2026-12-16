#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only notification card. text is caller-owned UTF-8 and must be
 * non-empty; icon defaults to "info" when empty. error switches the icon color
 * to danger. Actions, timers, stacking and dismiss/focus behavior are not part
 * of this subset.
 */
typedef struct libliui_ui_toast_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_toast_desc) */
    const char *text;
    uint32_t text_length;
    const char *icon;
    uint32_t icon_length;
    bool error;
} libliui_ui_toast_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_toast_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_toast_desc *desc,
                         float *out_width,
                         float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_toast_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_toast_desc *desc,
                      libliui_rect rect);

#ifdef __cplusplus
}
#endif
