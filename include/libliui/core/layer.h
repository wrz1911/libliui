#pragma once

#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/material.h"
#include "libliui/core/path.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_layer libliui_core_layer;

typedef enum libliui_core_layer_blend {
    LIBLIUI_CORE_LAYER_BLEND_NORMAL = 0,
    LIBLIUI_CORE_LAYER_BLEND_ADD = 1,
    LIBLIUI_CORE_LAYER_BLEND_MULTIPLY = 2,
    LIBLIUI_CORE_LAYER_BLEND_SCREEN = 3,
    LIBLIUI_CORE_LAYER_BLEND_DESTINATION_OVER = 4,
    LIBLIUI_CORE_LAYER_BLEND_DESTINATION_OUT = 5,
    LIBLIUI_CORE_LAYER_BLEND_SOURCE_ATOP = 6,
    LIBLIUI_CORE_LAYER_BLEND_XOR = 7,
    LIBLIUI_CORE_LAYER_BLEND_SOURCE_IN = 8,
    LIBLIUI_CORE_LAYER_BLEND_SOURCE_OUT = 9,
    LIBLIUI_CORE_LAYER_BLEND_DESTINATION_IN = 10,
    LIBLIUI_CORE_LAYER_BLEND_DESTINATION_ATOP = 11,
    LIBLIUI_CORE_LAYER_BLEND_COPY = 12
} libliui_core_layer_blend;

typedef enum libliui_core_layer_state_flag {
    LIBLIUI_CORE_LAYER_STATE_HAS_MASK = 1u << 0,
    LIBLIUI_CORE_LAYER_STATE_HAS_MATERIAL = 1u << 1,
    LIBLIUI_CORE_LAYER_STATE_HAS_TEXTURE = 1u << 2
} libliui_core_layer_state_flag;

typedef struct libliui_core_layer_state {
    uint32_t struct_size;
    libliui_rect bounds; /* logical bounds last set by begin_layer */
    float alpha;
    float blur;
    libliui_core_layer_blend blend_mode;
    uint32_t flags; /* libliui_core_layer_state_flag */
    /* Appended: color space encoded into the offscreen texture. */
    uint32_t color_space; /* libliui_core_color_space */
} libliui_core_layer_state;


/*
 * Layer v0 is a full-content offscreen render target. Create it from an active
 * Canvas and keep it alive past the frame that composites it. During
 * begin_layer/end_layer, drawing is redirected to the layer; end_layer
 * composites it at (0,0) with the layer alpha. Layers may be nested.
 * Parent transform is inherited for drawing but restored at end; parent clip
 * and alpha apply when the layer is composited, not while it records.
 * A Vulkan device-loss recovery invalidates existing layers (their offscreen
 * contents are lost); destroy remains safe, while using one returns
 * INVALID_STATE.
 */
LIBLIUI_API libliui_result
libliui_core_layer_create(libliui_core_canvas *canvas,
                          libliui_core_layer **out);
LIBLIUI_API void libliui_core_layer_destroy(libliui_core_layer *layer);
LIBLIUI_API libliui_result
libliui_core_layer_set_alpha(libliui_core_layer *layer, float alpha);
/*
 * Sets a Gaussian blur radius in logical pixels, applied when the layer is
 * composited. Zero disables the filter. The layer content itself is unchanged.
 */
LIBLIUI_API libliui_result
libliui_core_layer_set_blur(libliui_core_layer *layer, float radius);
/*
 * Sets the color space encoded into the offscreen texture. The default is
 * LINEAR_BT2020 (the working space). sRGB content is rendered as sRGB and
 * decoded on composite; HDR spaces are encoded and decoded on composite.
 * Material filters require LINEAR_BT2020; blur converts samples to working
 * space before filtering.
 */
LIBLIUI_API libliui_result
libliui_core_layer_set_color_space(libliui_core_layer *layer,
                                   libliui_core_color_space color_space);
/*
 * Sets the layer composite blend mode. Mode is applied when the layer is
 * drawn into its parent; it also applies to mask/blur/material composite
 * paths. Normal uses premultiplied source-over. Modes 8..12 are full-content
 * Porter-Duff operations (source-in/out, destination-in/atop, copy) and
 * affect only the layer's composite region: use a full-canvas layer for
 * Canvas-wide clear-outside-source semantics.
 */
LIBLIUI_API libliui_result
libliui_core_layer_set_blend(libliui_core_layer *layer,
                             libliui_core_layer_blend mode);
/* Reads the layer's current composite state for inspection/debugging. */
LIBLIUI_API libliui_result
libliui_core_layer_get_state(const libliui_core_layer *layer,
                             libliui_core_layer_state *out_state);
/*
 * Sets a path mask for the layer composite. Mask coordinates are in the
 * Canvas local space at begin_layer; pass NULL to clear the mask. The path is
 * copied, so it may be destroyed after this call.
 */
LIBLIUI_API libliui_result
libliui_core_layer_set_mask(libliui_core_layer *layer,
                            const libliui_core_path *mask);
/* NULL clears the filter; otherwise the material must use the same renderer. */
LIBLIUI_API libliui_result
libliui_core_layer_set_material(libliui_core_layer *layer,
                                const libliui_core_material *material);

LIBLIUI_API libliui_result
libliui_core_canvas_begin_layer(libliui_core_canvas *canvas,
                                libliui_core_layer *layer);
/*
 * Bounds variant: bounds is in the current Canvas local coordinate space and
 * is transformed to a window-space AABB for the offscreen region. The AABB is
 * inherited by layer setup; it is not a per-draw clip, but the render texture
 * naturally clips content outside its region.
 */
LIBLIUI_API libliui_result
libliui_core_canvas_begin_layer_bounds(libliui_core_canvas *canvas,
                                       libliui_core_layer *layer,
                                       libliui_rect bounds);
LIBLIUI_API libliui_result
libliui_core_canvas_end_layer(libliui_core_canvas *canvas);

#ifdef __cplusplus
}
#endif
