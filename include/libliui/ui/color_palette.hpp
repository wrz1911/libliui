#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/color_palette.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct ColorPaletteDesc {
    std::span<const core::Color> colors;
    std::uint32_t columns = 0;
    int selected = -1;
    int hovered = -1;
    int focused = -1;
    float swatch_size = 0.0f;
};

struct ColorPaletteSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct ColorPaletteView {
    std::vector<libliui_color> colors;
    libliui_ui_color_palette_desc desc{};
};

inline std::expected<ColorPaletteView, Error>
make_color_palette_desc(const ColorPaletteDesc &desc) {
    if (desc.colors.empty() ||
        desc.colors.size() > static_cast<std::size_t>(UINT32_MAX)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    ColorPaletteView view;
    view.colors.reserve(desc.colors.size());
    for (const core::Color &color : desc.colors) {
        view.colors.push_back(libliui_color{color.r, color.g, color.b,
                                            color.a});
    }
    view.desc.struct_size = sizeof(view.desc);
    view.desc.colors = view.colors.data();
    view.desc.color_count =
        static_cast<std::uint32_t>(view.colors.size());
    view.desc.columns = desc.columns;
    view.desc.selected = desc.selected;
    view.desc.hovered = desc.hovered;
    view.desc.focused = desc.focused;
    view.desc.swatch_size = desc.swatch_size;
    return view;
}
} // namespace detail

inline std::expected<ColorPaletteSize, Error>
measure_color_palette(const Canvas &canvas,
                      const ColorPaletteDesc &desc) {
    auto view = detail::make_color_palette_desc(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_color_palette_measure(
        canvas.native_handle(), &view->desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ColorPaletteSize{width, height};
}

inline std::expected<void, Error>
draw_color_palette(const Canvas &canvas, core::Rect rect,
                   const ColorPaletteDesc &desc) {
    auto view = detail::make_color_palette_desc(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    return to_expected(libliui_ui_color_palette_draw(
        canvas.native_handle(), &view->desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
