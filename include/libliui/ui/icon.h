#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only icon control. name must be a non-empty built-in icon name; size
 * <= 0 uses 20 px and color is a libliui_ui_theme_color_token.
 */
typedef struct libliui_ui_icon_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_icon_desc) */
    const char *name;
    uint32_t name_length;
    uint32_t color;
    float size;
} libliui_ui_icon_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_icon_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_icon_desc *desc,
                        float *out_width,
                        float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_icon_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_icon_desc *desc,
                     libliui_rect rect);

#ifdef __cplusplus
}
#endif
