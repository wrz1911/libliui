#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/status_bar.h"

namespace libliui::ui {

struct StatusBarDesc {
    std::string_view left;
    std::string_view right;
};

struct StatusBarSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_status_bar_desc, Error>
make_status_bar_desc(const StatusBarDesc &desc) {
    if ((desc.left.empty() && desc.right.empty()) ||
        desc.left.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        desc.right.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_status_bar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.left = desc.left.empty() ? nullptr : desc.left.data();
    public_desc.left_length =
        static_cast<std::uint32_t>(desc.left.size());
    public_desc.right = desc.right.empty() ? nullptr : desc.right.data();
    public_desc.right_length =
        static_cast<std::uint32_t>(desc.right.size());
    return public_desc;
}
} // namespace detail

inline std::expected<StatusBarSize, Error>
measure_status_bar(const Canvas &canvas, const StatusBarDesc &desc) {
    auto public_desc = detail::make_status_bar_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_status_bar_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return StatusBarSize{width, height};
}

inline std::expected<void, Error>
draw_status_bar(const Canvas &canvas, core::Rect rect,
                const StatusBarDesc &desc) {
    auto public_desc = detail::make_status_bar_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_status_bar_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
