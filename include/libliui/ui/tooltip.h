#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only tooltip bubble. Text is caller-owned UTF-8 and must be non-empty;
 * placement, delay, fade and safe-area logic remain the caller's job.
 */
typedef struct libliui_ui_tooltip_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_tooltip_desc) */
    const char *text;
    uint32_t text_length;
} libliui_ui_tooltip_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_tooltip_measure(const libliui_ui_canvas *canvas,
                           const libliui_ui_tooltip_desc *desc,
                           float *out_width,
                           float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_tooltip_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_tooltip_desc *desc,
                        libliui_rect rect);

#ifdef __cplusplus
}
#endif
