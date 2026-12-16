#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_avatar_tone {
    LIBLIUI_UI_AVATAR_TONE_NEUTRAL = 0,
    LIBLIUI_UI_AVATAR_TONE_ACCENT = 1,
    LIBLIUI_UI_AVATAR_TONE_DANGER = 2
} libliui_ui_avatar_tone;

/*
 * Draw-only circular avatar with a short centered label (normally initials).
 * label must be non-empty; size <= 0 uses 32 px. Draw rect should be square.
 * The label is clipped to the draw rect; no image/status semantics.
 */
typedef struct libliui_ui_avatar_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_avatar_desc) */
    const char *label;
    uint32_t label_length;
    uint32_t tone; /* libliui_ui_avatar_tone */
    float size;
} libliui_ui_avatar_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_avatar_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_avatar_desc *desc,
                          float *out_width,
                          float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_avatar_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_avatar_desc *desc,
                       libliui_rect rect);

#ifdef __cplusplus
}
#endif
