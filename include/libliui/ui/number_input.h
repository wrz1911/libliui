#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_number_input_state {
    LIBLIUI_UI_NUMBER_INPUT_STATE_NONE = 0,
    LIBLIUI_UI_NUMBER_INPUT_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_NUMBER_INPUT_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_NUMBER_INPUT_STATE_DISABLED = 1u << 2
} libliui_ui_number_input_state;

/*
 * Draw-only numeric input: decrement button, formatted value and increment
 * button. minimum/maximum/value must be finite and value must be within
 * bounds; decimals is 0..9. hovered_button/focused_button accept -1 (none),
 * 0 (decrement) or 1 (increment). width <= 0 uses 160 px. No text editing or
 * step events.
 */
typedef struct libliui_ui_number_input_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_number_input_desc) */
    double value;
    double minimum;
    double maximum;
    double step;
    uint32_t decimals;
    const char *suffix;
    uint32_t suffix_length;
    uint32_t state; /* bitmask of libliui_ui_number_input_state */
    int32_t hovered_button;
    int32_t focused_button;
    float width;
} libliui_ui_number_input_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_number_input_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_number_input_desc *desc,
                                float *out_width,
                                float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_number_input_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_number_input_desc *desc,
                             libliui_rect rect);

#ifdef __cplusplus
}
#endif
