#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/image/image.h"

namespace libliui::image {

struct Error {
    libliui_result code;
    std::string_view message;
};

[[nodiscard]] inline Error make_error(libliui_result code) noexcept {
    return Error{code, std::string_view{libliui_image_result_message(code)}};
}

class Image {
public:
    Image() = default;
    ~Image() {
        libliui_image_destroy(handle_);
    }
    Image(const Image &) = delete;
    Image &operator=(const Image &) = delete;
    Image(Image &&other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    Image &operator=(Image &&other) noexcept {
        if (this != &other) {
            libliui_image_destroy(handle_);
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

    std::uint32_t width() const noexcept {
        return libliui_image_width(handle_);
    }
    std::uint32_t height() const noexcept {
        return libliui_image_height(handle_);
    }
    std::span<const std::uint8_t> pixels() const noexcept {
        const std::uint8_t *data = libliui_image_pixels(handle_);
        const std::size_t size =
            static_cast<std::size_t>(width()) * height() * 4u;
        return data != nullptr ? std::span<const std::uint8_t>(data, size)
                               : std::span<const std::uint8_t>{};
    }

    [[nodiscard]] static std::expected<Image, Error>
    decode_png(std::span<const std::uint8_t> data) {
        if (data.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_image *handle = nullptr;
        const libliui_result result = libliui_image_decode_png(
            data.empty() ? nullptr : data.data(),
            static_cast<std::uint32_t>(data.size()), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Image{handle};
    }

    [[nodiscard]] static std::expected<Image, Error>
    create(std::uint32_t width, std::uint32_t height,
           std::span<const std::uint8_t> premultiplied_rgba) {
        if (premultiplied_rgba.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_image *handle = nullptr;
        const libliui_result result = libliui_image_create(
            width, height,
            premultiplied_rgba.empty() ? nullptr : premultiplied_rgba.data(),
            static_cast<std::uint32_t>(premultiplied_rgba.size()), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Image{handle};
    }

    [[nodiscard]] std::expected<std::vector<std::uint8_t>, Error>
    encode_png() const {
        libliui_image_buffer buffer{};
        buffer.struct_size = sizeof(buffer);
        const libliui_result result =
            libliui_image_encode_png(handle_, &buffer);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        std::vector<std::uint8_t> bytes;
        if (buffer.data != nullptr && buffer.length != 0) {
            const auto *begin = static_cast<const std::uint8_t *>(buffer.data);
            bytes.assign(begin, begin + buffer.length);
        }
        libliui_image_buffer_destroy(&buffer);
        return bytes;
    }

private:
    explicit Image(libliui_image *handle) noexcept : handle_(handle) {}

    libliui_image *handle_ = nullptr;
};

} // namespace libliui::image
