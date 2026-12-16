#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_radio_state {
    LIBLIUI_UI_RADIO_STATE_NONE = 0,
    LIBLIUI_UI_RADIO_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_RADIO_STATE_PRESSED = 1u << 1,
    LIBLIUI_UI_RADIO_STATE_FOCUSED = 1u << 2,
    LIBLIUI_UI_RADIO_STATE_DISABLED = 1u << 3
} libliui_ui_radio_state;

/*
 * Draw-only radio control: 18 px circle (filled accent with an inner dot when
 * checked) and optional label. height <= 0 uses 28 px. Selection behavior and
 * group exclusivity are caller-owned.
 */
typedef struct libliui_ui_radio_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_radio_desc) */
    const char *label;
    uint32_t label_length;
    uint32_t state; /* bitmask of libliui_ui_radio_state */
    bool checked;
    float height;
} libliui_ui_radio_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_radio_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_radio_desc *desc,
                         float *out_width,
                         float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_radio_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_radio_desc *desc,
                      libliui_rect rect);

#ifdef __cplusplus
}
#endif
