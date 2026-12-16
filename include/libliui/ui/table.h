#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only table. headers/header_lengths and cells/cell_lengths are row-major
 * caller-owned arrays; column_widths has column_count entries. headers may be
 * NULL (within the paired arrays) to omit the header row. hovered_row,
 * focused_row and selected_row accept -1 for none. Cell text is clipped to
 * its column; there is no sorting, editing or scrolling.
 */
typedef struct libliui_ui_table_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_table_desc) */
    const char *const *headers;
    const uint32_t *header_lengths;
    uint32_t column_count;
    const float *column_widths;
    const char *const *cells;
    const uint32_t *cell_lengths;
    uint32_t row_count;
    int32_t hovered_row;
    int32_t focused_row;
    int32_t selected_row;
} libliui_ui_table_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_table_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_table_desc *desc,
                         float *out_width,
                         float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_table_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_table_desc *desc,
                      libliui_rect rect);

#ifdef __cplusplus
}
#endif
