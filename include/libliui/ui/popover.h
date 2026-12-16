#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only non-modal popover card. title/message are optional but at least
 * one must be non-empty; icon is optional. Text uses explicit newlines and is
 * not wrapped. width <= 0 uses 320 px. Positioning, anchoring, arrows and
 * dismissal are caller-owned; use the public layout placement API to place
 * the returned measured rectangle.
 */
typedef struct libliui_ui_popover_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_popover_desc) */
    const char *title;
    uint32_t title_length;
    const char *message;
    uint32_t message_length;
    const char *icon;
    uint32_t icon_length;
    float width;
} libliui_ui_popover_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_popover_measure(const libliui_ui_canvas *canvas,
                           const libliui_ui_popover_desc *desc,
                           float *out_width,
                           float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_popover_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_popover_desc *desc,
                        libliui_rect rect);

#ifdef __cplusplus
}
#endif
