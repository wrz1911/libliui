#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * One pillar column: label (for example 年柱) and two stacked characters
 * (for example 甲子). Both are NUL-terminated UTF-8 fixed-size buffers.
 */
typedef struct libliui_ui_pillar {
    uint32_t struct_size; /* sizeof(libliui_ui_pillar) */
    char label[16];
    char characters[32];
    /*
     * Optional appended fields: theme color tokens per character; 0 = default
     * text. Older structs with struct_size before colors still draw with the
     * default text color.
     */
    uint32_t colors[2];
} libliui_ui_pillar;

/*
 * Draw-only pillar strip for 1..5 pillars. The canonical use is four
 * pillars (year/month/day/hour) or five pillars adding the ke pillar.
 */
typedef struct libliui_ui_pillar_strip_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_pillar_strip_desc) */
    const libliui_ui_pillar *pillars;
    uint32_t pillar_count;
} libliui_ui_pillar_strip_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_pillar_strip_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_pillar_strip_desc *desc,
                                float *out_width,
                                float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_pillar_strip_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_pillar_strip_desc *desc,
                             libliui_rect rect);

#ifdef __cplusplus
}
#endif
