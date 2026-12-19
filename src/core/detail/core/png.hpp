#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>

#include <png.h>

namespace libliui::detail {

struct PngMemoryWriter {
    std::uint8_t *data = nullptr;
    std::size_t capacity = 0;
    std::size_t size = 0;
};

inline void png_write_memory(png_structp png, png_bytep data,
                             png_size_t length) {
    auto *writer =
        static_cast<PngMemoryWriter *>(png_get_io_ptr(png));
    if (writer->size + length > writer->capacity) {
        png_error(png, "png memory buffer exhausted");
        return;
    }
    std::memcpy(writer->data + writer->size, data, length);
    writer->size += length;
}

inline void png_flush_memory(png_structp) {}

inline bool encode_rgba8_png_level4(
    std::span<const std::uint8_t> rgba, std::uint32_t width,
    std::uint32_t height, std::uint8_t *&out_data,
    std::uint64_t &out_size) {
    const std::uint64_t scanline =
        static_cast<std::uint64_t>(width) * 4u + 1u;
    const std::uint64_t raw = scanline * height;
    const std::uint64_t zlib_bound =
        raw + (raw >> 12) + (raw >> 14) + (raw >> 25) + 13u;
    const std::uint64_t chunk_overhead =
        ((zlib_bound + 8191u) / 8192u + 2u) * 12u;
    const std::uint64_t bound =
        zlib_bound + chunk_overhead + (1u << 20);
    if (bound > static_cast<std::uint64_t>(
                    std::numeric_limits<png_alloc_size_t>::max())) {
        return false;
    }
    png_alloc_size_t capacity =
        static_cast<png_alloc_size_t>(bound);
    void *buffer = std::malloc(capacity);
    if (buffer == nullptr) {
        return false;
    }
    PngMemoryWriter writer{
        static_cast<std::uint8_t *>(buffer),
        static_cast<std::size_t>(capacity), 0};
    png_structp png = png_create_write_struct(
        PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (png == nullptr) {
        std::free(buffer);
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (info == nullptr) {
        png_destroy_write_struct(&png, nullptr);
        std::free(buffer);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        std::free(buffer);
        return false;
    }
    png_set_write_fn(png, &writer, png_write_memory, png_flush_memory);
    png_set_compression_level(png, 4);
    png_set_filter(png, PNG_FILTER_TYPE_BASE, PNG_FILTER_SUB);
    png_set_IHDR(png, info, width, height, 8, PNG_COLOR_TYPE_RGBA,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    for (std::uint32_t y = 0; y < height; ++y) {
        png_write_row(
            png,
            const_cast<png_bytep>(
                rgba.data() +
                static_cast<std::size_t>(y) * width * 4u));
    }
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    out_data = static_cast<std::uint8_t *>(buffer);
    out_size = static_cast<std::uint64_t>(writer.size);
    return true;
}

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
    if (!fast &&
        encode_rgba8_png_level4(rgba, width, height, out_data,
                                out_size)) {
        return true;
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
