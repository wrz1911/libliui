#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only scroll viewport. content draws in the supplied content rectangle
 * (already shifted by offset_x/offset_y); the area clips it and draws theme
 * scrollbars when content overflows. offsets are clamped to the scrollable
 * range. width/height <= 0 measure as 240x160. No wheel, drag or focus events.
 */
typedef void (LIBLIUI_CALL *libliui_ui_scroll_area_content_fn)(
    void *userdata, libliui_ui_canvas *canvas, libliui_rect content_rect);

typedef struct libliui_ui_scroll_area_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_scroll_area_desc) */
    float content_width;
    float content_height;
    float offset_x;
    float offset_y;
    float width;
    float height;
    libliui_ui_scroll_area_content_fn content;
    void *userdata;
} libliui_ui_scroll_area_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_scroll_area_measure(const libliui_ui_canvas *canvas,
                               const libliui_ui_scroll_area_desc *desc,
                               float *out_width,
                               float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_scroll_area_draw(const libliui_ui_canvas *canvas,
                            const libliui_ui_scroll_area_desc *desc,
                            libliui_rect rect);

#ifdef __cplusplus
}
#endif
