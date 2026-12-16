#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/scrollbar.h"

namespace libliui::ui {

enum class ScrollbarOrientation : std::uint32_t {
    vertical = LIBLIUI_UI_SCROLLBAR_VERTICAL,
    horizontal = LIBLIUI_UI_SCROLLBAR_HORIZONTAL,
};

enum class ScrollbarState : std::uint32_t {
    none = LIBLIUI_UI_SCROLLBAR_STATE_NONE,
    hovered = LIBLIUI_UI_SCROLLBAR_STATE_HOVERED,
    dragging = LIBLIUI_UI_SCROLLBAR_STATE_DRAGGING,
    disabled = LIBLIUI_UI_SCROLLBAR_STATE_DISABLED,
};

constexpr ScrollbarState operator|(ScrollbarState a,
                                   ScrollbarState b) noexcept {
    return static_cast<ScrollbarState>(static_cast<std::uint32_t>(a) |
                                       static_cast<std::uint32_t>(b));
}

struct ScrollbarDesc {
    ScrollbarOrientation orientation = ScrollbarOrientation::vertical;
    ScrollbarState state = ScrollbarState::none;
    float length = 0.0f;
    float thickness = 0.0f;
    float value = 0.0f;
    float extent = 0.2f;
};

struct ScrollbarSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<ScrollbarSize, Error>
measure_scrollbar(const Canvas &canvas, const ScrollbarDesc &desc) {
    libliui_ui_scrollbar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.orientation = static_cast<std::uint32_t>(desc.orientation);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.length = desc.length;
    public_desc.thickness = desc.thickness;
    public_desc.value = desc.value;
    public_desc.extent = desc.extent;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_scrollbar_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ScrollbarSize{width, height};
}

inline std::expected<void, Error>
draw_scrollbar(const Canvas &canvas, core::Rect rect,
               const ScrollbarDesc &desc) {
    libliui_ui_scrollbar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.orientation = static_cast<std::uint32_t>(desc.orientation);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.length = desc.length;
    public_desc.thickness = desc.thickness;
    public_desc.value = desc.value;
    public_desc.extent = desc.extent;
    return to_expected(libliui_ui_scrollbar_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
