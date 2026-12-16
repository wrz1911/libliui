#include "libliui/ui/tooltip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_tooltip_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->text != nullptr && desc->text_length != 0;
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
libliui_ui_tooltip_measure(const libliui_ui_canvas *canvas,
                           const libliui_ui_tooltip_desc *desc,
                           float *out_width,
                           float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float width = 0.0f;
    const libliui_result result = libliui_ui_canvas_measure_text(
        canvas, desc->text, desc->text_length, LIBLIUI_UI_TEXT_CAPTION,
        LIBLIUI_UI_THEME_COLOR_TEXT, &width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    *out_width = std::ceil(width) + 20.0f;
    *out_height = 28.0f;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_tooltip_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_tooltip_desc *desc,
                        libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float radius = rounded_radius(canvas->theme, rect.height);
    libliui_result result = libliui_ui_canvas_draw_shadow(
        canvas, libliui_rect{rect.x, rect.y + 3.0f, rect.width, rect.height},
        radius, 12.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_draw_shadow(
        canvas, libliui_rect{rect.x, rect.y + 1.0f, rect.width, rect.height},
        radius, 4.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, radius, 1.0f, LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_text_style style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT,
        &style);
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
    float text_width = 0.0f;
    result = libliui_ui_canvas_measure_text(
        canvas, desc->text, desc->text_length, LIBLIUI_UI_TEXT_CAPTION,
        LIBLIUI_UI_THEME_COLOR_TEXT, &text_width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float x = rect.x + (rect.width - text_width) * 0.5f;
    const float baseline =
        std::round(rect.y + (rect.height - metrics.line_height) * 0.5f +
                   metrics.ascent);
    return libliui_ui_canvas_draw_text(
        canvas, x, baseline, desc->text, desc->text_length,
        LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT);
}
