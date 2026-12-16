#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_tabs_state {
    LIBLIUI_UI_TABS_STATE_NONE = 0,
    LIBLIUI_UI_TABS_STATE_FOCUSED = 1u << 0,
    LIBLIUI_UI_TABS_STATE_DISABLED = 1u << 1
} libliui_ui_tabs_state;

/*
 * Drawing/measurement description for a tab bar. labels/label_lengths are
 * parallel caller-owned arrays of UTF-8 pointers and lengths; selected and
 * hovered are -1 for none. height <= 0 selects the 40 px large height.
 */
typedef struct libliui_ui_tabs_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_tabs_desc) */
    const char *const *labels;
    const uint32_t *label_lengths;
    uint32_t tab_count;
    int32_t selected;
    int32_t hovered;
    uint32_t state; /* bitmask of libliui_ui_tabs_state */
    float height;
} libliui_ui_tabs_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_tabs_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_tabs_desc *desc,
                        float *out_width,
                        float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_tabs_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_tabs_desc *desc,
                     libliui_rect rect);

#ifdef __cplusplus
}
#endif
