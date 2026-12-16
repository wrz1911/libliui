#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_tree_item_flag {
    LIBLIUI_UI_TREE_ITEM_NONE = 0,
    LIBLIUI_UI_TREE_ITEM_SELECTED = 1u << 0,
    LIBLIUI_UI_TREE_ITEM_DISABLED = 1u << 1,
    LIBLIUI_UI_TREE_ITEM_HAS_CHILDREN = 1u << 2,
    LIBLIUI_UI_TREE_ITEM_EXPANDED = 1u << 3
} libliui_ui_tree_item_flag;

/*
 * Draw-only flattened tree. labels/details/icons/flags and depths are
 * parallel caller-owned arrays; the caller supplies only visible rows.
 * depth is 0..8. Labels must be non-empty; details/icons may be empty.
 * hovered/focused accept -1 for none.
 */
typedef struct libliui_ui_tree_view_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_tree_view_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    const char *const *details;
    const uint32_t *detail_lengths;
    const char *const *icons;
    const uint32_t *icon_lengths;
    const uint32_t *depths;
    const uint32_t *flags;
    uint32_t item_count;
    int32_t hovered;
    int32_t focused;
} libliui_ui_tree_view_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_tree_view_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_tree_view_desc *desc,
                             float *out_width,
                             float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_tree_view_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_tree_view_desc *desc,
                          libliui_rect rect);

#ifdef __cplusplus
}
#endif
