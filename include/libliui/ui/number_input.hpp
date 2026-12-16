#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/number_input.h"

namespace libliui::ui {

enum class NumberInputState : std::uint32_t {
    none = LIBLIUI_UI_NUMBER_INPUT_STATE_NONE,
    hovered = LIBLIUI_UI_NUMBER_INPUT_STATE_HOVERED,
    focused = LIBLIUI_UI_NUMBER_INPUT_STATE_FOCUSED,
    disabled = LIBLIUI_UI_NUMBER_INPUT_STATE_DISABLED,
};

constexpr NumberInputState operator|(NumberInputState a,
                                     NumberInputState b) noexcept {
    return static_cast<NumberInputState>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct NumberInputDesc {
    double value = 0.0;
    double minimum = 0.0;
    double maximum = 100.0;
    double step = 1.0;
    std::uint32_t decimals = 0;
    std::string_view suffix;
    NumberInputState state = NumberInputState::none;
    int hovered_button = -1;
    int focused_button = -1;
    float width = 0.0f;
};

struct NumberInputSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_number_input_desc, Error>
make_number_input_desc(const NumberInputDesc &desc) {
    if (desc.suffix.size() >
        std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_number_input_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.value = desc.value;
    public_desc.minimum = desc.minimum;
    public_desc.maximum = desc.maximum;
    public_desc.step = desc.step;
    public_desc.decimals = desc.decimals;
    public_desc.suffix =
        desc.suffix.empty() ? nullptr : desc.suffix.data();
    public_desc.suffix_length =
        static_cast<std::uint32_t>(desc.suffix.size());
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.hovered_button = desc.hovered_button;
    public_desc.focused_button = desc.focused_button;
    public_desc.width = desc.width;
    return public_desc;
}
} // namespace detail

inline std::expected<NumberInputSize, Error>
measure_number_input(const Canvas &canvas, const NumberInputDesc &desc) {
    auto public_desc = detail::make_number_input_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_number_input_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return NumberInputSize{width, height};
}

inline std::expected<void, Error>
draw_number_input(const Canvas &canvas, core::Rect rect,
                  const NumberInputDesc &desc) {
    auto public_desc = detail::make_number_input_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_number_input_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
