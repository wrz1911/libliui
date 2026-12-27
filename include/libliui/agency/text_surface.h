#pragma once

#include <stdint.h>

#include "libliui/agency/agency.h"
#include "libliui/agency/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Fixed-grid text surface projection into a World text node.
 *
 * This is the shared geometry contract between a terminal-style renderer, the
 * World (LAP) and AT-SPI: one surface produces the node value, the per-code
 * point text rectangles, the caret/anchor byte offsets and the mapping back
 * from a value offset to a grid cell. Nothing is drawn and no World is
 * mutated; publishing uses the normal libliui_agency_world_set_node path, so
 * LAP snapshots and AT-SPI observe the same semantic node.
 *
 * A surface is caller-owned and describes the visible window only. Lines are
 * indexed by row from the top; each cell is a UTF-8 cluster occupying span
 * grid columns starting at zero-based column. Cells of one line must be
 * ordered by column and must not overlap. Columns not covered by any cell are
 * blank and become spaces in the value; trailing blank columns are omitted
 * unless the caller supplies blank cells for them. An empty cluster is a
 * blank cell and contributes span spaces.
 *
 * (origin_x, origin_y) is the top-left of cell (line 0, column 0) in window
 * coordinates and each cell box is cell_width x cell_height logical pixels.
 *
 * The flattened value joins lines with '\n' and has no trailing newline.
 * Every Unicode code point of the value has one rectangle in text.rects: all
 * code points of a cluster share the cluster's cell-span rectangle, gap
 * spaces get one column rectangle each, and a '\n' gets a zero-width rectangle
 * at the end of its line with the full cell height. caret and anchor are
 * UTF-8 byte offsets into the value (the World text offset convention), must
 * lie on a code point boundary, and may equal the value length.
 *
 * The projected node uses role "terminal" and always sets HAS_TEXT. The
 * caller chooses the other flags and actions. Terminal text surfaces are
 * read-only by default: input goes through input intent and the explicit
 * actions the caller declares, not through AT-SPI text editing.
 *
 * To keep the projected node bounded, a surface is rejected when the value
 * would exceed 16 MiB or 4,194,304 code points, or a cell would extend past
 * column 1,048,575. Project the visible window, not the scrollback.
 */

typedef struct libliui_agency_text_cell {
    uint32_t struct_size; /* sizeof(libliui_agency_text_cell) */
    const char *utf8;
    uint32_t utf8_length;
    uint32_t column; /* zero-based grid column */
    uint32_t span;   /* columns covered; at least 1 */
} libliui_agency_text_cell;

typedef struct libliui_agency_text_surface_line {
    uint32_t struct_size; /* sizeof(libliui_agency_text_surface_line) */
    const libliui_agency_text_cell *cells;
    uint32_t cell_count;
} libliui_agency_text_surface_line;

typedef struct libliui_agency_text_surface {
    uint32_t struct_size; /* sizeof(libliui_agency_text_surface) */
    const libliui_agency_text_surface_line *lines;
    uint32_t line_count;
    double origin_x;
    double origin_y;
    double cell_width;
    double cell_height;
    uint64_t caret;  /* UTF-8 byte offset into the projected value */
    uint64_t anchor; /* UTF-8 byte offset into the projected value */
    uint32_t flags;  /* libliui_agency_node_flag; HAS_TEXT is always set */
    const char *id;
    const char *parent;
    const char *name;
    const char *description;
    const char *help_text;
    double bounds[4];
    const char *const *actions;
    uint32_t action_count;
} libliui_agency_text_surface;

/*
 * Required output sizes: out_value_length is the value length in bytes,
 * excluding the terminating NUL; out_rect_count is the number of code points
 * in the value (the required text_rect_count). caret and anchor are validated
 * here as well. Either output may be NULL when only the other is needed.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_text_surface_measure(const libliui_agency_text_surface *surface,
                                    uint32_t *out_value_length,
                                    uint32_t *out_rect_count);

/*
 * Fills out_node (struct_size must be sizeof(libliui_agency_node_desc)) with
 * borrowed pointers from surface and the two caller buffers. value_capacity
 * includes the terminating NUL and must be at least value_length + 1;
 * rect_capacity is in rectangles (each 4 doubles) and must be at least
 * text_rect_count. value_utf8 is always required; text_rects may be NULL when
 * the rect count is zero. The buffers and surface must outlive the descriptor,
 * until the node has been copied by libliui_agency_world_set_node.
 *
 * Returns INVALID_ARGUMENT for an invalid surface, a caret/anchor that is out
 * of range or not on a code point boundary, or undersized buffers.
 * OUT_OF_MEMORY is returned when temporary storage cannot be allocated.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_text_surface_project(const libliui_agency_text_surface *surface,
                                    libliui_agency_node_desc *out_node,
                                    char *value_utf8, uint32_t value_capacity,
                                    double *text_rects, uint32_t rect_capacity);

/*
 * Cell to value mapping. Returns the UTF-8 byte offset of the first byte of
 * the character at (line, column). A wide cluster's trailing column resolves
 * to the cluster's first byte, and columns past the end of the line resolve
 * to that line's newline offset (or to the value length for the last line).
 * Requires at least one line.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_text_surface_offset(const libliui_agency_text_surface *surface,
                                   uint32_t line, uint32_t column,
                                   uint32_t *out_byte_offset);

/*
 * Value to cell mapping. byte_offset must lie on a code point boundary of the
 * projected value, including the value length. Returns the cell displaying the
 * code point at that offset: line, the cell's first column and span (1 for a
 * space, the cluster's column count for a cluster). A combining mark or other
 * code point inside a cluster resolves to the same cell. A newline offset or
 * the value length resolves to the end column of its line with span 0.
 * Requires at least one line.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_text_surface_position(const libliui_agency_text_surface *surface,
                                     uint32_t byte_offset, uint32_t *out_line,
                                     uint32_t *out_column, uint32_t *out_span);

#ifdef __cplusplus
}
#endif
