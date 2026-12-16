#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/icons/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Rasterizes SVG into a caller-chosen width/height, preserving aspect ratio
 * and centering the image. Output is premultiplied RGBA8 (four bytes per
 * pixel). The caller initializes struct_size; release with
 * libliui_icons_raster_destroy.
 */
typedef struct libliui_icons_raster {
    uint32_t struct_size; /* sizeof(libliui_icons_raster) */
    uint32_t width;
    uint32_t height;
    void *pixels;
    uint32_t pixel_length;
} libliui_icons_raster;

LIBLIUI_ICONS_API const char *
libliui_icons_result_message(libliui_result result);

LIBLIUI_ICONS_API libliui_result
libliui_icons_rasterize_svg(const char *svg,
                            uint32_t svg_length,
                            uint32_t width,
                            uint32_t height,
                            libliui_icons_raster *out_raster);

LIBLIUI_ICONS_API void
libliui_icons_raster_destroy(libliui_icons_raster *raster);

#ifdef __cplusplus
}
#endif
