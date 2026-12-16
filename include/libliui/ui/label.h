#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_label_align {
    LIBLIUI_UI_LABEL_ALIGN_LEFT = 0,
    LIBLIUI_UI_LABEL_ALIGN_CENTER,
    LIBLIUI_UI_LABEL_ALIGN_RIGHT
} libliui_ui_label_align;

/*
 * Draw-only text label. Text uses explicit newlines, is not wrapped or
 * truncated, and is clipped to the draw rect. role is a
 * libliui_ui_text_role and color a libliui_ui_theme_color_token.
 */
typedef struct libliui_ui_label_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_label_desc) */
    const char *text;
    uint32_t text_length;
    uint32_t role;
    uint32_t color;
    uint32_t align; /* libliui_ui_label_align */
} libliui_ui_label_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_label_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_label_desc *desc,
                         float *out_width,
                         float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_label_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_label_desc *desc,
                      libliui_rect rect);

#ifdef __cplusplus
}
#endif
