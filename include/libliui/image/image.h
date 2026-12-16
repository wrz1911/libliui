#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/image/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Remains valid until the image is destroyed and not referenced elsewhere. */
typedef struct libliui_image libliui_image;

/*
 * Owns a codec output buffer. Initialize with struct_size set and data/length
 * zero; libliui_image_buffer_destroy releases and clears it.
 */
typedef struct libliui_image_buffer {
    uint32_t struct_size; /* sizeof(libliui_image_buffer) */
    void *data;
    uint32_t length;
} libliui_image_buffer;

LIBLIUI_IMAGE_API const char *
libliui_image_result_message(libliui_result result);

/*
 * Decodes a PNG into 8-bit premultiplied RGBA. Only PNG is supported; other
 * formats return LIBLIUI_RESULT_UNSUPPORTED. Images are limited to 8192 px per
 * dimension and 32 Mi pixels.
 */
LIBLIUI_IMAGE_API libliui_result
libliui_image_decode_png(const void *data,
                         uint32_t length,
                         libliui_image **out_image);

/*
 * Creates an image from caller-owned 8-bit premultiplied RGBA pixels laid out
 * row-major without padding. length must equal width * height * 4.
 */
LIBLIUI_IMAGE_API libliui_result
libliui_image_create(uint32_t width,
                     uint32_t height,
                     const uint8_t *premultiplied_rgba,
                     uint32_t length,
                     libliui_image **out_image);

LIBLIUI_IMAGE_API void
libliui_image_destroy(libliui_image *image);

LIBLIUI_IMAGE_API uint32_t
libliui_image_width(const libliui_image *image);

LIBLIUI_IMAGE_API uint32_t
libliui_image_height(const libliui_image *image);

/* Premultiplied RGBA8, 4 bytes per pixel, row-major without padding. */
LIBLIUI_IMAGE_API const uint8_t *
libliui_image_pixels(const libliui_image *image);

/*
 * Encodes the image as an 8-bit straight-alpha RGBA PNG. On success
 * out_buffer owns the encoded bytes; release it with
 * libliui_image_buffer_destroy.
 */
LIBLIUI_IMAGE_API libliui_result
libliui_image_encode_png(const libliui_image *image,
                         libliui_image_buffer *out_buffer);

LIBLIUI_IMAGE_API void
libliui_image_buffer_destroy(libliui_image_buffer *buffer);

#ifdef __cplusplus
}
#endif
