#include "libliui/ui/canvas.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

bool valid_text_role(libliui_ui_text_role role) noexcept {
    return role >= LIBLIUI_UI_TEXT_NUMERAL &&
           role <= LIBLIUI_UI_TEXT_MICRO;
}

bool valid_color(libliui_ui_theme_color_token color) noexcept {
    return color >= LIBLIUI_UI_THEME_COLOR_BG &&
           color <= LIBLIUI_UI_THEME_COLOR_WATER;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width >= 0.0f && rect.height >= 0.0f;
}

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

float role_size(libliui_ui_text_role role) noexcept {
    switch (role) {
        case LIBLIUI_UI_TEXT_NUMERAL:
            return 44.0f;
        case LIBLIUI_UI_TEXT_DISPLAY:
            return 28.0f;
        case LIBLIUI_UI_TEXT_TITLE:
            return 20.0f;
        case LIBLIUI_UI_TEXT_HEADING:
            return 16.0f;
        case LIBLIUI_UI_TEXT_LEAD:
            return 15.0f;
        case LIBLIUI_UI_TEXT_BODY:
            return 14.0f;
        case LIBLIUI_UI_TEXT_LABEL:
            return 13.0f;
        case LIBLIUI_UI_TEXT_CAPTION:
            return 12.0f;
        case LIBLIUI_UI_TEXT_MICRO:
            return 11.0f;
    }
    return 14.0f;
}

} // namespace

extern "C" void
libliui_ui_canvas_init(libliui_ui_canvas *canvas,
                       libliui_core_canvas *core,
                       const libliui_ui_theme *theme) {
    if (canvas == nullptr) {
        return;
    }
    canvas->struct_size = sizeof(*canvas);
    canvas->core = core;
    canvas->theme = theme;
}

extern "C" libliui_result
libliui_ui_canvas_text_style(const libliui_ui_theme *theme,
                             libliui_ui_text_role role,
                             libliui_ui_theme_color_token color,
                             libliui_text_style *out_style) {
    if (theme == nullptr || out_style == nullptr ||
        !valid_text_role(role) || !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float font_size = 0.0f;
    const libliui_result metric_result =
        libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_FONT_SIZE,
                                &font_size);
    if (metric_result != LIBLIUI_RESULT_OK) {
        return metric_result;
    }
    libliui_color color_value{};
    const libliui_result color_result =
        libliui_ui_theme_color(theme, color, &color_value);
    if (color_result != LIBLIUI_RESULT_OK) {
        return color_result;
    }
    *out_style = libliui_text_style{};
    out_style->struct_size = sizeof(*out_style);
    out_style->size = role_size(role) * (font_size / 14.0f);
    out_style->color = color_value;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_canvas_draw_text(const libliui_ui_canvas *canvas,
                            float x,
                            float baseline,
                            const char *utf8,
                            uint32_t utf8_length,
                            libliui_ui_text_role role,
                            libliui_ui_theme_color_token color) {
    if (!valid_canvas(canvas) || utf8 == nullptr || !valid_text_role(role) ||
        !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_text_style style{};
    const libliui_result style_result =
        libliui_ui_canvas_text_style(canvas->theme, role, color, &style);
    if (style_result != LIBLIUI_RESULT_OK) {
        return style_result;
    }
    return libliui_core_canvas_draw_text(canvas->core, x, baseline, utf8,
                                         utf8_length, &style);
}

extern "C" libliui_result
libliui_ui_canvas_measure_text(const libliui_ui_canvas *canvas,
                               const char *utf8,
                               uint32_t utf8_length,
                               libliui_ui_text_role role,
                               libliui_ui_theme_color_token color,
                               float *out_width) {
    if (!valid_canvas(canvas) || utf8 == nullptr || out_width == nullptr ||
        !valid_text_role(role) || !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_text_style style{};
    const libliui_result style_result =
        libliui_ui_canvas_text_style(canvas->theme, role, color, &style);
    if (style_result != LIBLIUI_RESULT_OK) {
        return style_result;
    }
    return libliui_core_canvas_measure_text(canvas->core, utf8, utf8_length,
                                            &style, out_width);
}

extern "C" libliui_result
libliui_ui_canvas_fill(const libliui_ui_canvas *canvas,
                       libliui_rect rect,
                       float radius,
                       libliui_ui_theme_color_token color) {
    if (!valid_canvas(canvas) || !valid_rect(rect) || radius < 0.0f ||
        !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_color color_value{};
    const libliui_result color_result =
        libliui_ui_theme_color(canvas->theme, color, &color_value);
    if (color_result != LIBLIUI_RESULT_OK) {
        return color_result;
    }
    return libliui_core_canvas_fill_rect(canvas->core, rect, color_value,
                                         radius);
}

extern "C" libliui_result
libliui_ui_canvas_stroke(const libliui_ui_canvas *canvas,
                         libliui_rect rect,
                         float radius,
                         float width,
                         libliui_ui_theme_color_token color) {
    if (!valid_canvas(canvas) || !valid_rect(rect) || radius < 0.0f ||
        width <= 0.0f || !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_color color_value{};
    const libliui_result color_result =
        libliui_ui_theme_color(canvas->theme, color, &color_value);
    if (color_result != LIBLIUI_RESULT_OK) {
        return color_result;
    }
    return libliui_core_canvas_stroke_rect(canvas->core, rect, color_value,
                                           radius, width);
}

extern "C" libliui_result
libliui_ui_canvas_draw_shadow(const libliui_ui_canvas *canvas,
                              libliui_rect rect,
                              float radius,
                              float blur,
                              libliui_ui_theme_color_token color) {
    if (!valid_canvas(canvas) || !valid_rect(rect) || radius < 0.0f ||
        blur <= 0.0f || !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_color color_value{};
    const libliui_result color_result =
        libliui_ui_theme_color(canvas->theme, color, &color_value);
    if (color_result != LIBLIUI_RESULT_OK) {
        return color_result;
    }
    return libliui_core_canvas_draw_shadow(canvas->core, rect, color_value,
                                           radius, blur);
}

extern "C" libliui_result
libliui_ui_canvas_fill_gradient(const libliui_ui_canvas *canvas,
                                libliui_rect rect,
                                float radius,
                                libliui_ui_theme_color_token top,
                                libliui_ui_theme_color_token bottom) {
    if (!valid_canvas(canvas) || !valid_rect(rect) || radius < 0.0f ||
        !valid_color(top) || !valid_color(bottom)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_color top_value{};
    libliui_color bottom_value{};
    libliui_result result =
        libliui_ui_theme_color(canvas->theme, top, &top_value);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_theme_color(canvas->theme, bottom, &bottom_value);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    return libliui_core_canvas_fill_rect_gradient(
        canvas->core, rect, top_value, bottom_value, radius);
}

extern "C" libliui_result
libliui_ui_canvas_draw_arc(const libliui_ui_canvas *canvas,
                           libliui_rect rect,
                           float thickness,
                           float start_angle,
                           float sweep_angle,
                           libliui_ui_theme_color_token color) {
    if (!valid_canvas(canvas) || !valid_rect(rect) || thickness <= 0.0f ||
        !std::isfinite(start_angle) || !std::isfinite(sweep_angle) ||
        !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_color color_value{};
    const libliui_result color_result =
        libliui_ui_theme_color(canvas->theme, color, &color_value);
    if (color_result != LIBLIUI_RESULT_OK) {
        return color_result;
    }
    return libliui_core_canvas_draw_arc(canvas->core, rect, thickness,
                                        start_angle, sweep_angle,
                                        color_value);
}

extern "C" libliui_result
libliui_ui_canvas_draw_focus_ring(const libliui_ui_canvas *canvas,
                                  libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_color color{};
    float width = 0.0f;
    float offset = 0.0f;
    float radius = 0.0f;
    libliui_result result = libliui_ui_theme_color(
        canvas->theme, LIBLIUI_UI_THEME_COLOR_FOCUS_RING, &color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_FOCUS_RING_WIDTH, &width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_FOCUS_RING_OFFSET, &offset);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_RADIUS, &radius);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (width <= 0.0f) {
        return LIBLIUI_RESULT_OK;
    }
    const float ring_offset = std::max(0.0f, offset);
    const float control_radius =
        std::min(rect.height * 0.5f, radius * 2.0f);
    const libliui_rect outer{
        rect.x - ring_offset,
        rect.y - ring_offset,
        rect.width + ring_offset * 2.0f,
        rect.height + ring_offset * 2.0f,
    };
    return libliui_core_canvas_stroke_rect(
        canvas->core, outer, color, control_radius + ring_offset, width);
}

extern "C" libliui_result
libliui_ui_canvas_draw_separator(const libliui_ui_canvas *canvas,
                                 libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_color color{};
    const libliui_result color_result = libliui_ui_theme_color(
        canvas->theme, LIBLIUI_UI_THEME_COLOR_LINE, &color);
    if (color_result != LIBLIUI_RESULT_OK) {
        return color_result;
    }
    return libliui_core_canvas_draw_hairline(canvas->core, rect, color);
}

extern "C" libliui_result
libliui_ui_canvas_draw_icon(const libliui_ui_canvas *canvas,
                            const char *name,
                            uint32_t name_length,
                            libliui_rect rect,
                            libliui_ui_theme_color_token color) {
    if (!valid_canvas(canvas) || name == nullptr || !valid_rect(rect) ||
        !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_color color_value{};
    const libliui_result color_result =
        libliui_ui_theme_color(canvas->theme, color, &color_value);
    if (color_result != LIBLIUI_RESULT_OK) {
        return color_result;
    }
    return libliui_core_canvas_draw_icon(canvas->core, name, name_length,
                                         rect, color_value);
}
