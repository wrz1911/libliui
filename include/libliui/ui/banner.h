#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_banner_tone {
    LIBLIUI_UI_BANNER_TONE_NEUTRAL = 0,
    LIBLIUI_UI_BANNER_TONE_ACCENT = 1,
    LIBLIUI_UI_BANNER_TONE_DANGER = 2
} libliui_ui_banner_tone;

/*
 * Draw-only inline banner card: optional title and message (at least one
 * non-empty), optional icon (defaults to info), and a 360 px measurement
 * width. Text uses explicit newlines and is not wrapped. No action/button,
 * dismissal, or event semantics.
 */
typedef struct libliui_ui_banner_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_banner_desc) */
    const char *title;
    uint32_t title_length;
    const char *message;
    uint32_t message_length;
    const char *icon;
    uint32_t icon_length;
    uint32_t tone; /* libliui_ui_banner_tone */
} libliui_ui_banner_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_banner_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_banner_desc *desc,
                          float *out_width,
                          float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_banner_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_banner_desc *desc,
                       libliui_rect rect);

#ifdef __cplusplus
}
#endif
