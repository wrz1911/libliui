#pragma once

#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_gradient libliui_core_gradient;

/*
 * One gradient stop. Offsets are in [0, 1]; colors are straight sRGB values.
 * The stop array is copied and stably sorted by offset, so equal offsets keep
 * their input order. Before the first stop and after the last stop the
 * gradient holds that stop's color.
 */
typedef struct libliui_core_gradient_stop {
    float offset;
    libliui_color color;
} libliui_core_gradient_stop;

typedef struct libliui_core_gradient_desc {
    uint32_t struct_size; /* sizeof(libliui_core_gradient_desc) */
    const libliui_core_gradient_stop *stops;
    uint32_t stop_count;
} libliui_core_gradient_desc;

/*
 * Creates an immutable gradient resource shared by Paint values. Creation
 * requires an active Canvas because the renderer owns the LUT texture; at
 * least two finite valid stops is required. The gradient must outlive every
 * draw that references it. A Vulkan device-loss recovery invalidates existing
 * gradient handles: destroy remains safe, while using one returns an error.
 */
LIBLIUI_API libliui_result
libliui_core_gradient_create(libliui_core_canvas *canvas,
                             const libliui_core_gradient_desc *desc,
                             libliui_core_gradient **out_gradient);
LIBLIUI_API void
libliui_core_gradient_destroy(libliui_core_gradient *gradient);

#ifdef __cplusplus
}
#endif
