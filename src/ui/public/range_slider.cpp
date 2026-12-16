#include "libliui/ui/range_slider.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_width = 240.0f;
constexpr float row_height = 32.0f;
constexpr float thumb_radius = 8.0f;
constexpr float track_height = 4.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_range_slider_desc *desc) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_RANGE_SLIDER_STATE_HOVERED |
        LIBLIUI_UI_RANGE_SLIDER_STATE_FOCUSED |
        LIBLIUI_UI_RANGE_SLIDER_STATE_DISABLED;
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           std::isfinite(desc->low) && std::isfinite(desc->high) &&
           std::isfinite(desc->minimum) && std::isfinite(desc->maximum) &&
           desc->minimum < desc->maximum &&
           desc->low >= desc->minimum && desc->high <= desc->maximum &&
           desc->low <= desc->high &&
           (desc->state & ~known) == 0 &&
           std::isfinite(desc->width) && desc->width >= 0.0f;
}

float slider_width(const libliui_ui_range_slider_desc *desc) noexcept {
    return desc->width > 0.0f ? desc->width : default_width;
}

float fraction(double value, double minimum, double maximum) {
    return static_cast<float>((value - minimum) / (maximum - minimum));
}

} // namespace

extern "C" libliui_result
libliui_ui_range_slider_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_range_slider_desc *desc,
                                float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = slider_width(desc);
    *out_height = row_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_range_slider_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_range_slider_desc *desc,
                             libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        !valid_rect(rect) || rect.width < thumb_radius * 2.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_RANGE_SLIDER_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_RANGE_SLIDER_STATE_FOCUSED) != 0;
    const float track_x = rect.x + thumb_radius;
    const float track_width =
        std::max(0.0f, rect.width - thumb_radius * 2.0f);
    const float center_y = rect.y + rect.height * 0.5f;
    const float low_t =
        fraction(desc->low, desc->minimum, desc->maximum);
    const float high_t =
        fraction(desc->high, desc->minimum, desc->maximum);
    const float low_x = track_x + track_width * low_t;
    const float high_x = track_x + track_width * high_t;
    libliui_result result = libliui_ui_canvas_fill(
        canvas,
        libliui_rect{track_x, center_y - track_height * 0.5f, track_width,
                     track_height},
        track_height * 0.5f, LIBLIUI_UI_THEME_COLOR_LINE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (high_x > low_x) {
        result = libliui_ui_canvas_fill(
            canvas,
            libliui_rect{low_x, center_y - track_height * 0.5f,
                         high_x - low_x, track_height},
            track_height * 0.5f,
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                     : LIBLIUI_UI_THEME_COLOR_ACCENT);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const libliui_ui_theme_color_token thumb_stroke =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                 : LIBLIUI_UI_THEME_COLOR_ACCENT;
    const libliui_rect low_thumb{
        low_x - thumb_radius, center_y - thumb_radius, thumb_radius * 2.0f,
        thumb_radius * 2.0f};
    result = libliui_ui_canvas_fill(
        canvas, low_thumb, thumb_radius,
        disabled ? LIBLIUI_UI_THEME_COLOR_FILL
                 : LIBLIUI_UI_THEME_COLOR_SURFACE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(canvas, low_thumb, thumb_radius, 2.0f,
                                      thumb_stroke);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_rect high_thumb{
        high_x - thumb_radius, center_y - thumb_radius, thumb_radius * 2.0f,
        thumb_radius * 2.0f};
    result = libliui_ui_canvas_fill(
        canvas, high_thumb, thumb_radius,
        disabled ? LIBLIUI_UI_THEME_COLOR_FILL
                 : LIBLIUI_UI_THEME_COLOR_SURFACE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(canvas, high_thumb, thumb_radius, 2.0f,
                                      thumb_stroke);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (focused && !disabled) {
        result = libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return result;
}
