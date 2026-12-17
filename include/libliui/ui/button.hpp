#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/button.h"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class ButtonKind : std::uint32_t {
    primary = LIBLIUI_UI_BUTTON_PRIMARY,
    secondary = LIBLIUI_UI_BUTTON_SECONDARY,
    ghost = LIBLIUI_UI_BUTTON_GHOST,
    tonal = LIBLIUI_UI_BUTTON_TONAL,
    danger = LIBLIUI_UI_BUTTON_DANGER,
};

enum class ButtonState : std::uint32_t {
    none = LIBLIUI_UI_BUTTON_STATE_NONE,
    hovered = LIBLIUI_UI_BUTTON_STATE_HOVERED,
    pressed = LIBLIUI_UI_BUTTON_STATE_PRESSED,
    focused = LIBLIUI_UI_BUTTON_STATE_FOCUSED,
    disabled = LIBLIUI_UI_BUTTON_STATE_DISABLED,
};

constexpr ButtonState operator|(ButtonState a, ButtonState b) noexcept {
    return static_cast<ButtonState>(static_cast<std::uint32_t>(a) |
                                    static_cast<std::uint32_t>(b));
}

struct ButtonDesc {
    std::string_view label;
    std::string_view icon;
    ButtonKind kind = ButtonKind::primary;
    ButtonState state = ButtonState::none;
    float height = 0.0f;
};

struct ButtonSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<ButtonSize, Error>
measure_button(const Canvas &canvas, const ButtonDesc &desc) {
    if (desc.label.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.icon.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_button_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label =
        desc.label.empty() ? nullptr : desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.kind = static_cast<std::uint32_t>(desc.kind);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.height = desc.height;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_button_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ButtonSize{width, height};
}

inline std::expected<void, Error>
draw_button(const Canvas &canvas, core::Rect rect, const ButtonDesc &desc) {
    if (desc.label.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.icon.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_button_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label =
        desc.label.empty() ? nullptr : desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.kind = static_cast<std::uint32_t>(desc.kind);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.height = desc.height;
    return to_expected(libliui_ui_button_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// Progressive disclosure: one-line common case; use ButtonDesc for icon,
// height, or custom composition without switching APIs.
inline std::expected<void, Error>
draw_button(const Canvas &canvas, core::Rect rect, std::string_view label,
            ButtonKind kind = ButtonKind::primary,
            ButtonState state = ButtonState::none) {
    return draw_button(canvas, rect,
                       ButtonDesc{.label = label, .kind = kind, .state = state});
}

} // namespace libliui::ui
