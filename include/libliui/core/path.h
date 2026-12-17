#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_path libliui_core_path;

typedef enum libliui_core_path_fill_rule {
    LIBLIUI_CORE_PATH_FILL_NON_ZERO = 1,
    LIBLIUI_CORE_PATH_FILL_EVEN_ODD = 2
} libliui_core_path_fill_rule;

/*
 * Paths are application-owned geometry. Commands use logical pixels and are
 * retained; curves are only flattened when a consumer asks for them. A path is
 * not thread-safe, like the mutable resources it describes.
 */
LIBLIUI_API libliui_result
libliui_core_path_create(libliui_core_path **out);
LIBLIUI_API void libliui_core_path_destroy(libliui_core_path *path);
LIBLIUI_API libliui_result libliui_core_path_clear(libliui_core_path *path);

LIBLIUI_API libliui_result
libliui_core_path_set_fill_rule(libliui_core_path *path, uint32_t rule);
LIBLIUI_API libliui_result
libliui_core_path_get_fill_rule(const libliui_core_path *path, uint32_t *out);

/* Drawing commands require an open subpath; close ends the current subpath. */
LIBLIUI_API libliui_result
libliui_core_path_move_to(libliui_core_path *path, float x, float y);
LIBLIUI_API libliui_result
libliui_core_path_line_to(libliui_core_path *path, float x, float y);
LIBLIUI_API libliui_result
libliui_core_path_quad_to(libliui_core_path *path, float cx, float cy,
                          float x, float y);
LIBLIUI_API libliui_result
libliui_core_path_cubic_to(libliui_core_path *path, float c1x, float c1y,
                           float c2x, float c2y, float x, float y);
LIBLIUI_API libliui_result libliui_core_path_close(libliui_core_path *path);

/*
 * Exact authored-curve bounds in logical pixels. An empty path returns
 * LIBLIUI_RESULT_INVALID_STATE.
 */
LIBLIUI_API libliui_result
libliui_core_path_bounds(const libliui_core_path *path, libliui_rect *out);

/*
 * Filled hit test. tolerance is the curve flattening tolerance in logical
 * pixels and must be finite and > 0. The query uses the path's fill rule:
 * non-zero winding or even-odd crossings. Open subpaths are implicitly closed
 * for fill, matching SVG fill semantics; points on the boundary count as hit.
 */
LIBLIUI_API libliui_result
libliui_core_path_contains(const libliui_core_path *path, float x, float y,
                           float tolerance, bool *out_hit);

/*
 * Fills path into an active window canvas using its fill rule. The first
 * implementation rasterizes an antialiased coverage mask and composites it
 * through the image pipeline, caching the mask per path/generation/scale.
 * Paths are logical-pixel geometry; color alpha is the fill alpha.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_path(libliui_core_canvas *canvas,
                              const libliui_core_path *path,
                              libliui_color color);

/*
 * Strokes path with the current Canvas transform and alpha. v0 uses round
 * joins and round caps; width is in path-local logical units. Non-uniform
 * transform/scale uses the maximum axis stretch for stroke width.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_stroke_path(libliui_core_canvas *canvas,
                                const libliui_core_path *path,
                                libliui_color color, float width);

#ifdef __cplusplus
}
#endif
