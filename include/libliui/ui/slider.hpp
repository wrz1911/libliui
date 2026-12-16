#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/slider.h"

namespace libliui::ui {

enum class SliderState : std::uint32_t {
    none = LIBLIUI_UI_SLIDER_STATE_NONE,
    hovered = LIBLIUI_UI_SLIDER_STATE_HOVERED,
    pressed = LIBLIUI_UI_SLIDER_STATE_PRESSED,
    focused = LIBLIUI_UI_SLIDER_STATE_FOCUSED,
    disabled = LIBLIUI_UI_SLIDER_STATE_DISABLED,
};

constexpr SliderState operator|(SliderState a, SliderState b) noexcept {
    return static_cast<SliderState>(static_cast<std::uint32_t>(a) |
                                    static_cast<std::uint32_t>(b));
}

struct SliderDesc {
    float value = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    SliderState state = SliderState::none;
    bool accent = true;
};

struct SliderSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<SliderSize, Error>
measure_slider(const SliderDesc &desc) {
    libliui_ui_slider_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.value = desc.value;
    public_desc.width = desc.width;
    public_desc.height = desc.height;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.accent = desc.accent;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result =
        libliui_ui_slider_measure(&public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return SliderSize{width, height};
}

inline std::expected<void, Error>
draw_slider(const Canvas &canvas, core::Rect rect, const SliderDesc &desc) {
    libliui_ui_slider_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.value = desc.value;
    public_desc.width = desc.width;
    public_desc.height = desc.height;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.accent = desc.accent;
    return to_expected(libliui_ui_slider_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
