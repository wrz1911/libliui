#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/radio.h"

namespace libliui::ui {

enum class RadioState : std::uint32_t {
    none = LIBLIUI_UI_RADIO_STATE_NONE,
    hovered = LIBLIUI_UI_RADIO_STATE_HOVERED,
    pressed = LIBLIUI_UI_RADIO_STATE_PRESSED,
    focused = LIBLIUI_UI_RADIO_STATE_FOCUSED,
    disabled = LIBLIUI_UI_RADIO_STATE_DISABLED,
};

constexpr RadioState operator|(RadioState a, RadioState b) noexcept {
    return static_cast<RadioState>(static_cast<std::uint32_t>(a) |
                                   static_cast<std::uint32_t>(b));
}

struct RadioDesc {
    std::string_view label;
    RadioState state = RadioState::none;
    bool checked = false;
    float height = 0.0f;
};

struct RadioSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_radio_desc, Error>
make_radio_desc(const RadioDesc &desc) {
    if (desc.label.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_radio_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label = desc.label.empty() ? nullptr : desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.checked = desc.checked;
    public_desc.height = desc.height;
    return public_desc;
}
} // namespace detail

inline std::expected<RadioSize, Error>
measure_radio(const Canvas &canvas, const RadioDesc &desc) {
    auto public_desc = detail::make_radio_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_radio_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return RadioSize{width, height};
}

inline std::expected<void, Error>
draw_radio(const Canvas &canvas, core::Rect rect, const RadioDesc &desc) {
    auto public_desc = detail::make_radio_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_radio_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
