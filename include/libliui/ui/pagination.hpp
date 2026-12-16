#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/pagination.h"

namespace libliui::ui {

struct PaginationDesc {
    std::uint32_t page_count = 1;
    std::uint32_t current = 0;
    int hovered_button = -1;
    int focused_button = -1;
};

struct PaginationSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_pagination_desc, Error>
make_pagination_desc(const PaginationDesc &desc) {
    if (desc.page_count == 0 || desc.current >= desc.page_count ||
        desc.hovered_button < -1 || desc.hovered_button > 1 ||
        desc.focused_button < -1 || desc.focused_button > 1) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_pagination_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.page_count = desc.page_count;
    public_desc.current = desc.current;
    public_desc.hovered_button = desc.hovered_button;
    public_desc.focused_button = desc.focused_button;
    return public_desc;
}
} // namespace detail

inline std::expected<PaginationSize, Error>
measure_pagination(const Canvas &canvas, const PaginationDesc &desc) {
    auto public_desc = detail::make_pagination_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_pagination_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return PaginationSize{width, height};
}

inline std::expected<void, Error>
draw_pagination(const Canvas &canvas, core::Rect rect,
                const PaginationDesc &desc) {
    auto public_desc = detail::make_pagination_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_pagination_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
