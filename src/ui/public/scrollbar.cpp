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
libliui_ui_scrollbar_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_scrollbar_desc *desc,
                          libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool horizontal =
        desc->orientation == LIBLIUI_UI_SCROLLBAR_HORIZONTAL;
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
    const float extent =
        std::clamp(desc->extent, min_extent, 1.0f);
    const float value = std::clamp(desc->value, 0.0f, 1.0f);
    const float track_length = horizontal ? rect.width : rect.height;
    const float thickness = horizontal ? rect.height : rect.width;
    const float thumb_size = std::clamp(
        std::max(min_thumb, extent * track_length), 1.0f, track_length);
    const float travel = std::max(0.0f, track_length - thumb_size);
    const float offset = value * travel;
    const float inset = std::min(2.0f, thickness * 0.25f);
    const libliui_ui_theme_color_token thumb_color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : dragging ? LIBLIUI_UI_THEME_COLOR_ACCENT
        : hovered ? LIBLIUI_UI_THEME_COLOR_TEXT
                  : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    const libliui_rect thumb =
        horizontal
            ? libliui_rect{rect.x + offset, rect.y + inset,
                           thumb_size, std::max(1.0f, thickness - 2.0f * inset)}
            : libliui_rect{rect.x + inset, rect.y + offset,
                           std::max(1.0f, thickness - 2.0f * inset),
                           thumb_size};
    result = libliui_ui_canvas_fill(canvas, thumb,
                                    std::max(0.0f, radius - inset),
                                    thumb_color);
    return result;
}
