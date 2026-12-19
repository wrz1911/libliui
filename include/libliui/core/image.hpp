#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <utility>

#include "libliui/core/canvas.hpp"
#include "libliui/core/image.h"

namespace libliui::core {

enum class ImageFilter {
    nearest = LIBLIUI_CORE_IMAGE_FILTER_NEAREST,
    linear = LIBLIUI_CORE_IMAGE_FILTER_LINEAR,
};

enum class ImageWrap {
    clamp_to_edge = LIBLIUI_CORE_IMAGE_WRAP_CLAMP_TO_EDGE,
    repeat = LIBLIUI_CORE_IMAGE_WRAP_REPEAT,
    mirror_repeat = LIBLIUI_CORE_IMAGE_WRAP_MIRROR_REPEAT,
};

struct ImageSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

class Image {
public:
    Image() = default;

    static std::expected<Image, Error>
    create(const Canvas &canvas, std::uint32_t width, std::uint32_t height,
           std::span<const std::uint8_t> pixels, std::uint32_t pitch = 0,
           ImageFilter filter = ImageFilter::linear) {
        if (width != 0 && height != 0) {
            const std::uint64_t row =
                static_cast<std::uint64_t>(width) * 4u;
            const std::uint64_t stride = pitch == 0 ? row : pitch;
            if (stride < row ||
                static_cast<std::uint64_t>(pixels.size()) <
                    static_cast<std::uint64_t>(height) * stride) {
                return std::unexpected(
                    make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
            }
        }
        libliui_core_image *handle = nullptr;
        const libliui_result result = libliui_core_image_create(
            canvas.native_handle(), width, height, pixels.data(), pitch,
            static_cast<libliui_core_image_filter>(filter), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Image(handle);
    }

    static std::expected<Image, Error>
    create_ex(const Canvas &canvas, std::uint32_t width,
              std::uint32_t height,
              std::span<const std::uint8_t> pixels, std::uint32_t pitch,
              ImageFilter filter, ColorSpace color_space,
              PixelFormat pixel_format,
              ImageWrap wrap = ImageWrap::clamp_to_edge,
              bool mipmap = false) {
        const std::uint64_t bytes_per_pixel =
            pixel_format == PixelFormat::rgba8
                ? 4u
                : pixel_format == PixelFormat::rgba16f ? 8u : 0u;
        if (width == 0 || height == 0 || bytes_per_pixel == 0) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const std::uint64_t row =
            static_cast<std::uint64_t>(width) * bytes_per_pixel;
        const std::uint64_t stride = pitch == 0 ? row : pitch;
        if (row > std::numeric_limits<std::uint32_t>::max() ||
            stride < row ||
            static_cast<std::uint64_t>(pixels.size()) <
                static_cast<std::uint64_t>(height) * stride) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_image_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.width = width;
        desc.height = height;
        desc.color_space = static_cast<std::uint32_t>(color_space);
        desc.pixel_format = static_cast<std::uint32_t>(pixel_format);
        desc.filter = static_cast<std::uint32_t>(filter);
        desc.pitch = pitch;
        desc.pixels = pixels.data();
        desc.wrap = static_cast<std::uint32_t>(wrap);
        desc.mipmap = mipmap ? 1u : 0u;
        libliui_core_image *handle = nullptr;
        const libliui_result result =
            libliui_core_image_create_ex(
                canvas.native_handle(), &desc, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Image(handle);
    }

    ~Image() {
        if (handle_ != nullptr) {
            libliui_core_image_destroy(handle_);
        }
    }

    Image(const Image &) = delete;
    Image &operator=(const Image &) = delete;

    Image(Image &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Image &operator=(Image &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_image_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] libliui_core_image *native_handle() const noexcept {
        return handle_;
    }

    [[nodiscard]] std::expected<ImageSize, Error> size() const {
        std::uint32_t width = 0, height = 0;
        const libliui_result result =
            libliui_core_image_get_size(handle_, &width, &height);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return ImageSize{width, height};
    }

private:
    explicit Image(libliui_core_image *handle) noexcept : handle_(handle) {}
    libliui_core_image *handle_ = nullptr;
};

} // namespace libliui::core
