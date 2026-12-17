#pragma once

#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_button_kind {
    LIBLIUI_UI_BUTTON_PRIMARY = 0,
    LIBLIUI_UI_BUTTON_SECONDARY,
    LIBLIUI_UI_BUTTON_GHOST,
    LIBLIUI_UI_BUTTON_TONAL,
    LIBLIUI_UI_BUTTON_DANGER
} libliui_ui_button_kind;

typedef enum libliui_ui_button_state {
    LIBLIUI_UI_BUTTON_STATE_NONE = 0,
    LIBLIUI_UI_BUTTON_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_BUTTON_STATE_PRESSED = 1u << 1,
    LIBLIUI_UI_BUTTON_STATE_FOCUSED = 1u << 2,
    LIBLIUI_UI_BUTTON_STATE_DISABLED = 1u << 3
} libliui_ui_button_state;

/*
 * A drawing/measurement description for one button. Label/icon point to
 * caller-owned UTF-8; height <= 0 selects the 40 px large control height.
 */
typedef struct libliui_ui_button_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_button_desc) */
    const char *label;
    uint32_t label_length;
    const char *icon;
    uint32_t icon_length;
    uint32_t kind;  /* libliui_ui_button_kind */
    uint32_t state; /* bitmask of libliui_ui_button_state */
    float height;
} libliui_ui_button_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_button_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_button_desc *desc,
                          float *out_width,
                          float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_button_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_button_desc *desc,
                       libliui_rect rect);

#ifdef __cplusplus
}
#endif
