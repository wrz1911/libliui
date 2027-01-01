#include "libliui/ui/toast.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float toast_height = 40.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return (text != nullptr && length != 0) || (text == nullptr && length == 0);
}

bool valid_desc(const libliui_ui_toast_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->text != nullptr && desc->text_length != 0 &&
           valid_text(desc->icon, desc->icon_length);
}

float rounded_radius(const libliui_ui_theme *theme, float height) {
    float radius = 0.0f;
    if (libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                &radius) != LIBLIUI_RESULT_OK) {
        return 0.0f;
    }
    // 与 8px 微圆角设计语言统一：非胶囊控件不使用 radius*2 半圆药丸。
    return std::min(height * 0.5f, std::max(0.0f, radius));
}

} // namespace

extern "C" libliui_result
libliui_ui_toast_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_toast_desc *desc,
                         float *out_width,
                         float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float width = 0.0f;
    const libliui_result result = libliui_ui_canvas_measure_text(
        canvas, desc->text, desc->text_length, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT, &width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    *out_width = std::max(96.0f, std::ceil(width) + 56.0f);
    *out_height = toast_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_toast_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_toast_desc *desc,
                      libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float radius = rounded_radius(canvas->theme, rect.height);
    libliui_result result = libliui_ui_canvas_draw_shadow(
        canvas, libliui_rect{rect.x, rect.y + 6.0f, rect.width, rect.height},
        radius, 24.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_draw_shadow(
        canvas, libliui_rect{rect.x, rect.y + 1.5f, rect.width, rect.height},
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
    const char *icon =
        desc->icon_length != 0 ? desc->icon : "info";
    const std::uint32_t icon_length =
        desc->icon_length != 0 ? desc->icon_length : 4u;
    result = libliui_ui_canvas_draw_icon(
        canvas, icon, icon_length,
        libliui_rect{rect.x + 16.0f, rect.y + 12.0f, 16.0f, 16.0f},
        desc->error ? LIBLIUI_UI_THEME_COLOR_DANGER
                    : LIBLIUI_UI_THEME_COLOR_ACCENT);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_text_style style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT,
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
    const float baseline =
        std::round(rect.y + (rect.height - metrics.line_height) * 0.5f +
                   metrics.ascent);
    const float text_x = rect.x + 40.0f;
    const float text_width = std::max(0.0f, rect.width - 56.0f);
    if (text_width <= 0.0f) {
        return LIBLIUI_RESULT_OK;
    }
    result = libliui_core_canvas_push_clip(
        canvas->core,
        libliui_rect{text_x, rect.y, text_width, rect.height});
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_draw_text(
        canvas, text_x, baseline, desc->text, desc->text_length,
        LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT);
    const libliui_result pop_result =
        libliui_core_canvas_pop_clip(canvas->core);
    return result != LIBLIUI_RESULT_OK ? result : pop_result;
}
