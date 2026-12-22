#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/text.h"
#include "libliui/core/text_layout.hpp"

namespace libliui::core {

inline std::expected<std::uint32_t, Error>
grapheme_next(std::string_view text, std::uint32_t offset) {
    std::uint32_t result = 0;
    const libliui_result status = libliui_core_text_grapheme_next(
        text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()), offset, &result);
    if (status != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(status));
    }
    return result;
}

inline std::expected<std::uint32_t, Error>
grapheme_prev(std::string_view text, std::uint32_t offset) {
    std::uint32_t result = 0;
    const libliui_result status = libliui_core_text_grapheme_prev(
        text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()), offset, &result);
    if (status != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(status));
    }
    return result;
}

inline std::expected<std::uint32_t, Error>
grapheme_floor(std::string_view text, std::uint32_t offset) {
    std::uint32_t result = 0;
    const libliui_result status = libliui_core_text_grapheme_floor(
        text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()), offset, &result);
    if (status != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(status));
    }
    return result;
}

inline std::expected<std::uint32_t, Error>
grapheme_ceil(std::string_view text, std::uint32_t offset) {
    std::uint32_t result = 0;
    const libliui_result status = libliui_core_text_grapheme_ceil(
        text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()), offset, &result);
    if (status != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(status));
    }
    return result;
}

class Text {
public:
    Text() = default;

    static std::expected<Text, Error> create(std::span<const TextRun> runs,
                                              float max_width) {
        auto public_runs = detail::public_text_runs(runs);
        if (!public_runs) {
            return std::unexpected(public_runs.error());
        }
        libliui_core_text *handle = nullptr;
        const libliui_result result = libliui_core_text_create(
            public_runs->data(), static_cast<std::uint32_t>(public_runs->size()),
            max_width, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Text(handle);
    }

    static std::expected<Text, Error>
    create(std::string_view text, TextStyle style, float max_width,
           std::uint32_t tag = 0) {
        const TextRun run{text, style, tag};
        return create(std::span<const TextRun>(&run, 1), max_width);
    }

    ~Text() {
        if (handle_ != nullptr) {
            libliui_core_text_destroy(handle_);
        }
    }

    Text(const Text &) = delete;
    Text &operator=(const Text &) = delete;

    Text(Text &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Text &operator=(Text &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_text_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] libliui_core_text *native_handle() const noexcept {
        return handle_;
    }

    [[nodiscard]] std::string_view utf8() const {
        const char *data = nullptr;
        std::uint32_t length = 0;
        if (libliui_core_text_get_utf8(handle_, &data, &length) !=
                LIBLIUI_RESULT_OK ||
            data == nullptr) {
            return {};
        }
        return std::string_view(data, length);
    }

    [[nodiscard]] std::expected<float, Error> max_width() const {
        float value = 0.0f;
        const libliui_result result =
            libliui_core_text_get_max_width(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return value;
    }

    [[nodiscard]] std::expected<TextLayout, Error>
    measure(const Canvas &canvas) const {
        libliui_core_text_layout layout{};
        layout.struct_size = sizeof(layout);
        const libliui_result result =
            libliui_core_text_measure(handle_, canvas.native_handle(), &layout);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return TextLayout{layout.width, layout.height, layout.line_count};
    }

    [[nodiscard]] std::expected<TextLayout, Error>
    draw(const Canvas &canvas, float x, float y) const {
        return draw_impl(canvas, x, y);
    }

    [[nodiscard]] std::expected<Path, Error>
    outline(const Canvas &canvas, float x, float y) const {
        auto path = Path::create();
        if (!path) {
            return std::unexpected(path.error());
        }
        const libliui_result result = libliui_core_text_outline(
            handle_, canvas.native_handle(), x, y,
            path->native_handle());
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return std::move(*path);
    }

    [[nodiscard]] std::expected<bool, Error>
    outline_supported(const Canvas &canvas) const {
        bool supported = false;
        const libliui_result result =
            libliui_core_text_outline_supported(
                handle_, canvas.native_handle(), &supported);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return supported;
    }

    [[nodiscard]] std::expected<TextHit, Error>
    hit_test(const Canvas &canvas, float x, float y) const {
        bool hit = false;
        std::uint32_t tag = 0;
        const libliui_result result = libliui_core_text_hit_test(
            handle_, canvas.native_handle(), x, y, &hit, &tag);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return TextHit{hit, tag};
    }

    [[nodiscard]] std::expected<TextPosition, Error>
    position_at(const Canvas &canvas, float x, float y) const {
        bool hit = false;
        std::uint32_t byte_offset = 0;
        const libliui_result result = libliui_core_text_position(
            handle_, canvas.native_handle(), x, y, &hit, &byte_offset);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return TextPosition{hit, byte_offset};
    }

    [[nodiscard]] std::expected<std::vector<Rect>, Error>
    selection_rects(const Canvas &canvas, std::uint32_t start_byte,
                    std::uint32_t end_byte) const {
        std::vector<Rect> rects;
        const libliui_result result = libliui_core_text_selection(
            handle_, canvas.native_handle(), start_byte, end_byte,
            [](void *userdata, libliui_rect rect) {
                static_cast<std::vector<Rect> *>(userdata)->push_back(
                    Rect{rect.x, rect.y, rect.width, rect.height});
            },
            &rects);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return rects;
    }

private:
    explicit Text(libliui_core_text *handle) noexcept : handle_(handle) {}

    [[nodiscard]] std::expected<TextLayout, Error>
    draw_impl(const Canvas &canvas, float x, float y) const {
        libliui_core_text_layout layout{};
        layout.struct_size = sizeof(layout);
        const libliui_result result = libliui_core_text_draw(
            handle_, canvas.native_handle(), x, y, &layout);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return TextLayout{layout.width, layout.height, layout.line_count};
    }

    libliui_core_text *handle_ = nullptr;
};

} // namespace libliui::core
