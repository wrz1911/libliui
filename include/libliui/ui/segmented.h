#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_segmented_state {
    LIBLIUI_UI_SEGMENTED_STATE_NONE = 0,
    LIBLIUI_UI_SEGMENTED_STATE_FOCUSED = 1u << 0,
    LIBLIUI_UI_SEGMENTED_STATE_DISABLED = 1u << 1
} libliui_ui_segmented_state;

/*
 * Drawing/measurement description for a segmented control. labels and
 * label_lengths are parallel caller-owned arrays of UTF-8 pointers/lengths;
 * selected/hovered accept -1 for none. height <= 0 selects 34 px.
 * proportional selects content-proportional cells instead of equal cells.
 */
typedef struct libliui_ui_segmented_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_segmented_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    uint32_t segment_count;
    int32_t selected;
    int32_t hovered;
    uint32_t state; /* bitmask of libliui_ui_segmented_state */
    bool proportional;
    float height;
} libliui_ui_segmented_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_segmented_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_segmented_desc *desc,
                             float *out_width,
                             float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_segmented_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_segmented_desc *desc,
                          libliui_rect rect);

#ifdef __cplusplus
}
#endif
