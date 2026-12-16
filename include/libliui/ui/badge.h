#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_badge_tone {
    LIBLIUI_UI_BADGE_TONE_NEUTRAL = 0,
    LIBLIUI_UI_BADGE_TONE_ACCENT = 1,
    LIBLIUI_UI_BADGE_TONE_DANGER = 2
} libliui_ui_badge_tone;

/*
 * Draw-only pill badge. label must be non-empty single-line UTF-8; height is
 * fixed at 20 px and width is label width + 16 px.
 */
typedef struct libliui_ui_badge_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_badge_desc) */
    const char *label;
    uint32_t label_length;
    uint32_t tone; /* libliui_ui_badge_tone */
} libliui_ui_badge_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_badge_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_badge_desc *desc,
                         float *out_width,
                         float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_badge_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_badge_desc *desc,
                      libliui_rect rect);

#ifdef __cplusplus
}
#endif
