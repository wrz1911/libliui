#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_rating_state {
    LIBLIUI_UI_RATING_STATE_NONE = 0,
    LIBLIUI_UI_RATING_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_RATING_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_RATING_STATE_DISABLED = 1u << 2
} libliui_ui_rating_state;

/*
 * Draw-only star rating. maximum is 1..10, value is clamped to maximum, and
 * size <= 0 uses 24 px. Filled stars use ACCENT, empty stars use TEXT_DIM,
 * disabled stars use FAINT. No click or keyboard handling.
 */
typedef struct libliui_ui_rating_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_rating_desc) */
    uint32_t value;
    uint32_t maximum;
    float size;
    uint32_t state; /* bitmask of libliui_ui_rating_state */
} libliui_ui_rating_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_rating_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_rating_desc *desc,
                          float *out_width,
                          float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_rating_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_rating_desc *desc,
                       libliui_rect rect);

#ifdef __cplusplus
}
#endif
