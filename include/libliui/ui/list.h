#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_list_item_flag {
    LIBLIUI_UI_LIST_ITEM_NONE = 0,
    LIBLIUI_UI_LIST_ITEM_SELECTED = 1u << 0,
    LIBLIUI_UI_LIST_ITEM_DISABLED = 1u << 1
} libliui_ui_list_item_flag;

/*
 * Draw-only list panel. labels/details/icons are parallel caller-owned UTF-8
 * arrays; flags is a parallel bitmask array. Labels must be non-empty;
 * details/icons may be empty. hovered/focused accept -1 for none.
 */
typedef struct libliui_ui_list_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_list_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    const char *const *details;
    const uint32_t *detail_lengths;
    const char *const *icons;
    const uint32_t *icon_lengths;
    const uint32_t *flags;
    uint32_t item_count;
    int32_t hovered;
    int32_t focused;
} libliui_ui_list_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_list_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_list_desc *desc,
                        float *out_width,
                        float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_list_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_list_desc *desc,
                     libliui_rect rect);

/*
 * Hit-tests a row of the draw-only list. out_index is the row index, or -1
 * when out_hit is false. The geometry matches the fixed 48 px row layout and
 * 8 px panel padding used by libliui_ui_list_draw.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_list_item_at(const libliui_ui_list_desc *desc, libliui_rect rect,
                        float x, float y, bool *out_hit,
                        int32_t *out_index);

#ifdef __cplusplus
}
#endif
