#include "libliui/ui/checkbox.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_height = 28.0f;
constexpr float box_size = 18.0f;
constexpr float label_gap = 10.0f;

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
    return (state & ~(LIBLIUI_UI_CHECKBOX_STATE_HOVERED |
                      LIBLIUI_UI_CHECKBOX_STATE_PRESSED |
                      LIBLIUI_UI_CHECKBOX_STATE_FOCUSED |
                      LIBLIUI_UI_CHECKBOX_STATE_DISABLED)) == 0;
}

bool valid_desc(const libliui_ui_checkbox_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           (desc->label != nullptr || desc->label_length == 0) &&
           valid_state(desc->state) && std::isfinite(desc->height) &&
           desc->height >= 0.0f;
}

float checkbox_height(const libliui_ui_checkbox_desc *desc) noexcept {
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
libliui_ui_checkbox_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_checkbox_desc *desc,
                            float *out_width,
                            float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float label_width = 0.0f;
    if (desc->label_length != 0) {
        const libliui_result result = libliui_ui_canvas_measure_text(
            canvas, desc->label, desc->label_length,
            LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT,
            &label_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    *out_width = std::ceil(box_size +
                           (desc->label_length != 0 ? label_gap : 0.0f) +
                           label_width);
    *out_height = checkbox_height(desc);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_checkbox_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_checkbox_desc *desc,
                         libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_CHECKBOX_STATE_DISABLED) != 0;
    const bool pressed =
        (desc->state & LIBLIUI_UI_CHECKBOX_STATE_PRESSED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_CHECKBOX_STATE_HOVERED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_CHECKBOX_STATE_FOCUSED) != 0;
    const float box_y = rect.y + (rect.height - box_size) * 0.5f;
    const libliui_rect box{rect.x, box_y, box_size, box_size};
    const libliui_ui_theme_color_token box_color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FILL
        : desc->checked ? LIBLIUI_UI_THEME_COLOR_ACCENT
                        : LIBLIUI_UI_THEME_COLOR_FILL;
    const float radius = rounded_radius(canvas->theme, box_size);
    libliui_result result =
        libliui_ui_canvas_fill(canvas, box, radius, box_color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (!disabled && (pressed || hovered)) {
        result = libliui_ui_canvas_fill(
            canvas, box, radius,
            pressed ? LIBLIUI_UI_THEME_COLOR_PRESS
                    : LIBLIUI_UI_THEME_COLOR_HOVER);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (desc->checked) {
        result = libliui_ui_canvas_draw_icon(
            canvas, "check", 5,
            libliui_rect{box.x + 3.0f, box.y + 3.0f, 12.0f, 12.0f},
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                     : LIBLIUI_UI_THEME_COLOR_ON_ACCENT);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (desc->label_length != 0) {
        const libliui_ui_theme_color_token foreground =
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                     : LIBLIUI_UI_THEME_COLOR_TEXT;
        libliui_text_style style{};
        result = libliui_ui_canvas_text_style(
            canvas->theme, LIBLIUI_UI_TEXT_LABEL, foreground, &style);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        libliui_core_text_metrics metrics{};
        metrics.struct_size = sizeof(metrics);
        result = libliui_core_canvas_text_metrics(canvas->core, &style,
                                                  &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const float baseline = rect.y +
                               (rect.height - metrics.line_height) * 0.5f +
                               metrics.ascent;
        result = libliui_ui_canvas_draw_text(
            canvas, rect.x + box_size + label_gap, baseline, desc->label,
            desc->label_length, LIBLIUI_UI_TEXT_LABEL, foreground);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
