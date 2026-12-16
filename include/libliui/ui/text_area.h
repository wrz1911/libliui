#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_text_area_state {
    LIBLIUI_UI_TEXT_AREA_STATE_NONE = 0,
    LIBLIUI_UI_TEXT_AREA_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_TEXT_AREA_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_TEXT_AREA_STATE_DISABLED = 1u << 2
} libliui_ui_text_area_state;

/*
 * Draw-only multiline text area. value/placeholder are caller-owned UTF-8 and
 * use explicit newlines; text is not automatically wrapped. width <= 0
 * selects a 240 px measure width. Drawing clips lines to rect.
 */
typedef struct libliui_ui_text_area_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_text_area_desc) */
    const char *value;
    uint32_t value_length;
    const char *placeholder;
    uint32_t placeholder_length;
    uint32_t state; /* bitmask of libliui_ui_text_area_state */
    float width;
} libliui_ui_text_area_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_text_area_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_text_area_desc *desc,
                             float *out_width,
                             float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_text_area_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_text_area_desc *desc,
                          libliui_rect rect);

#ifdef __cplusplus
}
#endif
