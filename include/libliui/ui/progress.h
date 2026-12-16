#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_progress_state {
    LIBLIUI_UI_PROGRESS_STATE_NONE = 0,
    LIBLIUI_UI_PROGRESS_STATE_DISABLED = 1u << 0
} libliui_ui_progress_state;

/*
 * Draw-only determinate progress bar. value is clamped to [0, 1]; width <= 0
 * uses 240 and height <= 0 uses 8. No indeterminate animation or input
 * semantics is provided.
 */
typedef struct libliui_ui_progress_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_progress_desc) */
    uint32_t state;
    float value;
    float width;
    float height;
} libliui_ui_progress_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_progress_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_progress_desc *desc,
                            float *out_width,
                            float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_progress_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_progress_desc *desc,
                         libliui_rect rect);

#ifdef __cplusplus
}
#endif
