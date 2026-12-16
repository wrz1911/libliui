#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Valid only for the duration of a window frame callback. Do not retain it. */
typedef struct libliui_core_canvas libliui_core_canvas;

/* Logical pixels; x/y are relative to the window content area, y grows downward. */
typedef struct libliui_rect {
    float x;
    float y;
    float width;
    float height;
} libliui_rect;

/* Straight-alpha sRGB components in [0, 1]. */
typedef struct libliui_color {
    float r;
    float g;
    float b;
    float a;
} libliui_color;

typedef struct libliui_text_style {
    uint32_t struct_size; /* sizeof(libliui_text_style) */
    uint32_t flags;       /* reserved; must be 0 */
    float size;           /* logical pixels */
    libliui_color color;
} libliui_text_style;

/* Logical window content size and the current scale factor. */
LIBLIUI_API libliui_result
libliui_core_canvas_get_size(libliui_core_canvas *canvas,
                             float *out_width,
                             float *out_height,
                             float *out_scale);

/* Filled rectangle with rounded corners. radius must be >= 0. */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_rect(libliui_core_canvas *canvas,
                              libliui_rect rect,
                              libliui_color color,
                              float radius);

/* One line of UTF-8 text with its baseline at y; no automatic wrapping. */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_text(libliui_core_canvas *canvas,
                              float x,
                              float baseline,
                              const char *utf8,
                              uint32_t utf8_length,
                              const libliui_text_style *style);

#ifdef __cplusplus
}
#endif
