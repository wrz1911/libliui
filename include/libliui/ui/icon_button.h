#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_icon_button_state {
    LIBLIUI_UI_ICON_BUTTON_STATE_NONE = 0,
    LIBLIUI_UI_ICON_BUTTON_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_ICON_BUTTON_STATE_PRESSED = 1u << 1,
    LIBLIUI_UI_ICON_BUTTON_STATE_FOCUSED = 1u << 2,
    LIBLIUI_UI_ICON_BUTTON_STATE_DISABLED = 1u << 3
} libliui_ui_icon_button_state;

/*
 * Draw-only icon-only button. size <= 0 uses 36 px and icon_size <= 0 uses
 * 18 px. active is a toggle/selected emphasis, not a pressed state. No label,
 * tooltip, click handling or accessibility semantics.
 */
typedef struct libliui_ui_icon_button_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_icon_button_desc) */
    const char *icon;
    uint32_t icon_length;
    uint32_t state; /* bitmask of libliui_ui_icon_button_state */
    bool active;
    float size;
    float icon_size;
} libliui_ui_icon_button_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_icon_button_measure(const libliui_ui_canvas *canvas,
                               const libliui_ui_icon_button_desc *desc,
                               float *out_width,
                               float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_icon_button_draw(const libliui_ui_canvas *canvas,
                            const libliui_ui_icon_button_desc *desc,
                            libliui_rect rect);

#ifdef __cplusplus
}
#endif
