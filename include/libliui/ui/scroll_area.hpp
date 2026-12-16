#pragma once

#include <cstdint>
#include <expected>
#include <functional>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/scroll_area.h"

namespace libliui::ui {

struct ScrollAreaDesc {
    float content_width = 0.0f;
    float content_height = 0.0f;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    std::function<void(Canvas &, core::Rect)> content;
};

struct ScrollAreaSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct ScrollAreaState {
    Canvas *canvas = nullptr;
    const std::function<void(Canvas &, core::Rect)> *content = nullptr;
};

inline void LIBLIUI_CALL scroll_area_content_bridge(
    void *userdata, libliui_ui_canvas *, libliui_rect content_rect) {
    auto *state = static_cast<ScrollAreaState *>(userdata);
    if (state == nullptr || state->canvas == nullptr ||
        state->content == nullptr || !*state->content) {
        return;
    }
    (*state->content)(
        *state->canvas,
        core::Rect{content_rect.x, content_rect.y, content_rect.width,
                   content_rect.height});
}

inline std::expected<libliui_ui_scroll_area_desc, Error>
make_scroll_area_desc(const ScrollAreaDesc &desc) {
    if (!desc.content) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_scroll_area_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.content_width = desc.content_width;
    public_desc.content_height = desc.content_height;
    public_desc.offset_x = desc.offset_x;
    public_desc.offset_y = desc.offset_y;
    public_desc.width = desc.width;
    public_desc.height = desc.height;
    return public_desc;
}
} // namespace detail

inline std::expected<ScrollAreaSize, Error>
measure_scroll_area(const Canvas &canvas, const ScrollAreaDesc &desc) {
    auto public_desc = detail::make_scroll_area_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_scroll_area_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ScrollAreaSize{width, height};
}

inline std::expected<void, Error>
draw_scroll_area(Canvas &canvas, core::Rect rect,
                 const ScrollAreaDesc &desc) {
    auto public_desc = detail::make_scroll_area_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    detail::ScrollAreaState state{.canvas = &canvas,
                                  .content = &desc.content};
    public_desc->content = &detail::scroll_area_content_bridge;
    public_desc->userdata = &state;
    return to_expected(libliui_ui_scroll_area_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
