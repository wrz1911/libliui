#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_splitter_orientation {
    LIBLIUI_UI_SPLITTER_HORIZONTAL = 0,
    LIBLIUI_UI_SPLITTER_VERTICAL
} libliui_ui_splitter_orientation;

typedef enum libliui_ui_splitter_state {
    LIBLIUI_UI_SPLITTER_STATE_NONE = 0,
    LIBLIUI_UI_SPLITTER_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_SPLITTER_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_SPLITTER_STATE_DRAGGING = 1u << 2
} libliui_ui_splitter_state;

/*
 * Draw-only splitter handle. orientation HORIZONTAL puts the two panes side
 * by side (vertical divider). ratio is the first pane's share of the space
 * after reserving thickness; thickness <= 0 uses 8 logical pixels. The
 * application owns drag state and updates ratio; the library only provides
 * geometry, handle painting and hit testing.
 */
typedef struct libliui_ui_splitter_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_splitter_desc) */
    uint32_t orientation;
    uint32_t state;
    float ratio;
    float thickness;
} libliui_ui_splitter_desc;

typedef struct libliui_ui_splitter_geometry {
    uint32_t struct_size; /* sizeof(libliui_ui_splitter_geometry) */
    libliui_rect first;
    libliui_rect second;
    libliui_rect handle;
} libliui_ui_splitter_geometry;

LIBLIUI_UI_API libliui_result
libliui_ui_splitter_layout(const libliui_ui_splitter_desc *desc,
                           libliui_rect rect,
                           libliui_ui_splitter_geometry *out_geometry);

LIBLIUI_UI_API libliui_result
libliui_ui_splitter_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_splitter_desc *desc,
                         libliui_rect rect);

LIBLIUI_UI_API libliui_result
libliui_ui_splitter_hit(const libliui_ui_splitter_desc *desc,
                        libliui_rect rect, float x, float y, bool *out_hit);

/*
 * Computes the ratio that would put the handle centre under the pointer;
 * result is clamped to [0, 1]. The application applies it while dragging.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_splitter_drag_ratio(const libliui_ui_splitter_desc *desc,
                               libliui_rect rect, float x, float y,
                               float *out_ratio);

#ifdef __cplusplus
}
#endif
