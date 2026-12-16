#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_link_state {
    LIBLIUI_UI_LINK_STATE_NONE = 0,
    LIBLIUI_UI_LINK_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_LINK_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_LINK_STATE_DISABLED = 1u << 2
} libliui_ui_link_state;

/*
 * Drawing/measurement description for a link. label is caller-owned UTF-8 and
 * must be non-empty; role/color select the theme text role and color token.
 * height is the text line height, not a control height.
 */
typedef struct libliui_ui_link_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_link_desc) */
    const char *label;
    uint32_t label_length;
    uint32_t role;  /* libliui_ui_text_role */
    uint32_t color; /* libliui_ui_theme_color_token */
    uint32_t state; /* bitmask of libliui_ui_link_state */
} libliui_ui_link_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_link_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_link_desc *desc,
                        float *out_width,
                        float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_link_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_link_desc *desc,
                     libliui_rect rect);

#ifdef __cplusplus
}
#endif
