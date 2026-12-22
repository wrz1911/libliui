#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/gradient.h"
#include "libliui/core/image.h"
#include "libliui/core/material.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_path libliui_core_path;

typedef enum libliui_core_path_fill_rule {
    LIBLIUI_CORE_PATH_FILL_NON_ZERO = 1,
    LIBLIUI_CORE_PATH_FILL_EVEN_ODD = 2
} libliui_core_path_fill_rule;

typedef enum libliui_core_stroke_cap {
    LIBLIUI_CORE_STROKE_CAP_BUTT = 1,
    LIBLIUI_CORE_STROKE_CAP_ROUND = 2,
    LIBLIUI_CORE_STROKE_CAP_SQUARE = 3
} libliui_core_stroke_cap;

typedef enum libliui_core_stroke_join {
    LIBLIUI_CORE_STROKE_JOIN_MITER = 1,
    LIBLIUI_CORE_STROKE_JOIN_ROUND = 2,
    LIBLIUI_CORE_STROKE_JOIN_BEVEL = 3
} libliui_core_stroke_join;

typedef struct libliui_core_stroke_style {
    uint32_t struct_size;
    float width;
    uint32_t cap;
    uint32_t join;
    /* Maximum miter length / stroke width; >= 1; over limit falls back to bevel. */
    float miter_limit;
    /*
     * Appended dash pattern, in logical pixels. `dashes` is borrowed for the
     * duration of the draw call only. A nonempty pattern contains finite
     * positive lengths and alternates dash/gap; an odd count is repeated to
     * make an even pattern. `dash_offset` may be negative and finite. The
     * pattern and offset restart at each subpath. Structs whose struct_size
     * stops at miter_limit keep the previous solid-stroke behavior.
     */
    const float *dashes;
    uint32_t dash_count;
    float dash_offset;
} libliui_core_stroke_style;

/*
 * Paint blend/composite modes. Values 4..7 require the high blend flag
 * LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH; values 8..12 also require
 * LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2. C++ Paint::c_flags() encodes all
 * blend bits.
 */
typedef enum libliui_core_paint_blend {
    LIBLIUI_CORE_PAINT_BLEND_NORMAL = 0,
    LIBLIUI_CORE_PAINT_BLEND_ADD = 1,
    LIBLIUI_CORE_PAINT_BLEND_MULTIPLY = 2,
    LIBLIUI_CORE_PAINT_BLEND_SCREEN = 3,
    LIBLIUI_CORE_PAINT_BLEND_DESTINATION_OVER = 4,
    LIBLIUI_CORE_PAINT_BLEND_DESTINATION_OUT = 5,
    LIBLIUI_CORE_PAINT_BLEND_SOURCE_ATOP = 6,
    LIBLIUI_CORE_PAINT_BLEND_XOR = 7,
    LIBLIUI_CORE_PAINT_BLEND_SOURCE_IN = 8,
    LIBLIUI_CORE_PAINT_BLEND_SOURCE_OUT = 9,
    LIBLIUI_CORE_PAINT_BLEND_DESTINATION_IN = 10,
    LIBLIUI_CORE_PAINT_BLEND_DESTINATION_ATOP = 11,
    LIBLIUI_CORE_PAINT_BLEND_COPY = 12
} libliui_core_paint_blend;

typedef enum libliui_core_paint_filter {
    LIBLIUI_CORE_PAINT_FILTER_NONE = 0,
    LIBLIUI_CORE_PAINT_FILTER_BLUR = 1,
    LIBLIUI_CORE_PAINT_FILTER_COLOR_MATRIX = 2,
    LIBLIUI_CORE_PAINT_FILTER_SHADOW = 3,
    LIBLIUI_CORE_PAINT_FILTER_GLOW = 4
} libliui_core_paint_filter;

typedef enum libliui_core_paint_kind {
    LIBLIUI_CORE_PAINT_SOLID = 1,
    LIBLIUI_CORE_PAINT_LINEAR_GRADIENT = 2,
    LIBLIUI_CORE_PAINT_RADIAL_GRADIENT = 3,
    LIBLIUI_CORE_PAINT_IMAGE = 4,
    LIBLIUI_CORE_PAINT_MATERIAL = 5,
    LIBLIUI_CORE_PAINT_CONIC_GRADIENT = 6
} libliui_core_paint_kind;

/*
 * Image Paint flag: ignore the image rect as a clip and sample outside it
 * using the Image's wrap mode. Use Image wrap repeat/mirror for a repeating
 * pattern; clamp extends the edge pixels. Only meaningful for image Paint.
 */
#define LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE (1u << 5)

/*
 * Axis-specific Image Paint tiling. IMAGE_TILE tiles both axes; TILE_X and
 * TILE_Y restrict tiling to one axis and leave the other axis clipped to the
 * image rect. Tile axes sample outside the rect using the Image wrap mode, so
 * use Image wrap repeat/mirror to obtain a repeating pattern.
 */
#define LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X (1u << 8)
#define LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_Y (1u << 9)

/*
 * Image Paint pattern mode. The image is anchored at the Canvas logical
 * origin (0, 0), independent of the current Canvas transform, and sampled
 * through `pattern_matrix` (a 2x3 row-major map from pattern image pixels to
 * Canvas logical coordinates: [xx,xy,yx,yy,tx,ty]). No image rect/tile flags
 * are used in this mode; `pattern_repeat` selects repetition. Image must be
 * an Image object (not the legacy Texture). The default identity matrix maps
 * one image pixel to one logical pixel.
 */
#define LIBLIUI_CORE_PAINT_FLAG_PATTERN (1u << 10)

typedef enum libliui_core_pattern_repeat {
    LIBLIUI_CORE_PATTERN_REPEAT = 0,
    LIBLIUI_CORE_PATTERN_REPEAT_X = 1,
    LIBLIUI_CORE_PATTERN_REPEAT_Y = 2,
    LIBLIUI_CORE_PATTERN_NO_REPEAT = 3
} libliui_core_pattern_repeat;

/*
 * Paint blend modes 4..7 (destination-over, destination-out, source-atop,
 * xor) need the high blend bit in paint.flags: set the low two bits to
 * (mode & 3) and this flag when (mode & 4). C++ Paint::c_flags() encodes this
 * automatically. The other paint flag bits (filter, image tile) may be OR-ed
 * in independently.
 */
#define LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH (1u << 6)

/*
 * Paint blend modes 8..12 (source-in, source-out, destination-in,
 * destination-atop, copy). These modes clear or retain the destination
 * outside the source shape, so the Canvas implementation performs them through
 * a full-canvas Layer and applies the Porter-Duff operator at layer composite
 * time. C++ Paint::c_flags() sets this bit when (mode & 8).
 */
#define LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2 (1u << 7)

/*
 * Paint value shared by Canvas Core fills/strokes. Gradient endpoints,
 * radial centers/radii, and conic centers are in path-local logical
 * coordinates and are transformed with the current Canvas state; conic
 * `start_angle` is in radians clockwise from +x in that local frame. `radius`
 * was appended for radial gradients and `image` for image paint; older callers
 * may pass a smaller
 * struct_size for the features they use. flags low 2 bits select the blend mode
 * (libliui_core_paint_blend); bits 2..4 select the filter mode
 * (libliui_core_paint_filter); bit 5 selects both-axis image tiling for image
 * Paint; bits 8/9 select x-only/y-only image tiling; bit 6 extends the blend
 * mode to values 4..7; bit 7 extends it to values 8..12; other higher bits are
 * reserved.
 * filter_radius is the Gaussian blur radius in logical pixels (filter ==
 * BLUR); older callers may omit it and keep struct_size without filter_radius.
 */
typedef struct libliui_core_paint {
    uint32_t struct_size;
    uint32_t kind;
    libliui_color color;
    libliui_color color2;
    float x0;
    float y0;
    float x1;
    float y1;
    uint32_t flags;
    float radius;
    /* Image kind: the preferred Image object is image_object; image is the
     * legacy Texture compatibility field. Older callers that stop at image
     * (struct_size without image_object) keep using image. */
    const libliui_core_texture *image;      /* legacy compatibility resource */
    const libliui_core_image *image_object; /* preferred Image object */
    const libliui_core_material *material_object; /* material Paint (fill only) */
    float filter_radius; /* Paint filter blur radius, logical pixels */
    /* Appended: 4x5 row-major color matrix; rows are (r,g,b,a,offset), applied
     * to straight working-space RGBA, clamped to [0,1], then premultiplied.
     * Used only when filter == LIBLIUI_CORE_PAINT_FILTER_COLOR_MATRIX; the
     * caller must include these fields in struct_size for that filter. */
    float color_matrix[20];
    /* Appended: shadow/glow parameters. color alpha scales the effect; blur is
     * logical pixels; offsets are logical pixels (ignored by GLOW). */
    libliui_shadow shadow;
    /* Appended: optional gradient stop set for LINEAR/RADIAL/CONIC gradient
     * paints. When present, gradient stops replace color/color2 and the
     * start/end fields keep selecting the gradient geometry. The gradient must
     * outlive every draw call that references it. */
    const libliui_core_gradient *gradient_object;
    /* Appended: start angle in radians for CONIC gradient paints, measured
     * clockwise from the positive x-axis in the path-local frame. */
    float start_angle;
    /* Appended: Pattern mode transform (2x3 row-major image pixels ->
     * Canvas logical coordinates) and repeat mode. Used only when
     * LIBLIUI_CORE_PAINT_FLAG_PATTERN is set on IMAGE Paint. */
    float pattern_matrix[6];
    uint32_t pattern_repeat;
} libliui_core_paint;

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
/*
 * Canvas-2D-style rounded corner: adds a tangent arc from the current point
 * toward (x2, y2) around the corner (x1, y1) with the given radius. The path
 * ends at the second tangent point, not at (x2, y2); a following line_to()
 * is what connects to the corner endpoint. radius must be finite and
 * non-negative. A path without an open subpath starts one at (x1, y1).
 */
LIBLIUI_API libliui_result
libliui_core_path_arc_to(libliui_core_path *path, float x1, float y1,
                         float x2, float y2, float radius);

/*
 * Convenience shape constructors, in logical pixels. rect/ellipse/circle/
 * rounded_rect append a new closed subpath without connecting to the current
 * point; arc connects to an open subpath (or starts one) and leaves it open.
 * Rect sides and ellipse/circle radii must be positive and finite; rounded
 * rect radius must be finite and non-negative and is clamped to half the
 * smaller side. Arc start/sweep angles are in radians; positive sweep is
 * clockwise in path-local coordinates, sweep must be non-zero, and its
 * magnitude is clamped to 2*pi.
 */
LIBLIUI_API libliui_result
libliui_core_path_rect(libliui_core_path *path, libliui_rect rect);
LIBLIUI_API libliui_result
libliui_core_path_ellipse(libliui_core_path *path, float cx, float cy,
                          float radius_x, float radius_y);
LIBLIUI_API libliui_result
libliui_core_path_circle(libliui_core_path *path, float cx, float cy,
                         float radius);
LIBLIUI_API libliui_result
libliui_core_path_rounded_rect(libliui_core_path *path, libliui_rect rect,
                               float radius);
LIBLIUI_API libliui_result
libliui_core_path_arc(libliui_core_path *path, float cx, float cy,
                      float radius, float start_angle, float sweep_angle);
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
 * Fills path into an active window canvas using its fill rule. Fill masks are
 * cached by authored geometry, fill rule, scale and transform; equal geometry
 * in distinct Path objects shares a mask. Paths are logical-pixel geometry;
 * color alpha is the fill alpha.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_path(libliui_core_canvas *canvas,
                              const libliui_core_path *path,
                              libliui_color color);
/* Paint variant of fill_path; supports solid, gradient, image and Material. */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_path_paint(libliui_core_canvas *canvas,
                                    const libliui_core_path *path,
                                    const libliui_core_paint *paint);

/*
 * Convenience stroke with round joins and round caps. Width is in path-local
 * logical units; use stroke_path_style for the other caps/joins.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_stroke_path(libliui_core_canvas *canvas,
                                const libliui_core_path *path,
                                libliui_color color, float width);

/*
 * Styled stroke. Width is in path-local logical units; caps/joins/dashes are
 * transformed with the path under the current Canvas transform. miter_limit
 * is the maximum miter length / stroke width and falls back to bevel above it.
 * Dashes are optional; see libliui_core_stroke_style.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_stroke_path_style(libliui_core_canvas *canvas,
                                      const libliui_core_path *path,
                                      libliui_color color,
                                      const libliui_core_stroke_style *style);
/* Paint + style variant of stroke_path. */
LIBLIUI_API libliui_result
libliui_core_canvas_stroke_path_paint(libliui_core_canvas *canvas,
                                      const libliui_core_path *path,
                                      const libliui_core_paint *paint,
                                      const libliui_core_stroke_style *style);

/*
 * Path clip v0: clips subsequent drawing to the path's fill shape until
 * pop_clip_path. Each push creates a temporary full-canvas Layer + Path mask;
 * clips may be nested and may be placed inside an existing Layer. pop must
 * target the current innermost clip (its Layer must be the active Canvas
 * layer); every push must be matched by a pop. The Path is copied at push.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_push_clip_path(libliui_core_canvas *canvas,
                                   const libliui_core_path *path);
LIBLIUI_API libliui_result
libliui_core_canvas_pop_clip_path(libliui_core_canvas *canvas);

#ifdef __cplusplus
}
#endif
