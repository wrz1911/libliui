// Original libliui optional SVG rasterization module. It uses the vendored
// nanosvg headers already registered in NOTICE.md and licenses/nanosvg-zlib.txt.

#define NANOSVG_IMPLEMENTATION
#include <nanosvg.h>
#define NANOSVGRAST_IMPLEMENTATION
#include <nanosvgrast.h>

#include "libliui/icons/svg.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t max_raster_dim = 8192;
constexpr std::uint64_t max_raster_pixels = 32ull << 20;

bool valid_dimensions(std::uint32_t width, std::uint32_t height) noexcept {
    return width > 0 && height > 0 && width <= max_raster_dim &&
           height <= max_raster_dim &&
           static_cast<std::uint64_t>(width) * height <= max_raster_pixels;
}

void premultiply_rgba(std::span<std::uint8_t> rgba) noexcept {
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
        const std::uint32_t alpha = rgba[i + 3];
        const std::uint32_t t0 = rgba[i + 0] * alpha + 128u;
        const std::uint32_t t1 = rgba[i + 1] * alpha + 128u;
        const std::uint32_t t2 = rgba[i + 2] * alpha + 128u;
        rgba[i + 0] = static_cast<std::uint8_t>((t0 + (t0 >> 8)) >> 8);
        rgba[i + 1] = static_cast<std::uint8_t>((t1 + (t1 >> 8)) >> 8);
        rgba[i + 2] = static_cast<std::uint8_t>((t2 + (t2 >> 8)) >> 8);
    }
}

struct ImageDeleter {
    void operator()(NSVGimage *image) const noexcept {
        if (image != nullptr) {
            nsvgDelete(image);
        }
    }
};

struct RasterizerDeleter {
    void operator()(NSVGrasterizer *rasterizer) const noexcept {
        if (rasterizer != nullptr) {
            nsvgDeleteRasterizer(rasterizer);
        }
    }
};

} // namespace

extern "C" const char *
libliui_icons_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported icon operation";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "icon/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal icon error";
    }
    return "unknown icon error";
}

extern "C" libliui_result
libliui_icons_rasterize_svg(const char *svg,
                            uint32_t svg_length,
                            uint32_t width,
                            uint32_t height,
                            libliui_icons_raster *out_raster) {
    if (out_raster == nullptr ||
        out_raster->struct_size < sizeof(*out_raster) ||
        (svg == nullptr && svg_length != 0) || svg_length == 0 ||
        !valid_dimensions(width, height)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_raster->width = 0;
    out_raster->height = 0;
    out_raster->pixels = nullptr;
    out_raster->pixel_length = 0;
    try {
        std::string source(svg, svg_length);
        std::unique_ptr<NSVGimage, ImageDeleter> image(
            nsvgParse(source.data(), "px", 96));
        if (!image || image->width <= 0.0f || image->height <= 0.0f) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const float scale =
            std::min(static_cast<float>(width) / image->width,
                     static_cast<float>(height) / image->height);
        if (!std::isfinite(scale) || scale <= 0.0f) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const float rendered_width = image->width * scale;
        const float rendered_height = image->height * scale;
        const float offset_x = (static_cast<float>(width) - rendered_width) *
                               0.5f;
        const float offset_y =
            (static_cast<float>(height) - rendered_height) * 0.5f;
        std::vector<std::uint8_t> pixels(
            static_cast<std::size_t>(width) * height * 4u, 0);
        std::unique_ptr<NSVGrasterizer, RasterizerDeleter> rasterizer(
            nsvgCreateRasterizer());
        if (!rasterizer) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        nsvgRasterize(rasterizer.get(), image.get(), offset_x, offset_y,
                      scale, pixels.data(), width, height, width * 4);
        premultiply_rgba(pixels);
        void *allocated = std::malloc(pixels.size());
        if (allocated == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::copy(pixels.begin(), pixels.end(),
                  static_cast<std::uint8_t *>(allocated));
        out_raster->width = width;
        out_raster->height = height;
        out_raster->pixels = allocated;
        out_raster->pixel_length =
            static_cast<std::uint32_t>(pixels.size());
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_icons_raster_destroy(libliui_icons_raster *raster) {
    if (raster == nullptr) {
        return;
    }
    std::free(raster->pixels);
    raster->pixels = nullptr;
    raster->width = 0;
    raster->height = 0;
    raster->pixel_length = 0;
}
