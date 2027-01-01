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
    // 与 8px 微圆角设计语言统一：非胶囊控件不使用 radius*2 半圆药丸。
    return std::min(height * 0.5f, std::max(0.0f, radius));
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
    // 高反差 Tooltip：底色用 text token（浅色主题为深墨灰、深色主题为浅灰），
    // 文字用 bg token（随主题反转成近白/深墨），与白色卡片/按钮/分段底色形成一眼可辨的提示层级。
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_TEXT);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_text_style style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_BG,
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
        LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_BG);
}
