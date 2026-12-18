#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/text_layout.h"
#include "libliui/ui/export.h"
#include "libliui/ui/text_edit.h"
#include "libliui/ui/theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_ui_text_layout libliui_ui_text_layout;

typedef struct libliui_ui_text_layout_metrics {
    uint32_t struct_size; /* sizeof(libliui_ui_text_layout_metrics) */
    float width;
    float height;
    uint32_t line_count;
} libliui_ui_text_layout_metrics;

typedef void (LIBLIUI_CALL *libliui_ui_text_layout_rect_fn)(
    void *userdata, libliui_rect rect);

/*
 * Offscreen visual layout for a public TextEdit state. The layout borrows the
 * immutable theme, owns an offscreen shaping context, and never mutates the
 * edit or draws. It lays out the edit's text with explicit newlines, soft
 * wrapping and the active IME preedit spliced at the cursor. All geometry is
 * relative to the layout's top-left; callers add their own scroll offset.
 *
 * role is libliui_ui_text_role and max_width must be finite and > 0. Geometry
 * uses base-text UTF-8 byte offsets. A point inside the preedit maps to the
 * preedit insertion cursor; selection rectangles exclude preedit-only text.
 * Affinity values are libliui_core_text_affinity.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_text_layout_create(const libliui_ui_theme *theme,
                              libliui_ui_text_layout **out_layout);
LIBLIUI_UI_API void
libliui_ui_text_layout_destroy(libliui_ui_text_layout *layout);
LIBLIUI_UI_API libliui_result
libliui_ui_text_layout_measure(
    const libliui_ui_text_layout *layout,
    const libliui_ui_text_edit *edit, uint32_t role, float max_width,
    libliui_ui_text_layout_metrics *out_metrics);
LIBLIUI_UI_API libliui_result
libliui_ui_text_layout_caret(const libliui_ui_text_layout *layout,
                             const libliui_ui_text_edit *edit,
                             uint32_t role, float max_width,
                             uint32_t affinity, libliui_rect *out_rect);
LIBLIUI_UI_API libliui_result
libliui_ui_text_layout_selection(
    const libliui_ui_text_layout *layout,
    const libliui_ui_text_edit *edit, uint32_t role, float max_width,
    libliui_ui_text_layout_rect_fn on_rect, void *userdata);
/*
 * Hit-tests a point relative to the layout's top-left. out_hit is true only
 * inside a laid-out line; out_byte_offset is then in base-text bytes and
 * out_affinity selects the nearer visual caret side.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_text_layout_position_at(
    const libliui_ui_text_layout *layout,
    const libliui_ui_text_edit *edit, uint32_t role, float max_width,
    float x, float y, bool *out_hit, uint32_t *out_byte_offset,
    uint32_t *out_affinity);

#ifdef __cplusplus
}
#endif
