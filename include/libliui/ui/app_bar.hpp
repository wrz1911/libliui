#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/app_bar.h"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct AppBarDesc {
    std::string_view title;
    std::string_view subtitle;
    std::string_view leading_icon;
    std::string_view trailing_icon;
    float height = 0.0f;
};

struct AppBarSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_app_bar_desc, Error>
make_app_bar_desc(const AppBarDesc &desc) {
    if (desc.title.empty() ||
        desc.title.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        desc.subtitle.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        desc.leading_icon.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        desc.trailing_icon.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_app_bar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.title = desc.title.data();
    public_desc.title_length =
        static_cast<std::uint32_t>(desc.title.size());
    public_desc.subtitle =
        desc.subtitle.empty() ? nullptr : desc.subtitle.data();
    public_desc.subtitle_length =
        static_cast<std::uint32_t>(desc.subtitle.size());
    public_desc.leading_icon =
        desc.leading_icon.empty() ? nullptr : desc.leading_icon.data();
    public_desc.leading_icon_length =
        static_cast<std::uint32_t>(desc.leading_icon.size());
    public_desc.trailing_icon =
        desc.trailing_icon.empty() ? nullptr : desc.trailing_icon.data();
    public_desc.trailing_icon_length =
        static_cast<std::uint32_t>(desc.trailing_icon.size());
    public_desc.height = desc.height;
    return public_desc;
}
} // namespace detail

inline std::expected<AppBarSize, Error>
measure_app_bar(const Canvas &canvas, const AppBarDesc &desc) {
    auto public_desc = detail::make_app_bar_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_app_bar_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return AppBarSize{width, height};
}

inline std::expected<void, Error>
draw_app_bar(const Canvas &canvas, core::Rect rect,
             const AppBarDesc &desc) {
    auto public_desc = detail::make_app_bar_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_app_bar_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
