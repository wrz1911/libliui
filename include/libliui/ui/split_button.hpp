#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/split_button.h"

namespace libliui::ui {

struct SplitButtonDesc {
    std::string_view label;
    std::string_view icon;
    ButtonKind kind = ButtonKind::secondary;
    ButtonState main_state = ButtonState::none;
    ButtonState arrow_state = ButtonState::none;
    float height = 0.0f;
};

struct SplitButtonSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_split_button_desc, Error>
make_split_button_desc(const SplitButtonDesc &desc) {
    if (desc.label.empty() ||
        desc.label.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        desc.icon.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_split_button_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label = desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.kind = static_cast<std::uint32_t>(desc.kind);
    public_desc.main_state = static_cast<std::uint32_t>(desc.main_state);
    public_desc.arrow_state = static_cast<std::uint32_t>(desc.arrow_state);
    public_desc.height = desc.height;
    return public_desc;
}
} // namespace detail

inline std::expected<SplitButtonSize, Error>
measure_split_button(const Canvas &canvas, const SplitButtonDesc &desc) {
    auto public_desc = detail::make_split_button_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_split_button_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return SplitButtonSize{width, height};
}

inline std::expected<void, Error>
draw_split_button(const Canvas &canvas, core::Rect rect,
                  const SplitButtonDesc &desc) {
    auto public_desc = detail::make_split_button_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_split_button_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
