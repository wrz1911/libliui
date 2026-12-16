#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only top app bar. title must be non-empty; subtitle and leading/trailing
 * icons are optional. height <= 0 uses 56 px. No action, menu or click events.
 */
typedef struct libliui_ui_app_bar_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_app_bar_desc) */
    const char *title;
    uint32_t title_length;
    const char *subtitle;
    uint32_t subtitle_length;
    const char *leading_icon;
    uint32_t leading_icon_length;
    const char *trailing_icon;
    uint32_t trailing_icon_length;
    float height;
} libliui_ui_app_bar_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_app_bar_measure(const libliui_ui_canvas *canvas,
                           const libliui_ui_app_bar_desc *desc,
                           float *out_width,
                           float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_app_bar_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_app_bar_desc *desc,
                        libliui_rect rect);

#ifdef __cplusplus
}
#endif
