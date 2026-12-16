#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.h"
#include "libliui/core/error.hpp"

namespace libliui::core {

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

struct TextStyle {
    float size = 14.0f;
    Color color;
};

class Canvas {
public:
    struct Size {
        float width = 0.0f;
        float height = 0.0f;
        float scale = 1.0f;
    };

    [[nodiscard]] std::expected<Size, Error> size() const {
        float width = 0.0f, height = 0.0f, scale = 1.0f;
        const libliui_result result = libliui_core_canvas_get_size(handle_, &width, &height, &scale);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Size{width, height, scale};
    }

    [[nodiscard]] std::expected<void, Error>
    fill_rect(Rect rect, Color color, float radius = 0.0f) const {
        return to_expected(libliui_core_canvas_fill_rect(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a},
            radius));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_text(float x, float baseline, std::string_view text, TextStyle style) const {
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_text_style c_style{};
        c_style.struct_size = sizeof(c_style);
        c_style.size = style.size;
        c_style.color = libliui_color{style.color.r, style.color.g, style.color.b, style.color.a};
        return to_expected(libliui_core_canvas_draw_text(
            handle_,
            x,
            baseline,
            text.data(),
            static_cast<std::uint32_t>(text.size()),
            &c_style));
    }

private:
    friend class Window;
    explicit Canvas(libliui_core_canvas *handle) noexcept : handle_(handle) {}

    libliui_core_canvas *handle_ = nullptr;
};

} // namespace libliui::core
