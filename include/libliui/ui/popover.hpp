#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/popover.h"

namespace libliui::ui {

struct PopoverDesc {
    std::string_view title;
    std::string_view message;
    std::string_view icon;
    float width = 0.0f;
};

struct PopoverSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_popover_desc, Error>
make_popover_desc(const PopoverDesc &desc) {
    const auto too_long = [](std::string_view value) {
        return value.size() > std::numeric_limits<std::uint32_t>::max();
    };
    if ((desc.title.empty() && desc.message.empty()) ||
        too_long(desc.title) || too_long(desc.message) ||
        too_long(desc.icon)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_popover_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.title = desc.title.empty() ? nullptr : desc.title.data();
    public_desc.title_length =
        static_cast<std::uint32_t>(desc.title.size());
    public_desc.message =
        desc.message.empty() ? nullptr : desc.message.data();
    public_desc.message_length =
        static_cast<std::uint32_t>(desc.message.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.width = desc.width;
    return public_desc;
}
} // namespace detail

inline std::expected<PopoverSize, Error>
measure_popover(const Canvas &canvas, const PopoverDesc &desc) {
    auto public_desc = detail::make_popover_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_popover_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return PopoverSize{width, height};
}

inline std::expected<void, Error>
draw_popover(const Canvas &canvas, core::Rect rect,
             const PopoverDesc &desc) {
    auto public_desc = detail::make_popover_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_popover_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
