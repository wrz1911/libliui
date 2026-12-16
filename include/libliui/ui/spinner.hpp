#pragma once

#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/spinner.h"

namespace libliui::ui {

struct SpinnerDesc {
    ThemeColor color = ThemeColor::accent;
    float thickness = 2.0f;
    float phase = 0.0f;
};

inline std::expected<void, Error>
draw_spinner(const Canvas &canvas, core::Rect rect, const SpinnerDesc &desc) {
    libliui_ui_spinner_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.color = static_cast<std::uint32_t>(desc.color);
    public_desc.thickness = desc.thickness;
    public_desc.phase = desc.phase;
    return to_expected(libliui_ui_spinner_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
