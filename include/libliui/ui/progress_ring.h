#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_progress_ring_state {
    LIBLIUI_UI_PROGRESS_RING_STATE_NONE = 0,
    LIBLIUI_UI_PROGRESS_RING_STATE_DISABLED = 1u << 0
} libliui_ui_progress_ring_state;

/*
 * Draw-only determinate ring progress. value is clamped to [0, 1]; size <= 0
 * uses 64 px and thickness <= 0 uses 4 px. Thickness must not exceed half the
 * size. The foreground starts at 12 o'clock and sweeps clockwise.
 */
typedef struct libliui_ui_progress_ring_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_progress_ring_desc) */
    float value;
    float size;
    float thickness;
    uint32_t state; /* bitmask of libliui_ui_progress_ring_state */
} libliui_ui_progress_ring_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_progress_ring_measure(const libliui_ui_canvas *canvas,
                                 const libliui_ui_progress_ring_desc *desc,
                                 float *out_width,
                                 float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_progress_ring_draw(const libliui_ui_canvas *canvas,
                              const libliui_ui_progress_ring_desc *desc,
                              libliui_rect rect);

#ifdef __cplusplus
}
#endif
