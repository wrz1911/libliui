#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Valid only for the duration of a window frame callback. Do not retain it. */
typedef struct libliui_core_canvas libliui_core_canvas;
typedef struct libliui_core_texture libliui_core_texture;

/*
 * Texture/image source color spaces. Pixels are premultiplied in the
 * declared space. SRGB and DISPLAY_P3 use SDR white as 1.0; SCRGB_LINEAR
 * uses Windows-scRGB (1.0 = 80 cd/m²); BT2100_PQ is absolute ST.2084/BT.2020;
 * LINEAR_BT2020 uses linear BT.2020 with 1.0 = 203 cd/m².
 */
typedef enum libliui_core_color_space {
    LIBLIUI_CORE_COLOR_SPACE_SRGB = 0,
    LIBLIUI_CORE_COLOR_SPACE_SCRGB_LINEAR = 1,
    LIBLIUI_CORE_COLOR_SPACE_BT2100_PQ = 2,
    LIBLIUI_CORE_COLOR_SPACE_DISPLAY_P3 = 3,
    LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020 = 4
} libliui_core_color_space;

typedef enum libliui_core_pixel_format {
    LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM = 0,
    LIBLIUI_CORE_PIXEL_FORMAT_RGBA16_SFLOAT = 1
} libliui_core_pixel_format;

/*
 * Registers an application SVG icon under name. Registered names override the
 * built-in generic icon set. Rasterized icons are cached per physical size;
 * replacing or unregistering a name invalidates that cache so the next draw
 * re-rasterizes it.
 */
LIBLIUI_API libliui_result
libliui_core_register_icon(const char *name,
                           uint32_t name_length,
                           const char *svg,
                           uint32_t svg_length);

/* Removes a previously registered icon; unregistering an unknown name is a no-op. */
LIBLIUI_API libliui_result
libliui_core_unregister_icon(const char *name, uint32_t name_length);

/* Logical pixels; x/y are relative to the window content area, y grows downward. */
typedef struct libliui_rect {
    float x;
    float y;
    float width;
    float height;
} libliui_rect;

/* Straight-alpha sRGB components in [0, 1]. */
typedef struct libliui_color {
    float r;
    float g;
    float b;
    float a;
} libliui_color;

/*
 * 2D affine transform: x' = xx*x + xy*y + tx, y' = yx*x + yy*y + ty.
 * Window coordinates have y down, so positive rotation is clockwise.
 */
typedef struct libliui_core_matrix {
    float xx;
    float xy;
    float yx;
    float yy;
    float tx;
    float ty;
} libliui_core_matrix;

#define LIBLIUI_TEXT_STYLE_BOLD (1u << 0)
#define LIBLIUI_TEXT_STYLE_UNDERLINE (1u << 1)
#define LIBLIUI_TEXT_STYLE_STRIKETHROUGH (1u << 2)
#define LIBLIUI_TEXT_STYLE_OVERLINE (1u << 3)
/* Use the configured monospace face (code, logs, aligned columns). */
#define LIBLIUI_TEXT_STYLE_MONO (1u << 4)
#define LIBLIUI_TEXT_STYLE_ALTERNATE (1u << 5)
#define LIBLIUI_TEXT_STYLE_ITALIC (1u << 6)

/*
 * Underline drawing style (SGR 4:1..4:5 equivalents). Zero in a text style
 * means the legacy single line. Only the underline uses this style;
 * strikethrough and overline remain single solid lines. Decorations are
 * draw-only and never affect layout, hit testing, selection or caret.
 */
typedef enum libliui_text_underline_style {
    LIBLIUI_TEXT_UNDERLINE_SINGLE = 1,
    LIBLIUI_TEXT_UNDERLINE_DOUBLE = 2,
    LIBLIUI_TEXT_UNDERLINE_CURLY = 3,
    LIBLIUI_TEXT_UNDERLINE_DOTTED = 4,
    LIBLIUI_TEXT_UNDERLINE_DASHED = 5
} libliui_text_underline_style;

/*
 * Optional soft shadow. color.a is the density, offset is in logical pixels,
 * and blur is the blur/spread radius in logical pixels (0 = hard copy).
 */
typedef struct libliui_shadow {
    uint32_t struct_size; /* sizeof(libliui_shadow) */
    libliui_color color;
    float offset_x;
    float offset_y;
    float blur;
} libliui_shadow;

typedef struct libliui_text_style {
    uint32_t struct_size; /* sizeof(libliui_text_style) */
    uint32_t flags;       /* LIBLIUI_TEXT_STYLE_* bits; unknown bits are rejected */
    float size;           /* logical pixels */
    libliui_color color;
    /* Appended fields; older struct_size values use their defaults. */
    uint32_t weight;       /* 0 = legacy BOLD flag; 100..900 nearest available */
    const char *family;    /* UTF-8 primary family; NULL/0 = configured default */
    uint32_t family_length;
    float line_height;     /* 0 = font metrics; minimum line box in logical pixels */
    float letter_spacing;  /* extra logical pixels between grapheme clusters; >= 0 */
    libliui_color decoration_color; /* alpha 0 = text color */
    float decoration_thickness;     /* 0 = font metrics; logical pixels */
    /* Appended field: libliui_text_underline_style; 0 = single line. */
    uint32_t underline_style;
} libliui_text_style;

typedef struct libliui_core_text_metrics {
    uint32_t struct_size; /* sizeof(libliui_core_text_metrics) */
    float ascent;
    float descent;
    float line_height;
} libliui_core_text_metrics;

/*
 * Canvas Core state stack. save/restore cover only the affine transform, the
 * Painter clip and global alpha. Canvas intentionally has no global Paint,
 * text-style or blend state: every draw call supplies those explicitly.
 * Legacy rectangle/text/image functions follow the same transform through a
 * temporary Layer + built-in affine Material; Path fill/stroke honor all
 * three directly.
 */
typedef void (LIBLIUI_CALL *libliui_core_canvas_draw_observer_fn)(
    void *userdata, uint32_t kind, libliui_rect bounds);
/*
 * Installs/removes an observer for subsequent low-level draw primitives.
 * kind is the internal primitive kind (opaque diagnostic value) and bounds is
 * the primitive's window-logical rect before the Canvas transform. The
 * observer belongs to the current frame/canvas stack and is not serialized
 * into save/restore; passing NULL removes it. This is the owner-declared
 * hook behind CanvasAgency legacy-draw association.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_set_draw_observer(
    libliui_core_canvas *canvas,
    libliui_core_canvas_draw_observer_fn observer, void *userdata);
LIBLIUI_API libliui_result libliui_core_canvas_save(libliui_core_canvas *canvas);
LIBLIUI_API libliui_result libliui_core_canvas_restore(libliui_core_canvas *canvas);
LIBLIUI_API libliui_result
libliui_core_canvas_translate(libliui_core_canvas *canvas, float x, float y);
LIBLIUI_API libliui_result
libliui_core_canvas_scale(libliui_core_canvas *canvas, float x, float y);
LIBLIUI_API libliui_result
libliui_core_canvas_rotate(libliui_core_canvas *canvas, float radians);
LIBLIUI_API libliui_result
libliui_core_canvas_set_alpha(libliui_core_canvas *canvas, float alpha);
LIBLIUI_API libliui_result
libliui_core_canvas_get_alpha(const libliui_core_canvas *canvas, float *out_alpha);
LIBLIUI_API libliui_result
libliui_core_canvas_get_transform(const libliui_core_canvas *canvas,
                                  libliui_core_matrix *out_matrix);
/*
 * Current Canvas state depths for inspection/debugging. layer_depth counts
 * active Layers (including path-clip Layers); clip_depth counts the active
 * Painter clip rectangles plus path-clip Layers.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_get_layer_depth(const libliui_core_canvas *canvas,
                                    uint32_t *out_depth);
LIBLIUI_API libliui_result
libliui_core_canvas_get_clip_depth(const libliui_core_canvas *canvas,
                                   uint32_t *out_depth);

/* Logical window content size and the current scale factor. */
LIBLIUI_API libliui_result
libliui_core_canvas_get_size(libliui_core_canvas *canvas,
                             float *out_width,
                             float *out_height,
                             float *out_scale);

/* Filled rectangle with rounded corners. radius must be >= 0. */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_rect(libliui_core_canvas *canvas,
                              libliui_rect rect,
                              libliui_color color,
                              float radius);

/* Rotated fill; angle is clockwise radians about the rect centre. */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_rect_rotated(libliui_core_canvas *canvas,
                                      libliui_rect rect,
                                      libliui_color color,
                                      float radius,
                                      float angle);

/* Filled rectangle with independent corner radii TL, TR, BR, BL. */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_rect_radii(libliui_core_canvas *canvas,
                                    libliui_rect rect,
                                    libliui_color color,
                                    const float *radii);

/* Stroked rounded rectangle; width must be > 0 and is in logical pixels. */
LIBLIUI_API libliui_result
libliui_core_canvas_stroke_rect(libliui_core_canvas *canvas,
                                libliui_rect rect,
                                libliui_color color,
                                float radius,
                                float width);

/* Rotated stroke; angle is clockwise radians about the rect centre. */
LIBLIUI_API libliui_result
libliui_core_canvas_stroke_rect_rotated(libliui_core_canvas *canvas,
                                        libliui_rect rect,
                                        libliui_color color,
                                        float radius,
                                        float width,
                                        float angle);

/* Vertical gradient from top to bottom inside a rounded rectangle. */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_rect_gradient(libliui_core_canvas *canvas,
                                       libliui_rect rect,
                                       libliui_color top,
                                       libliui_color bottom,
                                       float radius);

/* Horizontal gradient from left to right inside a rounded rectangle. */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_rect_gradient_horizontal(
    libliui_core_canvas *canvas,
    libliui_rect rect,
    libliui_color left,
    libliui_color right,
    float radius);

/* Gradient rotated by angle clockwise radians about the rect centre. */
LIBLIUI_API libliui_result
libliui_core_canvas_fill_rect_gradient_angled(
    libliui_core_canvas *canvas,
    libliui_rect rect,
    libliui_color start,
    libliui_color end,
    float radius,
    float angle);

/* A sheen band in window coordinates projected along unit axis (dx, dy). */
typedef struct libliui_core_shimmer {
    uint32_t struct_size; /* sizeof(libliui_core_shimmer) */
    float dx;
    float dy;
    float at;
    float half_width;
} libliui_core_shimmer;

LIBLIUI_API libliui_result
libliui_core_canvas_draw_shimmer(libliui_core_canvas *canvas,
                                 libliui_rect rect,
                                 libliui_color base,
                                 libliui_color highlight,
                                 float radius,
                                 const libliui_core_shimmer *band);

/*
 * One progress waveform inside rect: filled logical pixels from the left use
 * color, the remainder uses rest. amplitude >= 0, wavelength > 0; phase is
 * radians.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_wave(libliui_core_canvas *canvas,
                              libliui_rect rect,
                              float filled,
                              float amplitude,
                              float wavelength,
                              float phase,
                              libliui_color color,
                              libliui_color rest);

/*
 * One-physical-pixel rule inside rect: horizontal when width >= height,
 * otherwise vertical. The long axis follows rect.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_hairline(libliui_core_canvas *canvas,
                                  libliui_rect rect,
                                  libliui_color color);

/*
 * Ring arc inscribed in rect; thickness must be > 0. Angles are in radians,
 * clockwise from 12 o'clock.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_arc(libliui_core_canvas *canvas,
                             libliui_rect rect,
                             float thickness,
                             float start_angle,
                             float sweep_angle,
                             libliui_color color);

/* Soft shadow around rect; radius >= 0 and blur > 0 (logical pixels). */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_shadow(libliui_core_canvas *canvas,
                                libliui_rect rect,
                                libliui_color color,
                                float radius,
                                float blur);

/* Rotated shadow; angle is clockwise radians about the rect centre. */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_shadow_rotated(libliui_core_canvas *canvas,
                                        libliui_rect rect,
                                        libliui_color color,
                                        float radius,
                                        float blur,
                                        float angle);

/* Shadow with the rounded rect interior masked out. */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_shadow_cutout(libliui_core_canvas *canvas,
                                       libliui_rect rect,
                                       libliui_color color,
                                       float radius,
                                       float blur);

/*
 * Create a texture from premultiplied RGBA8 pixels (pitch in bytes; 0 means
 * width*4). The texture must be destroyed with libliui_core_texture_destroy
 * before its core application is destroyed. It can be drawn in later frames.
 * A recovery from Vulkan device loss invalidates previously created texture
 * handles: destroy remains safe, while drawing with them returns
 * INVALID_ARGUMENT.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_create_texture(libliui_core_canvas *canvas,
                                   uint32_t width, uint32_t height,
                                   const uint8_t *pixels, uint32_t pitch,
                                   libliui_core_texture **out_texture);

/*
 * Extended texture descriptor. pixels contains tightly-packed premultiplied
 * rows in color_space and pixel_format. pitch is bytes per row; 0 means
 * width * (4 for RGBA8, 8 for RGBA16F). RGBA16F rows contain IEEE-754 binary16
 * RGBA components. Color-space conversion is applied when sampled by the
 * renderer; SDR paths convert HDR/wide-gamut sources to sRGB with clipping,
 * while built-in HDR/WCG windows use the linear BT.2020 working space.
 */
typedef struct libliui_core_texture_desc {
    uint32_t struct_size; /* sizeof(libliui_core_texture_desc) */
    uint32_t width;
    uint32_t height;
    uint32_t color_space;  /* libliui_core_color_space */
    uint32_t pixel_format; /* libliui_core_pixel_format */
    uint32_t pitch;        /* bytes per row; 0 = width * texel size */
    const void *pixels;    /* premultiplied pixels */
} libliui_core_texture_desc;

LIBLIUI_API libliui_result
libliui_core_canvas_create_texture_ex(
    libliui_core_canvas *canvas,
    const libliui_core_texture_desc *desc,
    libliui_core_texture **out_texture);

/* Draw a texture with optional rounded corners, tint and clockwise rotation. */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_texture(libliui_core_canvas *canvas,
                                 const libliui_core_texture *texture,
                                 libliui_rect rect, libliui_color tint,
                                 float radius, float angle);

/*
 * Draws only the soft shadow of a texture's alpha mask. The caller can then
 * draw the texture itself with draw_texture; this keeps the effect reusable
 * for images, icons, and future alpha-mask sources.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_texture_shadow(
    libliui_core_canvas *canvas, const libliui_core_texture *texture,
    libliui_rect rect, const libliui_shadow *shadow);

LIBLIUI_API libliui_result
libliui_core_texture_get_size(const libliui_core_texture *texture,
                              uint32_t *out_width, uint32_t *out_height);

LIBLIUI_API void
libliui_core_texture_destroy(libliui_core_texture *texture);

/* Intersects the current clip with rect; every push must be matched by pop_clip. */
LIBLIUI_API libliui_result
libliui_core_canvas_push_clip(libliui_core_canvas *canvas, libliui_rect rect);
LIBLIUI_API libliui_result
libliui_core_canvas_pop_clip(libliui_core_canvas *canvas);

/* One line of UTF-8 text with its baseline at y; no automatic wrapping. */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_text(libliui_core_canvas *canvas,
                              float x,
                              float baseline,
                              const char *utf8,
                              uint32_t utf8_length,
                              const libliui_text_style *style);

/*
 * Same as draw_text, with an optional shared soft shadow. Passing NULL for
 * shadow is equivalent to draw_text; the text style layout is unchanged.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_text_shadow(libliui_core_canvas *canvas,
                                     float x, float baseline,
                                     const char *utf8,
                                     uint32_t utf8_length,
                                     const libliui_text_style *style,
                                     const libliui_shadow *shadow);

/* Measures one line of UTF-8 text in logical pixels without drawing it. */
LIBLIUI_API libliui_result
libliui_core_canvas_measure_text(libliui_core_canvas *canvas,
                                 const char *utf8,
                                 uint32_t utf8_length,
                                 const libliui_text_style *style,
                                 float *out_width);

/* Font ascent/descent and the resulting single-line box for a text style. */
LIBLIUI_API libliui_result
libliui_core_canvas_text_metrics(libliui_core_canvas *canvas,
                                 const libliui_text_style *style,
                                 libliui_core_text_metrics *out_metrics);

/*
 * One cell of fixed-grid text at a zero-based (column, row). span is the
 * number of columns occupied (>= 1; wide glyphs use 2). An empty utf8_length is
 * allowed for a blank cell; decorations still apply. Cells never wrap.
 */
typedef struct libliui_core_text_cell {
    uint32_t struct_size; /* sizeof(libliui_core_text_cell) */
    const char *utf8;
    uint32_t utf8_length;
    uint32_t column;
    uint32_t row;
    uint32_t span;
    libliui_text_style style;
} libliui_core_text_cell;

/*
 * Draws fixed-grid text. The (0,0) cell box starts at (x, y); each cell is
 * cell_width x cell_height logical pixels. Every cluster is shaped with the
 * Canvas fonts, centered in its span and vertically centered in the cell;
 * underline/strikethrough/overline span the full cell span. Glyphs are not
 * scaled: derive cell_width from the terminal font's advance (for example
 * measure_text on one representative glyph) and give wide clusters span 2.
 * The Canvas transform (including the legacy transform), clip, alpha and layers
 * follow the same rules as draw_text. cell_count == 0 is a no-op returning OK;
 * invalid cells are rejected before anything is drawn.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_text_cells(libliui_core_canvas *canvas,
                                    float x, float y,
                                    float cell_width, float cell_height,
                                    const libliui_core_text_cell *cells,
                                    uint32_t cell_count);

/*
 * Optional text-only glyph supersampling. factor is in [1, 4] and defaults
 * to 1; glyphs are rasterized at factor times the target resolution and
 * downsampled. This is independent of the window's device scale.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_set_text_oversample(libliui_core_canvas *canvas,
                                        float factor);

/*
 * Draws a built-in or registered SVG icon centered in rect. Unknown icon names
 * draw nothing and still return OK.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_draw_icon(libliui_core_canvas *canvas,
                              const char *name,
                              uint32_t name_length,
                              libliui_rect rect,
                              libliui_color color);

#ifdef __cplusplus
}
#endif
