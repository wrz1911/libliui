#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_chip_state {
    LIBLIUI_UI_CHIP_STATE_NONE = 0,
    LIBLIUI_UI_CHIP_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_CHIP_STATE_PRESSED = 1u << 1,
    LIBLIUI_UI_CHIP_STATE_FOCUSED = 1u << 2,
    LIBLIUI_UI_CHIP_STATE_DISABLED = 1u << 3
} libliui_ui_chip_state;

/*
 * Drawing/measurement description for a chip. label/icon/lead point to
 * caller-owned UTF-8; height <= 0 selects the 34 px medium control height.
 */
typedef struct libliui_ui_chip_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_chip_desc) */
    const char *label;
    uint32_t label_length;
    const char *icon;
    uint32_t icon_length;
    const char *lead;
    uint32_t lead_length;
    uint32_t state; /* bitmask of libliui_ui_chip_state */
    bool selected;
    float height;
} libliui_ui_chip_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_chip_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_chip_desc *desc,
                        float *out_width,
                        float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_chip_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_chip_desc *desc,
                     libliui_rect rect);

#ifdef __cplusplus
}
#endif
