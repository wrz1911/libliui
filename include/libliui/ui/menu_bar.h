#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_menu_bar_item_flag {
    LIBLIUI_UI_MENU_BAR_ITEM_NONE = 0,
    LIBLIUI_UI_MENU_BAR_ITEM_DISABLED = 1u << 0
} libliui_ui_menu_bar_item_flag;

/*
 * Draw-only horizontal menu bar. labels and flags are parallel caller-owned
 * arrays; labels must be non-empty. selected marks an open menu; hovered and
 * focused accept -1 for none. No menu opening or selection events.
 */
typedef struct libliui_ui_menu_bar_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_menu_bar_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    const uint32_t *flags;
    uint32_t item_count;
    int32_t selected;
    int32_t hovered;
    int32_t focused;
} libliui_ui_menu_bar_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_menu_bar_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_menu_bar_desc *desc,
                            float *out_width,
                            float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_menu_bar_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_menu_bar_desc *desc,
                         libliui_rect rect);

#ifdef __cplusplus
}
#endif
