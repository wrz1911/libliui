#include "libliui/ui/slider.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_width = 160.0f;
constexpr float default_height = 28.0f;
constexpr libliui_color white{1.0f, 1.0f, 1.0f, 1.0f};

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_state(std::uint32_t state) noexcept {
    return (state & ~(LIBLIUI_UI_SLIDER_STATE_HOVERED |
                      LIBLIUI_UI_SLIDER_STATE_PRESSED |
                      LIBLIUI_UI_SLIDER_STATE_FOCUSED |
                      LIBLIUI_UI_SLIDER_STATE_DISABLED)) == 0;
}

bool valid_desc(const libliui_ui_slider_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           std::isfinite(desc->value) && valid_state(desc->state) &&
           std::isfinite(desc->width) && desc->width >= 0.0f &&
           std::isfinite(desc->height) && desc->height >= 0.0f;
}

float measured_width(const libliui_ui_slider_desc *desc) noexcept {
    return desc->width > 0.0f ? desc->width : default_width;
}

float measured_height(const libliui_ui_slider_desc *desc) noexcept {
    return desc->height > 0.0f ? desc->height : default_height;
}

float rounded_radius(const libliui_ui_theme *theme, float height) {
    float radius = 0.0f;
    if (libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                &radius) != LIBLIUI_RESULT_OK) {
        return 0.0f;
    }
    return std::min(height * 0.5f, radius * 2.0f);
}

} // namespace

extern "C" libliui_result
libliui_ui_slider_measure(const libliui_ui_slider_desc *desc,
                          float *out_width,
                          float *out_height) {
    if (!valid_desc(desc) || out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = measured_width(desc);
    *out_height = measured_height(desc);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_slider_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_slider_desc *desc,
                       libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_SLIDER_STATE_DISABLED) != 0;
    const bool pressed =
        (desc->state & LIBLIUI_UI_SLIDER_STATE_PRESSED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_SLIDER_STATE_HOVERED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_SLIDER_STATE_FOCUSED) != 0;
    const float value = std::clamp(desc->value, 0.0f, 1.0f);
    const float track_height =
        2.6f + ((hovered || pressed) && !disabled ? 1.4f : 0.0f);
    const float cy = rect.y + rect.height * 0.5f;
    const libliui_rect track{
        rect.x, cy - track_height * 0.5f, rect.width, track_height};
    const libliui_ui_theme_color_token track_color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FILL
                 : LIBLIUI_UI_THEME_COLOR_PRESS;
    libliui_result result = libliui_ui_canvas_fill(
        canvas, track, rounded_radius(canvas->theme, track_height),
        track_color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float filled_width = rect.width * value;
    if (filled_width > 0.0f) {
        const libliui_ui_theme_color_token fill_color =
            disabled
                ? LIBLIUI_UI_THEME_COLOR_FAINT
                : desc->accent ? LIBLIUI_UI_THEME_COLOR_ACCENT
                               : LIBLIUI_UI_THEME_COLOR_TEXT;
        const libliui_rect filled{
            rect.x, cy - track_height * 0.5f, filled_width, track_height};
        result = libliui_ui_canvas_fill(
            canvas, filled, rounded_radius(canvas->theme, track_height),
            fill_color);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const float knob_diameter =
        std::min(rect.height, 10.5f + (pressed ? 1.8f : 0.0f));
    float center = rect.x + filled_width;
    if (rect.width >= knob_diameter) {
        center = std::clamp(center, rect.x + knob_diameter * 0.5f,
                            rect.x + rect.width - knob_diameter * 0.5f);
    } else {
        center = rect.x + rect.width * 0.5f;
    }
    libliui_color knob_color = white;
    if (disabled) {
        result = libliui_ui_theme_color(
            canvas->theme, LIBLIUI_UI_THEME_COLOR_FAINT, &knob_color);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const libliui_rect knob{center - knob_diameter * 0.5f,
                            cy - knob_diameter * 0.5f, knob_diameter,
                            knob_diameter};
    result = libliui_core_canvas_fill_rect(
        canvas->core, knob, knob_color,
        rounded_radius(canvas->theme, knob_diameter));
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
