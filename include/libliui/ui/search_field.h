#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_search_field_state {
    LIBLIUI_UI_SEARCH_FIELD_STATE_NONE = 0,
    LIBLIUI_UI_SEARCH_FIELD_STATE_HOVERED = 1u << 0,
    LIBLIUI_UI_SEARCH_FIELD_STATE_FOCUSED = 1u << 1,
    LIBLIUI_UI_SEARCH_FIELD_STATE_DISABLED = 1u << 2
} libliui_ui_search_field_state;

/*
 * Draw-only search field: search icon, single-line value/placeholder and a
 * clear icon while value is non-empty. width <= 0 uses 240 px and height is
 * 40 px. No editing, clear or submit events.
 */
typedef struct libliui_ui_search_field_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_search_field_desc) */
    const char *value;
    uint32_t value_length;
    const char *placeholder;
    uint32_t placeholder_length;
    uint32_t state; /* bitmask of libliui_ui_search_field_state */
    float width;
} libliui_ui_search_field_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_search_field_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_search_field_desc *desc,
                                float *out_width,
                                float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_search_field_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_search_field_desc *desc,
                             libliui_rect rect);

#ifdef __cplusplus
}
#endif
