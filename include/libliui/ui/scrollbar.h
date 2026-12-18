#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_scrollbar_orientation {
    LIBLIUI_UI_SCROLLBAR_VERTICAL = 0,
    LIBLIUI_UI_SCROLLBAR_HORIZONTAL = 1
} libliui_ui_scrollbar_orientation;

typedef enum libliui_ui_scrollbar_state {
    LIBLIUI_UI_SCROLLBAR_STATE_NONE = 0,
    LIBLIUI_UI_SCROLLBAR_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_SCROLLBAR_STATE_DRAGGING = 1u << 1,
    LIBLIUI_UI_SCROLLBAR_STATE_DISABLED = 1u << 2
} libliui_ui_scrollbar_state;

/*
 * Draw-only scrollbar. length <= 0 uses 200, thickness <= 0 uses 12.
 * value and extent are fractions in [0, 1]; extent is clamped to [0.05, 1].
 * No wheel/drag input or scrolling behavior is part of this subset.
 */
typedef struct libliui_ui_scrollbar_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_scrollbar_desc) */
    uint32_t orientation;
    uint32_t state;
    float length;
    float thickness;
    float value;
    float extent;
} libliui_ui_scrollbar_desc;

typedef enum libliui_ui_scrollbar_part {
    LIBLIUI_UI_SCROLLBAR_PART_NONE = 0,
    LIBLIUI_UI_SCROLLBAR_PART_TRACK = 1,
    LIBLIUI_UI_SCROLLBAR_PART_THUMB = 2
} libliui_ui_scrollbar_part;

/*
 * Pure scrollbar geometry. rect is the actual track rectangle and supplies
 * the bar's length and thickness; desc only contributes orientation, value
 * (clamped to [0, 1]) and extent (clamped to [0.05, 1]). The track and thumb
 * rectangles match what libliui_ui_scrollbar_draw paints. No input or
 * scrolling state is stored here.
 */
typedef struct libliui_ui_scrollbar_geometry {
    uint32_t struct_size; /* sizeof(libliui_ui_scrollbar_geometry) */
    libliui_rect track;
    libliui_rect thumb;
    float value;
    float extent;
    float thumb_size; /* long-axis thumb length before cross-axis inset */
    float travel;     /* track long axis minus thumb_size */
} libliui_ui_scrollbar_geometry;

/*
 * Stateless hit result. hit testing uses the full track rectangle; part is
 * THUMB when the pointer lies on the thumb's long-axis interval. grab is the
 * long-axis offset from the thumb start (half the thumb size for a track
 * click), suitable for passing to libliui_ui_scrollbar_drag_value. value is
 * the normalized value at the pointer (the current value for THUMB/NONE,
 * or the click-to-track value for TRACK).
 */
typedef struct libliui_ui_scrollbar_hit_info {
    uint32_t struct_size; /* sizeof(libliui_ui_scrollbar_hit_info) */
    uint32_t part;        /* libliui_ui_scrollbar_part */
    float grab;
    float value;
} libliui_ui_scrollbar_hit_info;

LIBLIUI_UI_API libliui_result
libliui_ui_scrollbar_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_scrollbar_desc *desc,
                             float *out_width,
                             float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_scrollbar_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_scrollbar_desc *desc,
                          libliui_rect rect);

LIBLIUI_UI_API libliui_result
libliui_ui_scrollbar_layout(const libliui_ui_scrollbar_desc *desc,
                            libliui_rect rect,
                            libliui_ui_scrollbar_geometry *out_geometry);

LIBLIUI_UI_API libliui_result
libliui_ui_scrollbar_hit(const libliui_ui_scrollbar_desc *desc,
                         libliui_rect rect, float x, float y,
                         libliui_ui_scrollbar_hit_info *out_hit);

/*
 * Computes the normalized value for a drag with a previously reported grab
 * offset. x/y use the same coordinate space as libliui_ui_scrollbar_hit.
 * The caller owns drag state and any mapping from normalized value to its
 * own scroll range. If the scrollbar has no travel, the current clamped
 * value is returned.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_scrollbar_drag_value(const libliui_ui_scrollbar_desc *desc,
                                libliui_rect rect, float grab,
                                float x, float y, float *out_value);

#ifdef __cplusplus
}
#endif
