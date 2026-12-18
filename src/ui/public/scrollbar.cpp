#include "libliui/ui/scrollbar.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_length = 200.0f;
constexpr float default_thickness = 12.0f;
constexpr float min_extent = 0.05f;
constexpr float min_thumb = 24.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_scrollbar_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->orientation <= LIBLIUI_UI_SCROLLBAR_HORIZONTAL &&
           (desc->state & ~(LIBLIUI_UI_SCROLLBAR_STATE_HOVERED |
                            LIBLIUI_UI_SCROLLBAR_STATE_DRAGGING |
                            LIBLIUI_UI_SCROLLBAR_STATE_DISABLED)) == 0 &&
           std::isfinite(desc->length) && std::isfinite(desc->thickness) &&
           std::isfinite(desc->value) && std::isfinite(desc->extent) &&
           desc->length >= 0.0f && desc->thickness >= 0.0f;
}

struct BarGeometry {
    float value = 0.0f;
    float extent = 0.0f;
    float thumb_size = 0.0f;
    float travel = 0.0f;
    float inset = 0.0f;
    libliui_rect thumb{};
};

BarGeometry bar_geometry(const libliui_ui_scrollbar_desc &desc,
                         libliui_rect rect) noexcept {
    const bool horizontal =
        desc.orientation == LIBLIUI_UI_SCROLLBAR_HORIZONTAL;
    const float track_length = horizontal ? rect.width : rect.height;
    const float thickness = horizontal ? rect.height : rect.width;
    const float value = std::clamp(desc.value, 0.0f, 1.0f);
    const float extent = std::clamp(desc.extent, min_extent, 1.0f);
    const float thumb_size = std::clamp(
        std::max(min_thumb, extent * track_length), 1.0f, track_length);
    const float travel = std::max(0.0f, track_length - thumb_size);
    const float offset = value * travel;
    const float inset = std::min(2.0f, thickness * 0.25f);
    const libliui_rect thumb =
        horizontal
            ? libliui_rect{rect.x + offset, rect.y + inset,
                           thumb_size, std::max(1.0f, thickness - 2.0f * inset)}
            : libliui_rect{rect.x + inset, rect.y + offset,
                           std::max(1.0f, thickness - 2.0f * inset),
                           thumb_size};
    return BarGeometry{value, extent, thumb_size, travel, inset, thumb};
}

bool hit_rect(libliui_rect rect, float x, float y) noexcept {
    return x >= rect.x && x < rect.x + rect.width && y >= rect.y &&
           y < rect.y + rect.height;
}

} // namespace

extern "C" libliui_result
libliui_ui_scrollbar_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_scrollbar_desc *desc,
                             float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float length = desc->length > 0.0f ? desc->length : default_length;
    const float thickness =
        desc->thickness > 0.0f ? desc->thickness : default_thickness;
    if (desc->orientation == LIBLIUI_UI_SCROLLBAR_HORIZONTAL) {
        *out_width = length;
        *out_height = thickness;
    } else {
        *out_width = thickness;
        *out_height = length;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_scrollbar_layout(const libliui_ui_scrollbar_desc *desc,
                            libliui_rect rect,
                            libliui_ui_scrollbar_geometry *out_geometry) {
    if (!valid_desc(desc) || !valid_rect(rect) ||
        out_geometry == nullptr ||
        out_geometry->struct_size < sizeof(*out_geometry)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const BarGeometry geometry = bar_geometry(*desc, rect);
    out_geometry->track = rect;
    out_geometry->thumb = geometry.thumb;
    out_geometry->value = geometry.value;
    out_geometry->extent = geometry.extent;
    out_geometry->thumb_size = geometry.thumb_size;
    out_geometry->travel = geometry.travel;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_scrollbar_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_scrollbar_desc *desc,
                          libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const BarGeometry geometry = bar_geometry(*desc, rect);
    const bool disabled =
        (desc->state & LIBLIUI_UI_SCROLLBAR_STATE_DISABLED) != 0;
    const bool dragging =
        (desc->state & LIBLIUI_UI_SCROLLBAR_STATE_DRAGGING) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_SCROLLBAR_STATE_HOVERED) != 0;
    const float radius = std::min(rect.width, rect.height) * 0.5f;
    libliui_result result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_LINE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_ui_theme_color_token thumb_color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : dragging ? LIBLIUI_UI_THEME_COLOR_ACCENT
        : hovered ? LIBLIUI_UI_THEME_COLOR_TEXT
                  : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    result = libliui_ui_canvas_fill(canvas, geometry.thumb,
                                    std::max(0.0f, radius - geometry.inset),
                                    thumb_color);
    return result;
}

extern "C" libliui_result
libliui_ui_scrollbar_hit(const libliui_ui_scrollbar_desc *desc,
                         libliui_rect rect, float x, float y,
                         libliui_ui_scrollbar_hit_info *out_hit) {
    if (!valid_desc(desc) || !valid_rect(rect) ||
        !std::isfinite(x) || !std::isfinite(y) || out_hit == nullptr ||
        out_hit->struct_size < sizeof(*out_hit)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const BarGeometry geometry = bar_geometry(*desc, rect);
    const bool horizontal =
        desc->orientation == LIBLIUI_UI_SCROLLBAR_HORIZONTAL;
    const float axis = horizontal ? x : y;
    const float track_start = horizontal ? rect.x : rect.y;
    const float thumb_start =
        horizontal ? geometry.thumb.x : geometry.thumb.y;
    const float thumb_end = thumb_start + geometry.thumb_size;
    libliui_ui_scrollbar_hit_info hit{};
    hit.struct_size = sizeof(hit);
    hit.grab = 0.0f;
    hit.value = geometry.value;
    if (hit_rect(rect, x, y)) {
        if (axis >= thumb_start && axis < thumb_end) {
            hit.part = LIBLIUI_UI_SCROLLBAR_PART_THUMB;
            hit.grab = axis - thumb_start;
        } else {
            hit.part = LIBLIUI_UI_SCROLLBAR_PART_TRACK;
            hit.grab = geometry.thumb_size * 0.5f;
            if (geometry.travel > 0.0f) {
                hit.value = std::clamp(
                    (axis - track_start - hit.grab) / geometry.travel,
                    0.0f, 1.0f);
            }
        }
    } else {
        hit.part = LIBLIUI_UI_SCROLLBAR_PART_NONE;
    }
    *out_hit = hit;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_scrollbar_drag_value(const libliui_ui_scrollbar_desc *desc,
                                libliui_rect rect, float grab, float x,
                                float y, float *out_value) {
    if (!valid_desc(desc) || !valid_rect(rect) || !std::isfinite(grab) ||
        grab < 0.0f || !std::isfinite(x) || !std::isfinite(y) ||
        out_value == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const BarGeometry geometry = bar_geometry(*desc, rect);
    const bool horizontal =
        desc->orientation == LIBLIUI_UI_SCROLLBAR_HORIZONTAL;
    const float axis = horizontal ? x : y;
    const float track_start = horizontal ? rect.x : rect.y;
    if (geometry.travel <= 0.0f) {
        *out_value = geometry.value;
        return LIBLIUI_RESULT_OK;
    }
    const float top = std::clamp(axis - track_start - grab, 0.0f,
                                 geometry.travel);
    *out_value = top / geometry.travel;
    return LIBLIUI_RESULT_OK;
}
