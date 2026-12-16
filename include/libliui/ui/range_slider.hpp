#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/range_slider.h"

namespace libliui::ui {

enum class RangeSliderState : std::uint32_t {
    none = LIBLIUI_UI_RANGE_SLIDER_STATE_NONE,
    hovered = LIBLIUI_UI_RANGE_SLIDER_STATE_HOVERED,
    focused = LIBLIUI_UI_RANGE_SLIDER_STATE_FOCUSED,
    disabled = LIBLIUI_UI_RANGE_SLIDER_STATE_DISABLED,
};

constexpr RangeSliderState operator|(RangeSliderState a,
                                     RangeSliderState b) noexcept {
    return static_cast<RangeSliderState>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct RangeSliderDesc {
    double low = 0.0;
    double high = 100.0;
    double minimum = 0.0;
    double maximum = 100.0;
    RangeSliderState state = RangeSliderState::none;
    float width = 0.0f;
};

struct RangeSliderSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline libliui_ui_range_slider_desc
make_range_slider_desc(const RangeSliderDesc &desc) {
    libliui_ui_range_slider_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.low = desc.low;
    public_desc.high = desc.high;
    public_desc.minimum = desc.minimum;
    public_desc.maximum = desc.maximum;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.width = desc.width;
    return public_desc;
}
} // namespace detail

inline std::expected<RangeSliderSize, Error>
measure_range_slider(const Canvas &canvas, const RangeSliderDesc &desc) {
    const libliui_ui_range_slider_desc public_desc =
        detail::make_range_slider_desc(desc);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_range_slider_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return RangeSliderSize{width, height};
}

inline std::expected<void, Error>
draw_range_slider(const Canvas &canvas, core::Rect rect,
                  const RangeSliderDesc &desc) {
    const libliui_ui_range_slider_desc public_desc =
        detail::make_range_slider_desc(desc);
    return to_expected(libliui_ui_range_slider_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
