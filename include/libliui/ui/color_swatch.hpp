#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/color_swatch.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class ColorSwatchState : std::uint32_t {
    none = LIBLIUI_UI_COLOR_SWATCH_STATE_NONE,
    hovered = LIBLIUI_UI_COLOR_SWATCH_STATE_HOVERED,
    focused = LIBLIUI_UI_COLOR_SWATCH_STATE_FOCUSED,
    disabled = LIBLIUI_UI_COLOR_SWATCH_STATE_DISABLED,
};

constexpr ColorSwatchState operator|(ColorSwatchState a,
                                     ColorSwatchState b) noexcept {
    return static_cast<ColorSwatchState>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct ColorSwatchDesc {
    core::Color color;
    ColorSwatchState state = ColorSwatchState::none;
    bool selected = false;
    float size = 0.0f;
};

struct ColorSwatchSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline libliui_ui_color_swatch_desc
make_color_swatch_desc(const ColorSwatchDesc &desc) {
    libliui_ui_color_swatch_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.color =
        libliui_color{desc.color.r, desc.color.g, desc.color.b,
                      desc.color.a};
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.selected = desc.selected;
    public_desc.size = desc.size;
    return public_desc;
}
} // namespace detail

inline std::expected<ColorSwatchSize, Error>
measure_color_swatch(const Canvas &canvas, const ColorSwatchDesc &desc) {
    const libliui_ui_color_swatch_desc public_desc =
        detail::make_color_swatch_desc(desc);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_color_swatch_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ColorSwatchSize{width, height};
}

inline std::expected<void, Error>
draw_color_swatch(const Canvas &canvas, core::Rect rect,
                  const ColorSwatchDesc &desc) {
    const libliui_ui_color_swatch_desc public_desc =
        detail::make_color_swatch_desc(desc);
    return to_expected(libliui_ui_color_swatch_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
