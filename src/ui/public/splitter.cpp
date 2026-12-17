#include "libliui/ui/splitter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr std::uint32_t known_state =
    LIBLIUI_UI_SPLITTER_STATE_HOVERED |
    LIBLIUI_UI_SPLITTER_STATE_FOCUSED |
    LIBLIUI_UI_SPLITTER_STATE_DRAGGING;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_splitter_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->orientation > LIBLIUI_UI_SPLITTER_VERTICAL ||
        (desc->state & ~known_state) != 0 || !std::isfinite(desc->ratio) ||
        desc->ratio < 0.0f || desc->ratio > 1.0f ||
        !std::isfinite(desc->thickness)) {
        return false;
    }
    return desc->thickness <= 0.0f || desc->thickness > 0.0f;
}

float thickness_of(const libliui_ui_splitter_desc &desc) noexcept {
    return desc.thickness > 0.0f ? desc.thickness : 8.0f;
}

} // namespace

extern "C" libliui_result
libliui_ui_splitter_layout(const libliui_ui_splitter_desc *desc,
                           libliui_rect rect,
                           libliui_ui_splitter_geometry *out_geometry) {
    if (!valid_desc(desc) || !valid_rect(rect) || out_geometry == nullptr ||
        out_geometry->struct_size < sizeof(*out_geometry)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float thickness = thickness_of(*desc);
    const bool horizontal = desc->orientation == LIBLIUI_UI_SPLITTER_HORIZONTAL;
    const float length = horizontal ? rect.width : rect.height;
    if (!(thickness > 0.0f) || thickness >= length) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float available = length - thickness;
    const float first_size = available * desc->ratio;
    if (horizontal) {
        out_geometry->first =
            libliui_rect{rect.x, rect.y, first_size, rect.height};
        out_geometry->handle =
            libliui_rect{rect.x + first_size, rect.y, thickness, rect.height};
        out_geometry->second =
            libliui_rect{rect.x + first_size + thickness, rect.y,
                         available - first_size, rect.height};
    } else {
        out_geometry->first =
            libliui_rect{rect.x, rect.y, rect.width, first_size};
        out_geometry->handle =
            libliui_rect{rect.x, rect.y + first_size, rect.width, thickness};
        out_geometry->second =
            libliui_rect{rect.x, rect.y + first_size + thickness, rect.width,
                         available - first_size};
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_splitter_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_splitter_desc *desc,
                         libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_ui_splitter_geometry geometry{};
    geometry.struct_size = sizeof(geometry);
    const libliui_result layout =
        libliui_ui_splitter_layout(desc, rect, &geometry);
    if (layout != LIBLIUI_RESULT_OK) {
        return layout;
    }
    const bool active = (desc->state &
                         (LIBLIUI_UI_SPLITTER_STATE_FOCUSED |
                          LIBLIUI_UI_SPLITTER_STATE_DRAGGING)) != 0;
    const uint32_t color =
        active ? LIBLIUI_UI_THEME_COLOR_ACCENT
               : (desc->state & LIBLIUI_UI_SPLITTER_STATE_HOVERED) != 0
                     ? LIBLIUI_UI_THEME_COLOR_TEXT_DIM
                     : LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE;
    const float thickness =
        desc->orientation == LIBLIUI_UI_SPLITTER_HORIZONTAL
            ? geometry.handle.width
            : geometry.handle.height;
    const float radius = std::min(thickness * 0.5f, 4.0f);
    return libliui_ui_canvas_fill(canvas, geometry.handle, radius, color);
}

extern "C" libliui_result
libliui_ui_splitter_hit(const libliui_ui_splitter_desc *desc,
                        libliui_rect rect, float x, float y, bool *out_hit) {
    if (!valid_desc(desc) || !valid_rect(rect) || out_hit == nullptr ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_ui_splitter_geometry geometry{};
    geometry.struct_size = sizeof(geometry);
    const libliui_result layout =
        libliui_ui_splitter_layout(desc, rect, &geometry);
    if (layout != LIBLIUI_RESULT_OK) {
        return layout;
    }
    const float half_slop =
        std::max(0.0f, 4.0f -
                           (desc->orientation ==
                                    LIBLIUI_UI_SPLITTER_HORIZONTAL
                                ? geometry.handle.width
                                : geometry.handle.height) *
                               0.5f);
    const float left = geometry.handle.x - half_slop;
    const float top = geometry.handle.y - half_slop;
    const float right = geometry.handle.x + geometry.handle.width + half_slop;
    const float bottom = geometry.handle.y + geometry.handle.height + half_slop;
    *out_hit = x >= left && x < right && y >= top && y < bottom;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_splitter_drag_ratio(const libliui_ui_splitter_desc *desc,
                               libliui_rect rect, float x, float y,
                               float *out_ratio) {
    if (!valid_desc(desc) || !valid_rect(rect) || out_ratio == nullptr ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float thickness = thickness_of(*desc);
    const bool horizontal =
        desc->orientation == LIBLIUI_UI_SPLITTER_HORIZONTAL;
    const float length = horizontal ? rect.width : rect.height;
    if (!(thickness > 0.0f) || thickness >= length) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float pointer = (horizontal ? x - rect.x : y - rect.y) -
                          thickness * 0.5f;
    *out_ratio =
        std::clamp(pointer / (length - thickness), 0.0f, 1.0f);
    return LIBLIUI_RESULT_OK;
}
