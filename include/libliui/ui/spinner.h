#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Theme-aware spinner arc. phase selects the start angle (0..1); the caller
 * may advance it over time or leave it static.
 */
typedef struct libliui_ui_spinner_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_spinner_desc) */
    uint32_t color;       /* libliui_ui_theme_color_token */
    float thickness;
    float phase;
} libliui_ui_spinner_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_spinner_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_spinner_desc *desc,
                        libliui_rect rect);

#ifdef __cplusplus
}
#endif
