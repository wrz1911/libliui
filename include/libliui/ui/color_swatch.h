#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_color_swatch_state {
    LIBLIUI_UI_COLOR_SWATCH_STATE_NONE = 0,
    LIBLIUI_UI_COLOR_SWATCH_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_COLOR_SWATCH_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_COLOR_SWATCH_STATE_DISABLED = 1u << 2
} libliui_ui_color_swatch_state;

/*
 * Draw-only color swatch with a rounded fill and theme-colored border.
 * color components are clamped to [0, 1]; size <= 0 uses 32 px. selected
 * adds an accent border. No color picking or click handling.
 */
typedef struct libliui_ui_color_swatch_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_color_swatch_desc) */
    libliui_color color;
    uint32_t state; /* bitmask of libliui_ui_color_swatch_state */
    bool selected;
    float size;
} libliui_ui_color_swatch_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_color_swatch_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_color_swatch_desc *desc, float *out_width,
    float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_color_swatch_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_color_swatch_desc *desc,
                             libliui_rect rect);

#ifdef __cplusplus
}
#endif
