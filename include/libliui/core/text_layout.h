#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/font.h"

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
 * One wrapped line box relative to the paragraph's top-left. rect.x is 0;
 * rect.y/height are the line box, baseline is an absolute y offset from the
 * paragraph top, and begin_byte/end_byte are a half-open range in the
 * concatenated UTF-8 runs. A hard '\n' is not part of the preceding range.
 * The struct is emitted by libliui_core_text_line_fn.
 */
typedef struct libliui_core_text_line {
    uint32_t struct_size; /* sizeof(libliui_core_text_line) */
    libliui_rect rect;
    float baseline;
    uint32_t begin_byte;
    uint32_t end_byte;
} libliui_core_text_line;

typedef void (LIBLIUI_CALL *libliui_core_text_line_fn)(
    void *userdata, const libliui_core_text_line *line);

typedef enum libliui_core_text_affinity {
    LIBLIUI_CORE_TEXT_AFFINITY_NEXT = 0,
    LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS = 1
} libliui_core_text_affinity;

/*
 * Caret geometry relative to the paragraph's top-left. width is 1 logical
 * pixel; y/height are the containing line box. The byte offset is clamped to
 * the concatenated run text. At a soft-wrap boundary NEXT selects the next
 * line and PREVIOUS selects the previous line; at a hard '\n' the caret before
 * the newline stays on the preceding line. line is zero-based.
 */
typedef struct libliui_core_text_caret_info {
    uint32_t struct_size; /* sizeof(libliui_core_text_caret_info) */
    libliui_rect rect;
    uint32_t line;
} libliui_core_text_caret_info;

typedef void (LIBLIUI_CALL *libliui_core_text_rect_fn)(void *userdata,
                                                       libliui_rect rect);

/*
 * Measures a wrapped paragraph with per-run styles. max_width is the usable
 * width in logical pixels and must be finite and > 0. Runs with empty text
 * still supply the paragraph's fallback style. Returns the layout in
 * out_layout; out_layout must be initialized with its struct_size. Runs
 * without a UAX #14 break opportunity (long URLs, identifiers or pasted
 * tokens) are emergency-wrapped at extended grapheme boundaries; only a
 * single grapheme wider than max_width may exceed the width.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_measure_text_runs(libliui_core_canvas *canvas,
                                      const libliui_core_text_run *runs,
                                      uint32_t run_count, float max_width,
                                      libliui_core_text_layout *out_layout);

/*
 * Emits each wrapped line box in visual order. on_line is required and may be
 * called once per line; the pointer is valid only during the callback.
 * max_width follows the same rules as measure_text_runs. Line ranges exclude
 * hard newlines; an empty paragraph emits one zero-width line.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_text_runs_lines(
    libliui_core_canvas *canvas, const libliui_core_text_run *runs,
    uint32_t run_count, float max_width,
    libliui_core_text_line_fn on_line, void *userdata);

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

/*
 * Maps a point relative to the paragraph's top-left to the nearest UTF-8
 * grapheme boundary in the concatenated run text. hit is true only inside a
 * laid-out line; the offset is then in [0, total run bytes].
 */
LIBLIUI_API libliui_result
libliui_core_canvas_text_runs_position(libliui_core_canvas *canvas,
                                       const libliui_core_text_run *runs,
                                       uint32_t run_count, float max_width,
                                       float x, float y, bool *out_hit,
                                       uint32_t *out_byte_offset);

/*
 * Emits selection rectangles for [start_byte, end_byte) relative to the
 * paragraph's top-left. Rects are already split for bidi runs and may be
 * multiple per line. start_byte <= end_byte <= total run bytes.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_text_runs_selection(
    libliui_core_canvas *canvas, const libliui_core_text_run *runs,
    uint32_t run_count, float max_width, uint32_t start_byte,
    uint32_t end_byte, libliui_core_text_rect_fn on_rect, void *userdata);

/*
 * Returns caret geometry for a UTF-8 byte offset and affinity
 * (libliui_core_text_affinity). out_caret must be initialized with its
 * struct_size; unknown affinity is rejected.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_text_runs_caret(libliui_core_canvas *canvas,
                                    const libliui_core_text_run *runs,
                                    uint32_t run_count, float max_width,
                                    uint32_t byte_offset,
                                    uint32_t affinity,
                                    libliui_core_text_caret_info *out_caret);

/*
 * Reusable offscreen text context. It owns default font fallback and shaping
 * state but no Window, GPU surface, or Canvas. Use it to measure, hit-test,
 * position, and select wrapped runs outside a frame callback. Calls are not
 * thread-safe. Destroy on the same thread that created it.
 */
typedef struct libliui_core_text_context libliui_core_text_context;

LIBLIUI_API libliui_result
libliui_core_text_context_create(libliui_core_text_context **out_context);
LIBLIUI_API libliui_result
libliui_core_text_context_create_with_fonts(
    const libliui_core_font_desc *fonts,
    libliui_core_text_context **out_context);
LIBLIUI_API libliui_core_canvas *
libliui_core_text_context_canvas(libliui_core_text_context *context);
LIBLIUI_API void
libliui_core_text_context_destroy(libliui_core_text_context *context);
LIBLIUI_API libliui_result
libliui_core_text_context_measure(libliui_core_text_context *context,
                                  const libliui_core_text_run *runs,
                                  uint32_t run_count, float max_width,
                                  libliui_core_text_layout *out_layout);
LIBLIUI_API libliui_result
libliui_core_text_context_text_runs_lines(
    libliui_core_text_context *context, const libliui_core_text_run *runs,
    uint32_t run_count, float max_width,
    libliui_core_text_line_fn on_line, void *userdata);
LIBLIUI_API libliui_result
libliui_core_text_context_hit_test(libliui_core_text_context *context,
                                   const libliui_core_text_run *runs,
                                   uint32_t run_count, float max_width,
                                   float x, float y, bool *out_hit,
                                   uint32_t *out_tag);
LIBLIUI_API libliui_result
libliui_core_text_context_text_runs_position(
    libliui_core_text_context *context, const libliui_core_text_run *runs,
    uint32_t run_count, float max_width, float x, float y, bool *out_hit,
    uint32_t *out_byte_offset);
LIBLIUI_API libliui_result
libliui_core_text_context_text_runs_selection(
    libliui_core_text_context *context, const libliui_core_text_run *runs,
    uint32_t run_count, float max_width, uint32_t start_byte,
    uint32_t end_byte, libliui_core_text_rect_fn on_rect, void *userdata);
LIBLIUI_API libliui_result
libliui_core_text_context_text_runs_caret(
    libliui_core_text_context *context, const libliui_core_text_run *runs,
    uint32_t run_count, float max_width, uint32_t byte_offset,
    uint32_t affinity, libliui_core_text_caret_info *out_caret);

#ifdef __cplusplus
}
#endif
