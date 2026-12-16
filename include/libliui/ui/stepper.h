#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only horizontal stepper. labels/label_lengths are parallel UTF-8
 * arrays; step_count >= 1 and current < step_count. Steps before current are
 * completed, current is active, later steps are upcoming. No click, hover or
 * disabled semantics; labels may contain explicit newlines.
 */
typedef struct libliui_ui_stepper_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_stepper_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    uint32_t step_count;
    uint32_t current;
} libliui_ui_stepper_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_stepper_measure(const libliui_ui_canvas *canvas,
                           const libliui_ui_stepper_desc *desc,
                           float *out_width,
                           float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_stepper_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_stepper_desc *desc,
                        libliui_rect rect);

#ifdef __cplusplus
}
#endif
