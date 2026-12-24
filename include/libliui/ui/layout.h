#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_ui_size {
    float width;
    float height;
} libliui_ui_size;

typedef struct libliui_ui_insets {
    float left;
    float top;
    float right;
    float bottom;
} libliui_ui_insets;

typedef enum libliui_ui_layout_direction {
    LIBLIUI_UI_LAYOUT_ROW = 0,
    LIBLIUI_UI_LAYOUT_COLUMN
} libliui_ui_layout_direction;

typedef enum libliui_ui_layout_cross_align {
    LIBLIUI_UI_LAYOUT_ALIGN_START = 0,
    LIBLIUI_UI_LAYOUT_ALIGN_CENTER,
    LIBLIUI_UI_LAYOUT_ALIGN_END
} libliui_ui_layout_cross_align;

typedef enum libliui_ui_layout_justify {
    LIBLIUI_UI_LAYOUT_JUSTIFY_START = 0,
    LIBLIUI_UI_LAYOUT_JUSTIFY_CENTER,
    LIBLIUI_UI_LAYOUT_JUSTIFY_END,
    LIBLIUI_UI_LAYOUT_JUSTIFY_SPACE_BETWEEN
} libliui_ui_layout_justify;

typedef enum libliui_ui_width_class {
    LIBLIUI_UI_WIDTH_COMPACT = 0,
    LIBLIUI_UI_WIDTH_MEDIUM,
    LIBLIUI_UI_WIDTH_EXPANDED
} libliui_ui_width_class;

typedef struct libliui_ui_breakpoints {
    uint32_t struct_size; /* sizeof(libliui_ui_breakpoints) */
    float compact_max;
    float expanded_min;
} libliui_ui_breakpoints;

/*
 * Preferred size with min/max bounds and optional flex weights, in logical
 * pixels. Call libliui_ui_layout_item_init before changing fields; it sets
 * struct_size and leaves both max fields unbounded.
 */
typedef struct libliui_ui_layout_item {
    uint32_t struct_size; /* sizeof(libliui_ui_layout_item) */
    float width;
    float height;
    float grow;
    float shrink;
    float min_width;
    float max_width;
    float min_height;
    float max_height;
    float hit_target;
} libliui_ui_layout_item;

typedef struct libliui_ui_layout_flow_options {
    uint32_t struct_size; /* sizeof(libliui_ui_layout_flow_options) */
    uint32_t direction;   /* libliui_ui_layout_direction */
    bool wrap;
    uint32_t justify;     /* libliui_ui_layout_justify */
    bool stretch;
    uint32_t align;       /* libliui_ui_layout_cross_align */
    float gap;
    float cross_gap;
    libliui_ui_insets padding;
    float pixel_scale;
} libliui_ui_layout_flow_options;

typedef struct libliui_ui_layout_grid_options {
    uint32_t struct_size; /* sizeof(libliui_ui_layout_grid_options) */
    uint32_t columns;
    float min_cell_width;
    float gap;
    float row_gap;
    float row_height;
    libliui_ui_insets padding;
    float pixel_scale;
} libliui_ui_layout_grid_options;

typedef struct libliui_ui_layout_result {
    uint32_t struct_size; /* sizeof(libliui_ui_layout_result) */
    uint32_t count;       /* number of rectangles written */
    float content_width;
    float content_height;
    bool overflow;
} libliui_ui_layout_result;

typedef struct libliui_ui_layout_measure_context {
    uint32_t struct_size; /* sizeof(libliui_ui_layout_measure_context) */
    float max_width;
    float max_height;
} libliui_ui_layout_measure_context;

/* Pure content measurement. It may run twice with different allocations;
 * returned sizes must be finite and non-negative. */
typedef libliui_ui_size (*libliui_ui_layout_measure_fn)(
    void *userdata, uint32_t item_index,
    libliui_ui_layout_measure_context context);

typedef struct libliui_ui_layout_measured_item {
    uint32_t struct_size; /* sizeof(libliui_ui_layout_measured_item) */
    libliui_ui_layout_item item;
    libliui_ui_layout_measure_fn measure; /* NULL uses item.width/height */
    void *userdata;
} libliui_ui_layout_measured_item;

LIBLIUI_UI_API void
libliui_ui_layout_measured_item_init(
    libliui_ui_layout_measured_item *item);

LIBLIUI_UI_API float libliui_ui_layout_minimum_hit_target(void);


LIBLIUI_UI_API void
libliui_ui_layout_item_init(libliui_ui_layout_item *item);

LIBLIUI_UI_API void
libliui_ui_layout_flow_options_init(libliui_ui_layout_flow_options *options);

LIBLIUI_UI_API void
libliui_ui_layout_grid_options_init(libliui_ui_layout_grid_options *options);

LIBLIUI_UI_API void
libliui_ui_layout_breakpoints_init(libliui_ui_breakpoints *breakpoints);

/*
 * Non-overlapping flow layout. out_rects must have room for item_count
 * rectangles. options may be NULL for defaults; otherwise its struct_size and
 * all required enum fields are validated. out_result must have struct_size set.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_layout_flow(libliui_rect bounds,
                       const libliui_ui_layout_item *items,
                       uint32_t item_count,
                       const libliui_ui_layout_flow_options *options,
                       libliui_rect *out_rects,
                       uint32_t out_rect_capacity,
                       libliui_ui_layout_result *out_result);

/* Equal-width adaptive grid; see libliui_ui_layout_flow for buffer rules. */
LIBLIUI_UI_API libliui_result
libliui_ui_layout_grid(libliui_rect bounds,
                       const libliui_ui_layout_item *items,
                       uint32_t item_count,
                       const libliui_ui_layout_grid_options *options,
                       libliui_rect *out_rects,
                       uint32_t out_rect_capacity,
                       libliui_ui_layout_result *out_result);

/* Measured variants use the same options/results and output-buffer rules.
 * Callbacks are synchronous, pure, and may run twice per item. */
LIBLIUI_UI_API libliui_result
libliui_ui_layout_flow_measured(
    libliui_rect bounds, const libliui_ui_layout_measured_item *items,
    uint32_t item_count, const libliui_ui_layout_flow_options *options,
    libliui_rect *out_rects, uint32_t out_rect_capacity,
    libliui_ui_layout_result *out_result);

LIBLIUI_UI_API libliui_result
libliui_ui_layout_grid_measured(
    libliui_rect bounds, const libliui_ui_layout_measured_item *items,
    uint32_t item_count, const libliui_ui_layout_grid_options *options,
    libliui_rect *out_rects, uint32_t out_rect_capacity,
    libliui_ui_layout_result *out_result);

LIBLIUI_UI_API libliui_result
libliui_ui_layout_width_class(float width,
                              const libliui_ui_breakpoints *breakpoints,
                              libliui_ui_width_class *out_class);

LIBLIUI_UI_API libliui_result
libliui_ui_layout_place_floating(libliui_rect anchor,
                                 libliui_ui_size desired,
                                 libliui_rect bounds,
                                 float gap,
                                 bool prefer_below,
                                 libliui_rect *out_rect);

LIBLIUI_UI_API libliui_result
libliui_ui_layout_snap_to_pixel(libliui_rect rect,
                               float scale,
                               libliui_rect *out_rect);

LIBLIUI_UI_API bool
libliui_ui_layout_overlaps(libliui_rect a, libliui_rect b, float epsilon);

#ifdef __cplusplus
}
#endif
