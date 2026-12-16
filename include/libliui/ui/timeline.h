#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_timeline_item_flag {
    LIBLIUI_UI_TIMELINE_ITEM_NONE = 0,
    LIBLIUI_UI_TIMELINE_ITEM_ACTIVE = 1u << 0,
    LIBLIUI_UI_TIMELINE_ITEM_DISABLED = 1u << 1
} libliui_ui_timeline_item_flag;

/*
 * Draw-only vertical timeline. times/titles/bodies and their lengths are
 * parallel caller-owned UTF-8 arrays; title must be non-empty, time and body
 * may be empty. flags is a parallel active/disabled bitmask. width <= 0 uses
 * 360 px. Text uses explicit newlines and is not wrapped.
 */
typedef struct libliui_ui_timeline_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_timeline_desc) */
    const char *const *times;
    const uint32_t *time_lengths;
    const char *const *titles;
    const uint32_t *title_lengths;
    const char *const *bodies;
    const uint32_t *body_lengths;
    const uint32_t *flags;
    uint32_t item_count;
    float width;
} libliui_ui_timeline_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_timeline_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_timeline_desc *desc,
                            float *out_width,
                            float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_timeline_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_timeline_desc *desc,
                         libliui_rect rect);

#ifdef __cplusplus
}
#endif
