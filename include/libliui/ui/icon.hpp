#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/icon.h"

namespace libliui::ui {

struct IconDesc {
    std::string_view name;
    ThemeColor color = ThemeColor::text;
    float size = 0.0f;
};

struct IconSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_icon_desc, Error>
make_icon_desc(const IconDesc &desc) {
    if (desc.name.empty() ||
        desc.name.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_icon_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.name = desc.name.data();
    public_desc.name_length =
        static_cast<std::uint32_t>(desc.name.size());
    public_desc.color = static_cast<std::uint32_t>(desc.color);
    public_desc.size = desc.size;
    return public_desc;
}
} // namespace detail

inline std::expected<IconSize, Error>
measure_icon(const Canvas &canvas, const IconDesc &desc) {
    auto public_desc = detail::make_icon_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_icon_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return IconSize{width, height};
}

inline std::expected<void, Error>
draw_icon(const Canvas &canvas, core::Rect rect, const IconDesc &desc) {
    auto public_desc = detail::make_icon_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_icon_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
