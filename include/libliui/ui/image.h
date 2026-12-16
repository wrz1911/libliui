#pragma once

#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only texture image. width/height <= 0 use the texture dimensions;
 * radius is in logical pixels; a zero tint (all components 0) means opaque
 * white. No hit testing, source rect, or decoding events are provided.
 */
typedef struct libliui_ui_image_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_image_desc) */
    const libliui_core_texture *texture;
    float width;
    float height;
    float radius;
    libliui_color tint;
} libliui_ui_image_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_image_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_image_desc *desc,
                         float *out_width, float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_image_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_image_desc *desc,
                      libliui_rect rect);

#ifdef __cplusplus
}
#endif
