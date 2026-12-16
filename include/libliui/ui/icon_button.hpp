#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/icon_button.h"

namespace libliui::ui {

enum class IconButtonState : std::uint32_t {
    none = LIBLIUI_UI_ICON_BUTTON_STATE_NONE,
    hovered = LIBLIUI_UI_ICON_BUTTON_STATE_HOVERED,
    pressed = LIBLIUI_UI_ICON_BUTTON_STATE_PRESSED,
    focused = LIBLIUI_UI_ICON_BUTTON_STATE_FOCUSED,
    disabled = LIBLIUI_UI_ICON_BUTTON_STATE_DISABLED,
};

constexpr IconButtonState operator|(IconButtonState a,
                                    IconButtonState b) noexcept {
    return static_cast<IconButtonState>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct IconButtonDesc {
    std::string_view icon;
    IconButtonState state = IconButtonState::none;
    bool active = false;
    float size = 0.0f;
    float icon_size = 0.0f;
};

struct IconButtonSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_icon_button_desc, Error>
make_icon_button_desc(const IconButtonDesc &desc) {
    if (desc.icon.empty() ||
        desc.icon.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_icon_button_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.icon = desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.active = desc.active;
    public_desc.size = desc.size;
    public_desc.icon_size = desc.icon_size;
    return public_desc;
}
} // namespace detail

inline std::expected<IconButtonSize, Error>
measure_icon_button(const Canvas &canvas, const IconButtonDesc &desc) {
    auto public_desc = detail::make_icon_button_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_icon_button_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return IconButtonSize{width, height};
}

inline std::expected<void, Error>
draw_icon_button(const Canvas &canvas, core::Rect rect,
                 const IconButtonDesc &desc) {
    auto public_desc = detail::make_icon_button_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_icon_button_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
