#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_text_field_state {
    LIBLIUI_UI_TEXT_FIELD_STATE_NONE = 0,
    LIBLIUI_UI_TEXT_FIELD_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_TEXT_FIELD_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_TEXT_FIELD_STATE_DISABLED = 1u << 2
} libliui_ui_text_field_state;

/*
 * Drawing/measurement description for a single-line text field. Strings are
 * caller-owned UTF-8; height <= 0 selects the 40 px large control height.
 * secret masks non-empty values as bullets.
 */
typedef struct libliui_ui_text_field_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_text_field_desc) */
    const char *value;
    uint32_t value_length;
    const char *placeholder;
    uint32_t placeholder_length;
    const char *icon;
    uint32_t icon_length;
    const char *shortcut;
    uint32_t shortcut_length;
    uint32_t state; /* bitmask of libliui_ui_text_field_state */
    bool secret;
    float height;
} libliui_ui_text_field_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_text_field_measure(const libliui_ui_canvas *canvas,
                              const libliui_ui_text_field_desc *desc,
                              float *out_width,
                              float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_text_field_draw(const libliui_ui_canvas *canvas,
                           const libliui_ui_text_field_desc *desc,
                           libliui_rect rect);

#ifdef __cplusplus
}
#endif
