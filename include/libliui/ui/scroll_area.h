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

typedef enum libliui_ui_scroll_area_axis {
    LIBLIUI_UI_SCROLL_AREA_AXIS_NONE = 0,
    LIBLIUI_UI_SCROLL_AREA_AXIS_VERTICAL = 1u << 0,
    LIBLIUI_UI_SCROLL_AREA_AXIS_HORIZONTAL = 1u << 1
} libliui_ui_scroll_area_axis;

/*
 * Pure scroll-area layout. rect is the actual area rectangle; desc's content
 * dimensions and offsets determine which bars are present. The output
 * viewport and bar rectangles match draw_scroll_area, including the 12px
 * scrollbar reservation. Absent bars have a zero rectangle. This query does
 * not require or invoke desc->content.
 */
typedef struct libliui_ui_scroll_area_geometry {
    uint32_t struct_size; /* sizeof(libliui_ui_scroll_area_geometry) */
    uint32_t flags;       /* libliui_ui_scroll_area_axis bitmask */
    libliui_rect viewport;
    libliui_rect vertical_bar;
    libliui_rect horizontal_bar;
    float offset_x;
    float offset_y;
    float max_offset_x;
    float max_offset_y;
} libliui_ui_scroll_area_geometry;

LIBLIUI_UI_API libliui_result
libliui_ui_scroll_area_measure(const libliui_ui_canvas *canvas,
                               const libliui_ui_scroll_area_desc *desc,
                               float *out_width,
                               float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_scroll_area_draw(const libliui_ui_canvas *canvas,
                            const libliui_ui_scroll_area_desc *desc,
                            libliui_rect rect);

LIBLIUI_UI_API libliui_result
libliui_ui_scroll_area_layout(const libliui_ui_scroll_area_desc *desc,
                              libliui_rect rect,
                              libliui_ui_scroll_area_geometry *out_geometry);

#ifdef __cplusplus
}
#endif
