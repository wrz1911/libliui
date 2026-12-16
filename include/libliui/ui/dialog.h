#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only confirm dialog: title, explicit newline-separated detail lines,
 * optional primary action and ghost cancel labels. Detail text is not wrapped;
 * callers should insert newlines or use a bounded excerpt. Width is fixed at
 * 400 px, height follows the measured content.
 */
typedef struct libliui_ui_dialog_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_dialog_desc) */
    const char *title;
    uint32_t title_length;
    const char *detail;
    uint32_t detail_length;
    const char *action;
    uint32_t action_length;
    const char *cancel;
    uint32_t cancel_length;
} libliui_ui_dialog_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_dialog_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_dialog_desc *desc,
                          float *out_width,
                          float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_dialog_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_dialog_desc *desc,
                       libliui_rect rect);

#ifdef __cplusplus
}
#endif
