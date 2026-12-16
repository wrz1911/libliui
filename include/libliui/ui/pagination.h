#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only pagination row: previous button, "current / page_count" text and
 * next button. current is zero-based; hovered_button/focused_button accept
 * -1 (none), 0 (previous) or 1 (next). Buttons are disabled at the ends.
 */
typedef struct libliui_ui_pagination_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_pagination_desc) */
    uint32_t page_count;
    uint32_t current;
    int32_t hovered_button;
    int32_t focused_button;
} libliui_ui_pagination_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_pagination_measure(const libliui_ui_canvas *canvas,
                              const libliui_ui_pagination_desc *desc,
                              float *out_width,
                              float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_pagination_draw(const libliui_ui_canvas *canvas,
                           const libliui_ui_pagination_desc *desc,
                           libliui_rect rect);

#ifdef __cplusplus
}
#endif
