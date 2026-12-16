#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/menu_button.h"

namespace libliui::ui {

struct MenuButtonDesc {
    std::string_view label;
    std::string_view icon;
    ButtonKind kind = ButtonKind::secondary;
    ButtonState state = ButtonState::none;
    float height = 0.0f;
};

struct MenuButtonSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_menu_button_desc, Error>
make_menu_button_desc(const MenuButtonDesc &desc) {
    if (desc.label.empty() ||
        desc.label.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        desc.icon.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_menu_button_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label = desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.kind = static_cast<std::uint32_t>(desc.kind);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.height = desc.height;
    return public_desc;
}
} // namespace detail

inline std::expected<MenuButtonSize, Error>
measure_menu_button(const Canvas &canvas, const MenuButtonDesc &desc) {
    auto public_desc = detail::make_menu_button_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_menu_button_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return MenuButtonSize{width, height};
}

inline std::expected<void, Error>
draw_menu_button(const Canvas &canvas, core::Rect rect,
                 const MenuButtonDesc &desc) {
    auto public_desc = detail::make_menu_button_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_menu_button_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
