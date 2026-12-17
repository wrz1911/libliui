#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * One contiguous UTF-8 run of a paragraph. Runs are laid out as one paragraph
 * in array order; use '\n' for explicit line breaks. style.struct_size and
 * style.flags follow libliui_text_style. Tag is opaque application data and is
 * returned by the hit-test query; it is never interpreted by the library.
 */
typedef struct libliui_core_text_run {
    uint32_t struct_size; /* sizeof(libliui_core_text_run) */
    const char *utf8;
    uint32_t utf8_length;
    libliui_text_style style;
    uint32_t tag;
} libliui_core_text_run;

typedef struct libliui_core_text_layout {
    uint32_t struct_size; /* sizeof(libliui_core_text_layout) */
    float width;          /* widest line in logical pixels */
    float height;         /* sum of line boxes in logical pixels */
    uint32_t line_count;
} libliui_core_text_layout;

/*
 * Measures a wrapped paragraph with per-run styles. max_width is the usable
 * width in logical pixels and must be finite and > 0. Runs with empty text
 * still supply the paragraph's fallback style. Returns the layout in
 * out_layout; out_layout must be initialized with its struct_size.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_measure_text_runs(libliui_core_canvas *canvas,
                                      const libliui_core_text_run *runs,
                                      uint32_t run_count, float max_width,
                                      libliui_core_text_layout *out_layout);

/*
 * Draws the paragraph with its top-left at (x, y), clipped by the current
 * canvas clip. The same layout metrics are returned in out_layout. Runs are
 * copied during the call; their pointers only need to live for the call.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_text_runs(libliui_core_canvas *canvas, float x,
                                   float y,
                                   const libliui_core_text_run *runs,
                                   uint32_t run_count, float max_width,
                                   libliui_core_text_layout *out_layout);

/*
 * Hit-tests the point relative to the paragraph's top-left (0, 0) against
 * glyphs. out_hit is true when a glyph of a run is under the point; out_tag is
 * that run's tag (otherwise 0). Spaces without glyphs do not hit.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_hit_test_text_runs(libliui_core_canvas *canvas,
                                       const libliui_core_text_run *runs,
                                       uint32_t run_count, float max_width,
                                       float x, float y, bool *out_hit,
                                       uint32_t *out_tag);

#ifdef __cplusplus
}
#endif
