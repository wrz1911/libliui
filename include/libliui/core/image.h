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

/*
 * Image v0 is an immutable GPU image created from premultiplied RGBA8 pixels.
 * It is the Canvas Core image resource used by Paint; the legacy
 * libliui_core_texture remains a compatibility resource. Creation requires an
 * active Canvas because the renderer owns the GPU texture. The image must
 * outlive all draw calls that reference it. pitch is bytes per row; 0 means
 * width*4. A Vulkan device-loss recovery invalidates existing image handles;
 * destroy remains safe, while using one returns INVALID_STATE/INVALID_ARGUMENT.
 */
LIBLIUI_API libliui_result
libliui_core_image_create(libliui_core_canvas *canvas, uint32_t width,
                          uint32_t height, const uint8_t *pixels,
                          uint32_t pitch, libliui_core_image_filter filter,
                          libliui_core_image **out_image);
LIBLIUI_API void libliui_core_image_destroy(libliui_core_image *image);
LIBLIUI_API libliui_result
libliui_core_image_get_size(const libliui_core_image *image,
                            uint32_t *out_width, uint32_t *out_height);

#ifdef __cplusplus
}
#endif
