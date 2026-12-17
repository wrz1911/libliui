#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/toggle.h"

namespace libliui::ui {

enum class ToggleState : std::uint32_t {
    none = LIBLIUI_UI_TOGGLE_STATE_NONE,
    hovered = LIBLIUI_UI_TOGGLE_STATE_HOVERED,
    pressed = LIBLIUI_UI_TOGGLE_STATE_PRESSED,
    focused = LIBLIUI_UI_TOGGLE_STATE_FOCUSED,
    disabled = LIBLIUI_UI_TOGGLE_STATE_DISABLED,
};

constexpr ToggleState operator|(ToggleState a, ToggleState b) noexcept {
    return static_cast<ToggleState>(static_cast<std::uint32_t>(a) |
                                    static_cast<std::uint32_t>(b));
}

struct ToggleDesc {
    bool on = false;
    ToggleState state = ToggleState::none;
    float height = 0.0f;
};

struct ToggleSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<ToggleSize, Error>
measure_toggle(const ToggleDesc &desc) {
    libliui_ui_toggle_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.on = desc.on;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.height = desc.height;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result =
        libliui_ui_toggle_measure(&public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ToggleSize{width, height};
}

inline std::expected<void, Error>
draw_toggle(const Canvas &canvas, core::Rect rect, const ToggleDesc &desc) {
    libliui_ui_toggle_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.on = desc.on;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.height = desc.height;
    return to_expected(libliui_ui_toggle_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// One-line toggle; ToggleDesc remains for height and combined states.
inline std::expected<void, Error>
draw_toggle(const Canvas &canvas, core::Rect rect, bool on,
            ToggleState state = ToggleState::none) {
    return draw_toggle(canvas, rect, ToggleDesc{.on = on, .state = state});
}

} // namespace libliui::ui
