#pragma once

#include <cstdint>
#include <expected>
#include <limits>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/splitter.h"

namespace libliui::ui {

enum class SplitterOrientation : std::uint32_t {
    horizontal = LIBLIUI_UI_SPLITTER_HORIZONTAL,
    vertical = LIBLIUI_UI_SPLITTER_VERTICAL,
};

enum class SplitterState : std::uint32_t {
    none = LIBLIUI_UI_SPLITTER_STATE_NONE,
    hovered = LIBLIUI_UI_SPLITTER_STATE_HOVERED,
    focused = LIBLIUI_UI_SPLITTER_STATE_FOCUSED,
    dragging = LIBLIUI_UI_SPLITTER_STATE_DRAGGING,
};

constexpr SplitterState operator|(SplitterState a, SplitterState b) noexcept {
    return static_cast<SplitterState>(static_cast<std::uint32_t>(a) |
                                      static_cast<std::uint32_t>(b));
}

struct SplitterDesc {
    SplitterOrientation orientation = SplitterOrientation::horizontal;
    SplitterState state = SplitterState::none;
    float ratio = 0.5f;
    float thickness = 0.0f;
};

struct SplitterGeometry {
    core::Rect first;
    core::Rect second;
    core::Rect handle;
};

namespace detail {
inline std::expected<libliui_ui_splitter_desc, Error>
make_splitter_desc(const SplitterDesc &desc) {
    libliui_ui_splitter_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.orientation =
        static_cast<std::uint32_t>(desc.orientation);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.ratio = desc.ratio;
    public_desc.thickness = desc.thickness;
    return public_desc;
}
} // namespace detail

inline std::expected<SplitterGeometry, Error>
splitter_layout(const SplitterDesc &desc, core::Rect rect) {
    auto public_desc = detail::make_splitter_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    libliui_ui_splitter_geometry geometry{};
    geometry.struct_size = sizeof(geometry);
    const libliui_result result = libliui_ui_splitter_layout(
        &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}, &geometry);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return SplitterGeometry{
        core::Rect{geometry.first.x, geometry.first.y,
                   geometry.first.width, geometry.first.height},
        core::Rect{geometry.second.x, geometry.second.y,
                   geometry.second.width, geometry.second.height},
        core::Rect{geometry.handle.x, geometry.handle.y,
                   geometry.handle.width, geometry.handle.height},
    };
}

inline std::expected<void, Error>
draw_splitter(const Canvas &canvas, core::Rect rect,
              const SplitterDesc &desc) {
    auto public_desc = detail::make_splitter_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_splitter_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

inline std::expected<bool, Error>
hit_splitter(const SplitterDesc &desc, core::Rect rect, float x, float y) {
    auto public_desc = detail::make_splitter_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    bool hit = false;
    const libliui_result result = libliui_ui_splitter_hit(
        &*public_desc, libliui_rect{rect.x, rect.y, rect.width, rect.height},
        x, y, &hit);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return hit;
}

inline std::expected<float, Error>
splitter_drag_ratio(const SplitterDesc &desc, core::Rect rect, float x,
                    float y) {
    auto public_desc = detail::make_splitter_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float ratio = 0.0f;
    const libliui_result result = libliui_ui_splitter_drag_ratio(
        &*public_desc, libliui_rect{rect.x, rect.y, rect.width, rect.height},
        x, y, &ratio);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ratio;
}

} // namespace libliui::ui
