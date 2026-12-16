#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Valid only for the duration of a window frame callback. Do not retain it. */
typedef struct libliui_core_canvas libliui_core_canvas;

/*
 * Registers an application SVG icon under name. Registered names override the
 * built-in generic icon set. Icons already rasterized at a given size are
 * cached; register or replace icons before their first use.
 */
LIBLIUI_API libliui_result
libliui_core_register_icon(const char *name,
                           uint32_t name_length,
                           const char *svg,
                           uint32_t svg_length);

/* Removes a previously registered icon; unregistering an unknown name is a no-op. */
LIBLIUI_API libliui_result
libliui_core_unregister_icon(const char *name, uint32_t name_length);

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

/*
 * Draws a built-in or registered SVG icon centered in rect. Unknown icon names
 * draw nothing and still return OK.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_icon(libliui_core_canvas *canvas,
                              const char *name,
                              uint32_t name_length,
                              libliui_rect rect,
                              libliui_color color);

#ifdef __cplusplus
}
#endif
