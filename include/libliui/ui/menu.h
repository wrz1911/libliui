#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_menu_item_flag {
    LIBLIUI_UI_MENU_ITEM_NONE = 0,
    LIBLIUI_UI_MENU_ITEM_DISABLED = 1u << 0,
    LIBLIUI_UI_MENU_ITEM_CHECKED = 1u << 1,
    LIBLIUI_UI_MENU_ITEM_DANGER = 1u << 2,
    LIBLIUI_UI_MENU_ITEM_SEPARATOR = 1u << 3
} libliui_ui_menu_item_flag;

/*
 * Draw-only menu items. labels/icons are parallel caller-owned arrays of UTF-8
 * pointers and lengths; flags is a parallel bitmask array. hovered/focused
 * accept -1 for none. Separators use the SEPARATOR flag and ignore label/icon.
 */
typedef struct libliui_ui_menu_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_menu_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    const char *const *icons;
    const uint32_t *icon_lengths;
    const uint32_t *flags;
    uint32_t item_count;
    int32_t hovered;
    int32_t focused;
} libliui_ui_menu_desc;

/*
 * Stateless item geometry and hit testing matching menu_draw's flat layout:
 * 6px inner padding, 34px item rows and 9px separator bands. item_rect
 * returns the band for any index; item_at reports only selectable
 * non-separator rows. Menu positioning remains caller-side; use
 * libliui_ui_layout_place_floating with the measured menu size. No open,
 * focus, hover or dismissal state is stored here.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_menu_item_rect(const libliui_ui_menu_desc *desc,
                          libliui_rect rect, uint32_t index,
                          libliui_rect *out_rect);

LIBLIUI_UI_API libliui_result
libliui_ui_menu_item_at(const libliui_ui_menu_desc *desc,
                        libliui_rect rect, float x, float y,
                        bool *out_hit, int32_t *out_index);

LIBLIUI_UI_API libliui_result
libliui_ui_menu_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_menu_desc *desc,
                        float *out_width,
                        float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_menu_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_menu_desc *desc,
                     libliui_rect rect);

#ifdef __cplusplus
}
#endif
