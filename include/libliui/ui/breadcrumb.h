#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only breadcrumb trail. labels/label_lengths are parallel UTF-8 arrays;
 * the last item is the current page. separator is optional and defaults to
 * "›" when NULL/empty. hovered accepts -1 for none.
 */
typedef struct libliui_ui_breadcrumb_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_breadcrumb_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    uint32_t item_count;
    const char *separator;
    uint32_t separator_length;
    int32_t hovered;
} libliui_ui_breadcrumb_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_breadcrumb_measure(const libliui_ui_canvas *canvas,
                              const libliui_ui_breadcrumb_desc *desc,
                              float *out_width,
                              float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_breadcrumb_draw(const libliui_ui_canvas *canvas,
                           const libliui_ui_breadcrumb_desc *desc,
                           libliui_rect rect);

#ifdef __cplusplus
}
#endif
