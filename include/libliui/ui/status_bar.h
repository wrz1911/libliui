#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only status bar with optional left and right single-line UTF-8 text; at
 * least one side must be non-empty. width is content-based, height is 28 px.
 * No progress, action or interaction semantics.
 */
typedef struct libliui_ui_status_bar_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_status_bar_desc) */
    const char *left;
    uint32_t left_length;
    const char *right;
    uint32_t right_length;
} libliui_ui_status_bar_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_status_bar_measure(const libliui_ui_canvas *canvas,
                              const libliui_ui_status_bar_desc *desc,
                              float *out_width,
                              float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_status_bar_draw(const libliui_ui_canvas *canvas,
                           const libliui_ui_status_bar_desc *desc,
                           libliui_rect rect);

#ifdef __cplusplus
}
#endif
