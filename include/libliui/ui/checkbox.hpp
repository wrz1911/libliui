#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/checkbox.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class CheckboxState : std::uint32_t {
    none = LIBLIUI_UI_CHECKBOX_STATE_NONE,
    hovered = LIBLIUI_UI_CHECKBOX_STATE_HOVERED,
    pressed = LIBLIUI_UI_CHECKBOX_STATE_PRESSED,
    focused = LIBLIUI_UI_CHECKBOX_STATE_FOCUSED,
    disabled = LIBLIUI_UI_CHECKBOX_STATE_DISABLED,
};

constexpr CheckboxState operator|(CheckboxState a, CheckboxState b) noexcept {
    return static_cast<CheckboxState>(static_cast<std::uint32_t>(a) |
                                      static_cast<std::uint32_t>(b));
}

struct CheckboxDesc {
    std::string_view label;
    CheckboxState state = CheckboxState::none;
    bool checked = false;
    float height = 0.0f;
};

struct CheckboxSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<CheckboxSize, Error>
measure_checkbox(const Canvas &canvas, const CheckboxDesc &desc) {
    if (desc.label.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_checkbox_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label =
        desc.label.empty() ? nullptr : desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.checked = desc.checked;
    public_desc.height = desc.height;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_checkbox_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return CheckboxSize{width, height};
}

inline std::expected<void, Error>
draw_checkbox(const Canvas &canvas, core::Rect rect,
              const CheckboxDesc &desc) {
    if (desc.label.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_checkbox_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label =
        desc.label.empty() ? nullptr : desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.checked = desc.checked;
    public_desc.height = desc.height;
    return to_expected(libliui_ui_checkbox_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// One-line checkbox; CheckboxDesc remains for height and combined states.
inline std::expected<void, Error>
draw_checkbox(const Canvas &canvas, core::Rect rect, std::string_view label,
              bool checked = false,
              CheckboxState state = CheckboxState::none) {
    return draw_checkbox(canvas, rect,
                         CheckboxDesc{.label = label, .state = state,
                                      .checked = checked});
}

} // namespace libliui::ui
