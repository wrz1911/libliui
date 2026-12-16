#pragma once

#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only color palette grid. colors is a caller-owned sRGB array;
 * columns must be 1..color_count. selected/hovered/focused accept -1. Swatch
 * size <= 0 uses 24 px and gap is fixed at 6 px. No picking or click handling.
 */
typedef struct libliui_ui_color_palette_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_color_palette_desc) */
    const libliui_color *colors;
    uint32_t color_count;
    uint32_t columns;
    int32_t selected;
    int32_t hovered;
    int32_t focused;
    float swatch_size;
} libliui_ui_color_palette_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_color_palette_measure(const libliui_ui_canvas *canvas,
                                 const libliui_ui_color_palette_desc *desc,
                                 float *out_width,
                                 float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_color_palette_draw(const libliui_ui_canvas *canvas,
                              const libliui_ui_color_palette_desc *desc,
                              libliui_rect rect);

#ifdef __cplusplus
}
#endif
