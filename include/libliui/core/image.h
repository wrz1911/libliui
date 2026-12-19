#pragma once

#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_image libliui_core_image;

typedef enum libliui_core_image_filter {
    LIBLIUI_CORE_IMAGE_FILTER_NEAREST = 0,
    LIBLIUI_CORE_IMAGE_FILTER_LINEAR = 1
} libliui_core_image_filter;

typedef enum libliui_core_image_wrap {
    LIBLIUI_CORE_IMAGE_WRAP_CLAMP_TO_EDGE = 0,
    LIBLIUI_CORE_IMAGE_WRAP_REPEAT = 1,
    LIBLIUI_CORE_IMAGE_WRAP_MIRROR_REPEAT = 2
} libliui_core_image_wrap;

/*
 * Image v0 is an immutable GPU image created from premultiplied pixels.
 * libliui_core_image_create is the RGBA8/sRGB shortcut. The extended
 * descriptor accepts RGBA8 or RGBA16F premultiplied pixels in the declared
 * color space; pitch 0 means width * texel size (4 or 8 bytes).
 * It is the Canvas Core image resource used by Paint; the legacy
 * libliui_core_texture remains a compatibility resource. Creation requires an
 * active Canvas because the renderer owns the GPU texture. The image must
 * outlive all draw calls that reference it. For the shortcut, pitch is bytes
 * per row; 0 means width*4. A Vulkan device-loss recovery invalidates existing image handles;
 * destroy remains safe, while using one returns INVALID_STATE/INVALID_ARGUMENT.
 */
LIBLIUI_API libliui_result
libliui_core_image_create(libliui_core_canvas *canvas, uint32_t width,
                          uint32_t height, const uint8_t *pixels,
                          uint32_t pitch, libliui_core_image_filter filter,
                          libliui_core_image **out_image);

/*
 * Extended image descriptor. filter selects nearest/linear sampling.
 * color_space and pixel_format use the values declared in canvas.h.
 * The source pixels are premultiplied in the declared color space.
 */
typedef struct libliui_core_image_desc {
    uint32_t struct_size; /* sizeof(libliui_core_image_desc) */
    uint32_t width;
    uint32_t height;
    uint32_t color_space;  /* libliui_core_color_space */
    uint32_t pixel_format; /* libliui_core_pixel_format */
    uint32_t filter;       /* libliui_core_image_filter */
    uint32_t pitch;        /* bytes per row; 0 = width * texel size */
    const void *pixels;    /* premultiplied pixels */
    /* Appended; older descriptors default to clamp-to-edge and no mipmaps. */
    uint32_t wrap;         /* libliui_core_image_wrap */
    uint32_t mipmap;       /* 0 = single level, 1 = generate mip chain */
} libliui_core_image_desc;

LIBLIUI_API libliui_result
libliui_core_image_create_ex(libliui_core_canvas *canvas,
                             const libliui_core_image_desc *desc,
                             libliui_core_image **out_image);
LIBLIUI_API void libliui_core_image_destroy(libliui_core_image *image);
LIBLIUI_API libliui_result
libliui_core_image_get_size(const libliui_core_image *image,
                            uint32_t *out_width, uint32_t *out_height);

#ifdef __cplusplus
}
#endif
