#pragma once

#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/path.h"
#include "libliui/core/text_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_text libliui_core_text;

/*
 * Immutable reusable paragraph. Runs, styles, tags and max_width are copied at
 * creation; no Canvas is required. Layout/shaping still depends on the Canvas
 * used for measure/draw/hit-test because fonts and the shaping environment
 * belong to that Canvas. The text layout functions below mirror the
 * libliui_core_canvas_*_text_runs APIs with the stored paragraph.
 */
LIBLIUI_API libliui_result
libliui_core_text_create(const libliui_core_text_run *runs, uint32_t run_count,
                         float max_width, libliui_core_text **out_text);
LIBLIUI_API void libliui_core_text_destroy(libliui_core_text *text);
LIBLIUI_API libliui_result
libliui_core_text_get_max_width(const libliui_core_text *text,
                                float *out_max_width);
/*
 * Returns the concatenated UTF-8 text of all runs. The pointer is owned by the
 * Text object and remains valid until it is destroyed. Empty text yields a
 * non-null pointer with length 0.
 */
LIBLIUI_API libliui_result
libliui_core_text_get_utf8(const libliui_core_text *text,
                           const char **out_utf8, uint32_t *out_length);

LIBLIUI_API libliui_result
libliui_core_text_measure(const libliui_core_text *text,
                          libliui_core_canvas *canvas,
                          libliui_core_text_layout *out_layout);
LIBLIUI_API libliui_result
libliui_core_text_draw(const libliui_core_text *text, libliui_core_canvas *canvas,
                       float x, float y,
                       libliui_core_text_layout *out_layout);
LIBLIUI_API libliui_result
libliui_core_text_hit_test(const libliui_core_text *text,
                           libliui_core_canvas *canvas, float x, float y,
                           bool *out_hit, uint32_t *out_tag);
LIBLIUI_API libliui_result
libliui_core_text_position(const libliui_core_text *text,
                           libliui_core_canvas *canvas, float x, float y,
                           bool *out_hit, uint32_t *out_byte_offset);
LIBLIUI_API libliui_result
libliui_core_text_selection(const libliui_core_text *text,
                            libliui_core_canvas *canvas, uint32_t start_byte,
                            uint32_t end_byte, libliui_core_text_rect_fn on_rect,
                            void *userdata);
LIBLIUI_API libliui_result
libliui_core_text_caret(const libliui_core_text *text,
                        libliui_core_canvas *canvas, uint32_t byte_offset,
                        uint32_t affinity,
                        libliui_core_text_caret_info *out_caret);

/*
 * Replaces out_path with the vector outline of the laid-out paragraph.
 * (x, y) is the paragraph top-left, matching text_draw. Geometry is in the
 * current logical/path-local coordinate space (the Canvas transform applies
 * only when the Path is filled/stroked), uses non-zero fill rule, and includes
 * glyph outlines only: decorations, shadows and color/bitmap glyphs are not
 * represented. Text with a color/bitmap glyph returns UNSUPPORTED; on any
 * failure out_path is left unchanged.
 */
LIBLIUI_API libliui_result
libliui_core_text_outline(const libliui_core_text *text,
                          libliui_core_canvas *canvas, float x, float y,
                          libliui_core_path *out_path);

/*
 * Reports whether outline(text) can represent the whole paragraph with vector
 * glyph outlines, without creating or modifying a Path. Returns OK with
 * *out_supported == true for an outline-only paragraph, and OK with false when
 * any glyph is a color/bitmap glyph or otherwise has no usable outline.
 * Invalid arguments return INVALID_ARGUMENT and leave *out_supported
 * unchanged. The normal text_draw path remains the fallback for unsupported
 * paragraphs; this query never changes outline() semantics.
 */
LIBLIUI_API libliui_result
libliui_core_text_outline_supported(const libliui_core_text *text,
                                    libliui_core_canvas *canvas,
                                    bool *out_supported);

/*
 * UAX #29 extended grapheme boundaries in UTF-8 byte offsets. Offsets are
 * clamped to length. The text pointer is borrowed for the call only.
 */
LIBLIUI_API libliui_result
libliui_core_text_grapheme_next(const char *utf8, uint32_t length,
                                uint32_t offset, uint32_t *out_offset);
LIBLIUI_API libliui_result
libliui_core_text_grapheme_prev(const char *utf8, uint32_t length,
                                uint32_t offset, uint32_t *out_offset);
LIBLIUI_API libliui_result
libliui_core_text_grapheme_floor(const char *utf8, uint32_t length,
                                 uint32_t offset, uint32_t *out_offset);
LIBLIUI_API libliui_result
libliui_core_text_grapheme_ceil(const char *utf8, uint32_t length,
                                uint32_t offset, uint32_t *out_offset);

#ifdef __cplusplus
}
#endif
