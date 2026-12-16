#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Static placeholder fill. The internal shader-driven sheen is intentionally
 * not exposed; applications may animate the placeholder themselves.
 */
typedef struct libliui_ui_skeleton_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_skeleton_desc) */
    uint32_t color;       /* libliui_ui_theme_color_token */
    float radius;
} libliui_ui_skeleton_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_skeleton_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_skeleton_desc *desc,
                         libliui_rect rect);

#ifdef __cplusplus
}
#endif
