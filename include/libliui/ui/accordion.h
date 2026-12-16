#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_accordion_section_flag {
    LIBLIUI_UI_ACCORDION_SECTION_NONE = 0,
    LIBLIUI_UI_ACCORDION_SECTION_EXPANDED = 1u << 0,
    LIBLIUI_UI_ACCORDION_SECTION_DISABLED = 1u << 1
} libliui_ui_accordion_section_flag;

/*
 * Draw-only accordion. labels/bodies and their lengths are parallel
 * caller-owned UTF-8 arrays; flags is a parallel bitmask array. label must be
 * non-empty, body may be empty. hovered/focused accept -1 for none. width <= 0
 * uses 360 px. Body text uses explicit newlines and is not wrapped.
 */
typedef struct libliui_ui_accordion_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_accordion_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    const char *const *bodies;
    const uint32_t *body_lengths;
    const uint32_t *flags;
    uint32_t section_count;
    int32_t hovered;
    int32_t focused;
    float width;
} libliui_ui_accordion_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_accordion_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_accordion_desc *desc,
                             float *out_width,
                             float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_accordion_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_accordion_desc *desc,
                          libliui_rect rect);

#ifdef __cplusplus
}
#endif
