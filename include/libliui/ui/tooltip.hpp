#pragma once

#include <cstdint>
#include <expected>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/tooltip.h"

namespace libliui::ui {

struct TooltipDesc {
    std::string_view text;
};

struct TooltipSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<TooltipSize, Error>
measure_tooltip(const Canvas &canvas, const TooltipDesc &desc) {
    libliui_ui_tooltip_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.text = desc.text.empty() ? nullptr : desc.text.data();
    public_desc.text_length =
        static_cast<std::uint32_t>(desc.text.size());
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_tooltip_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TooltipSize{width, height};
}

inline std::expected<void, Error>
draw_tooltip(const Canvas &canvas, core::Rect rect,
             const TooltipDesc &desc) {
    libliui_ui_tooltip_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.text = desc.text.empty() ? nullptr : desc.text.data();
    public_desc.text_length =
        static_cast<std::uint32_t>(desc.text.size());
    return to_expected(libliui_ui_tooltip_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
