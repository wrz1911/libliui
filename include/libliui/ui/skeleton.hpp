#pragma once

#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/skeleton.h"

namespace libliui::ui {

struct SkeletonDesc {
    ThemeColor color = ThemeColor::fill;
    float radius = 0.0f;
};

inline std::expected<void, Error>
draw_skeleton(const Canvas &canvas, core::Rect rect,
              const SkeletonDesc &desc) {
    libliui_ui_skeleton_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.color = static_cast<std::uint32_t>(desc.color);
    public_desc.radius = desc.radius;
    return to_expected(libliui_ui_skeleton_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
