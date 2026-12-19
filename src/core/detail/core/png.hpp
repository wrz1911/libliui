#pragma once

#include <cstdint>
#include <cstdlib>
#include <limits>
#include <span>

#include <png.h>

namespace libliui::detail {

// Writes RGBA8 to a malloc-owned PNG in one compression pass. The
// simplified libpng API needs a buffer up front; a worst-case bound
// avoids its size-query pass, and a reported required size retries once.
inline bool encode_rgba8_png(std::span<const std::uint8_t> rgba,
                             std::uint32_t width,
                             std::uint32_t height, bool fast,
                             std::uint8_t *&out_data,
                             std::uint64_t &out_size) {
    if (width == 0 || height == 0 || out_data != nullptr ||
        out_size != 0) {
        return false;
    }
    if (rgba.size() !=
        static_cast<std::uint64_t>(width) * height * 4u) {
        return false;
    }
    const std::uint64_t scanline =
        static_cast<std::uint64_t>(width) * 4u + 1u;
    const std::uint64_t raw = scanline * height;
    const std::uint64_t zlib_bound =
        raw + (raw >> 12) + (raw >> 14) + (raw >> 25) + 13u;
    const std::uint64_t chunk_overhead =
        ((zlib_bound + 8191u) / 8192u + 2u) * 12u;
    const std::uint64_t bound =
        zlib_bound + chunk_overhead + 65536u;
    if (bound > static_cast<std::uint64_t>(
                    std::numeric_limits<png_alloc_size_t>::max())) {
        return false;
    }

    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = width;
    image.height = height;
    image.format = PNG_FORMAT_RGBA;
    image.flags = fast ? PNG_IMAGE_FLAG_FAST : 0;

    png_alloc_size_t capacity =
        static_cast<png_alloc_size_t>(bound);
    void *buffer = std::malloc(capacity);
    if (buffer == nullptr) {
        png_image_free(&image);
        return false;
    }
    png_alloc_size_t written = capacity;
    bool ok = png_image_write_to_memory(
                  &image, buffer, &written, 0, rgba.data(), 0, nullptr) !=
              0;
    if (!ok && written > capacity) {
        std::free(buffer);
        capacity = written;
        buffer = std::malloc(capacity);
        if (buffer == nullptr) {
            png_image_free(&image);
            return false;
        }
        written = capacity;
        ok = png_image_write_to_memory(
                 &image, buffer, &written, 0, rgba.data(), 0,
                 nullptr) != 0;
    }
    if (!ok || written == 0) {
        std::free(buffer);
        png_image_free(&image);
        return false;
    }
    png_image_free(&image);
    out_data = static_cast<std::uint8_t *>(buffer);
    out_size = static_cast<std::uint64_t>(written);
    return true;
}

} // namespace libliui::detail
