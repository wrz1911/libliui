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

enum class ScrollbarPart : std::uint32_t {
    none = LIBLIUI_UI_SCROLLBAR_PART_NONE,
    track = LIBLIUI_UI_SCROLLBAR_PART_TRACK,
    thumb = LIBLIUI_UI_SCROLLBAR_PART_THUMB,
};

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

struct ScrollbarGeometry {
    core::Rect track;
    core::Rect thumb;
    float value = 0.0f;
    float extent = 0.0f;
    float thumb_size = 0.0f;
    float travel = 0.0f;
};

struct ScrollbarHit {
    ScrollbarPart part = ScrollbarPart::none;
    float grab = 0.0f;
    float value = 0.0f;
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

/*
 * Stateless scrollbar geometry for the supplied track rectangle. desc
 * contributes orientation, value and extent; the caller keeps drag state.
 */
inline std::expected<ScrollbarGeometry, Error>
scrollbar_layout(const ScrollbarDesc &desc, core::Rect rect) {
    libliui_ui_scrollbar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.orientation = static_cast<std::uint32_t>(desc.orientation);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.length = desc.length;
    public_desc.thickness = desc.thickness;
    public_desc.value = desc.value;
    public_desc.extent = desc.extent;
    libliui_ui_scrollbar_geometry geometry{};
    geometry.struct_size = sizeof(geometry);
    const libliui_result result = libliui_ui_scrollbar_layout(
        &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}, &geometry);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ScrollbarGeometry{
        core::Rect{geometry.track.x, geometry.track.y,
                   geometry.track.width, geometry.track.height},
        core::Rect{geometry.thumb.x, geometry.thumb.y,
                   geometry.thumb.width, geometry.thumb.height},
        geometry.value, geometry.extent, geometry.thumb_size,
        geometry.travel,
    };
}

/*
 * Hit result for a point in the same coordinate space as the track rect.
 * The returned grab offset can be passed to scrollbar_drag_value.
 */
inline std::expected<ScrollbarHit, Error>
hit_scrollbar(const ScrollbarDesc &desc, core::Rect rect, float x,
              float y) {
    libliui_ui_scrollbar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.orientation = static_cast<std::uint32_t>(desc.orientation);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.length = desc.length;
    public_desc.thickness = desc.thickness;
    public_desc.value = desc.value;
    public_desc.extent = desc.extent;
    libliui_ui_scrollbar_hit_info hit{};
    hit.struct_size = sizeof(hit);
    const libliui_result result = libliui_ui_scrollbar_hit(
        &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}, x, y,
        &hit);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ScrollbarHit{
        static_cast<ScrollbarPart>(hit.part), hit.grab, hit.value,
    };
}

/* Maps a dragged pointer position to a normalized value; no state is kept. */
inline std::expected<float, Error>
scrollbar_drag_value(const ScrollbarDesc &desc, core::Rect rect,
                     float grab, float x, float y) {
    libliui_ui_scrollbar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.orientation = static_cast<std::uint32_t>(desc.orientation);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.length = desc.length;
    public_desc.thickness = desc.thickness;
    public_desc.value = desc.value;
    public_desc.extent = desc.extent;
    float value = 0.0f;
    const libliui_result result = libliui_ui_scrollbar_drag_value(
        &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}, grab, x, y,
        &value);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return value;
}

} // namespace libliui::ui
