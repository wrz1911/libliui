#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/document.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LIBLIUI_UI_DOCUMENT_TABLE_CELL_SELECTED (1u << 0)
/* With STRETCH, column_widths are positive weights distributed over
 * available_width instead of fixed logical-pixel widths. */
#define LIBLIUI_UI_DOCUMENT_TABLE_STRETCH (1u << 0)

typedef enum libliui_ui_document_table_alignment {
    LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_DEFAULT = 0,
    LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_LEFT = 1,
    LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER = 2,
    LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT = 3
} libliui_ui_document_table_alignment;

/*
 * Draw-only rich table. Cells are row-major document descriptors; each cell
 * wraps in its column minus pad_x, and row heights are the tallest cell plus
 * pad_y. Column widths and cell descriptors are borrowed for the call.
 * cell_flags and the whole-cell link arrays are optional.
 */
typedef struct libliui_ui_document_table_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_document_table_desc) */
    uint32_t row_count;
    uint32_t column_count;
    const libliui_ui_document_desc *cells; /* row_count * column_count */
    const float *column_widths;            /* column_count */
    const uint32_t *cell_flags;            /* optional, row-major */
    const char *const *cell_links;         /* optional, row-major */
    const uint32_t *cell_link_lengths;     /* with cell_links */
    float pad_x;
    float pad_y;
    /*
     * Optional row-major spans; 0/1 means 1. Merged cells draw once and
     * cell_at reports the origin row/column. Old struct sizes remain valid.
     */
    const uint32_t *cell_row_spans;
    const uint32_t *cell_column_spans;
    /* Optional row-major libliui_ui_document_table_alignment values. */
    const uint32_t *cell_alignments;
    uint32_t flags;       /* LIBLIUI_UI_DOCUMENT_TABLE_* */
    float available_width; /* required > 0 for STRETCH; otherwise 0 */
} libliui_ui_document_table_desc;

typedef struct libliui_ui_document_table_layout {
    uint32_t struct_size; /* sizeof(libliui_ui_document_table_layout) */
    float width;
    float height;
    uint32_t line_count; /* maximum cell lines per row, summed over rows */
} libliui_ui_document_table_layout;

LIBLIUI_UI_API libliui_result
libliui_ui_document_table_measure(const libliui_ui_canvas *canvas,
                                  const libliui_ui_document_table_desc *desc,
                                  libliui_ui_document_table_layout *out_layout);

/* Draws cells and row separators, clipped to rect; height is measured by the caller. */
LIBLIUI_UI_API libliui_result
libliui_ui_document_table_draw(const libliui_ui_canvas *canvas,
                               const libliui_ui_document_table_desc *desc,
                               libliui_rect rect);

/* Hit-tests a point relative to the table's top-left; whole-cell links win. */
LIBLIUI_UI_API libliui_result
libliui_ui_document_table_link_at(const libliui_ui_canvas *canvas,
                                  const libliui_ui_document_table_desc *desc,
                                  float x, float y, bool *out_hit,
                                  const char **out_link,
                                  uint32_t *out_link_length);

/* Hit-tests a point relative to the table's top-left against cell bounds. */
LIBLIUI_UI_API libliui_result
libliui_ui_document_table_cell_at(const libliui_ui_canvas *canvas,
                                  const libliui_ui_document_table_desc *desc,
                                  float x, float y, bool *out_hit,
                                  uint32_t *out_row, uint32_t *out_column);

/*
 * Resolves a cell to its merged rectangle relative to the table's top-left.
 * Hidden cells resolve to the origin cell of their span.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_table_cell_rect(const libliui_ui_canvas *canvas,
                                    const libliui_ui_document_table_desc *desc,
                                    uint32_t row, uint32_t column,
                                    bool *out_hit, libliui_rect *out_rect,
                                    uint32_t *out_origin_row,
                                    uint32_t *out_origin_column);

typedef enum libliui_ui_document_table_move {
    LIBLIUI_UI_DOCUMENT_TABLE_MOVE_UP = 0,
    LIBLIUI_UI_DOCUMENT_TABLE_MOVE_DOWN = 1,
    LIBLIUI_UI_DOCUMENT_TABLE_MOVE_LEFT = 2,
    LIBLIUI_UI_DOCUMENT_TABLE_MOVE_RIGHT = 3
} libliui_ui_document_table_move;

/*
 * Moves from one visible cell to the next visible cell in a direction.
 * Hidden cells resolve to their span origin. A miss leaves out_row/out_column
 * at 0 and out_hit false.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_table_cell_neighbor(
    const libliui_ui_document_table_desc *desc, uint32_t row,
    uint32_t column, uint32_t direction, bool *out_hit,
    uint32_t *out_row, uint32_t *out_column);

#ifdef __cplusplus
}
#endif
