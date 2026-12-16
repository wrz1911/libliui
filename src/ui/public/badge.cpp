#include "libliui/ui/badge.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float badge_height = 20.0f;
constexpr float pad_x = 8.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_badge_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->label != nullptr && desc->label_length != 0 &&
           desc->tone <= LIBLIUI_UI_BADGE_TONE_DANGER;
}

libliui_ui_theme_color_token text_color(std::uint32_t tone) noexcept {
    return tone == LIBLIUI_UI_BADGE_TONE_NEUTRAL
               ? LIBLIUI_UI_THEME_COLOR_TEXT_DIM
               : LIBLIUI_UI_THEME_COLOR_ON_ACCENT;
}

libliui_ui_theme_color_token fill_color(std::uint32_t tone) noexcept {
    if (tone == LIBLIUI_UI_BADGE_TONE_ACCENT) {
        return LIBLIUI_UI_THEME_COLOR_ACCENT;
    }
    if (tone == LIBLIUI_UI_BADGE_TONE_DANGER) {
        return LIBLIUI_UI_THEME_COLOR_DANGER;
    }
    return LIBLIUI_UI_THEME_COLOR_LINE;
}

} // namespace

extern "C" libliui_result
libliui_ui_badge_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_badge_desc *desc,
                         float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float content = 0.0f;
    const libliui_result result = libliui_ui_canvas_measure_text(
        canvas, desc->label, desc->label_length, LIBLIUI_UI_TEXT_MICRO,
        text_color(desc->tone), &content);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    *out_width = std::ceil(content) + pad_x * 2.0f;
    *out_height = badge_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_badge_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_badge_desc *desc,
                      libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float radius = std::min(rect.width, rect.height) * 0.5f;
    libliui_result result = libliui_ui_canvas_fill(
        canvas, rect, radius, fill_color(desc->tone));
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_ui_theme_color_token color = text_color(desc->tone);
    libliui_text_style style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_MICRO, color, &style);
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
    float content = 0.0f;
    result = libliui_ui_canvas_measure_text(
        canvas, desc->label, desc->label_length, LIBLIUI_UI_TEXT_MICRO,
        color, &content);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float x = rect.x + std::max(0.0f, (rect.width - content) * 0.5f);
    const float baseline =
        rect.y + (rect.height - metrics.line_height) * 0.5f +
        metrics.ascent;
    result = libliui_core_canvas_push_clip(canvas->core, rect);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_result drawn = libliui_ui_canvas_draw_text(
        canvas, x, baseline, desc->label, desc->label_length,
        LIBLIUI_UI_TEXT_MICRO, color);
    const libliui_result popped =
        libliui_core_canvas_pop_clip(canvas->core);
    return drawn != LIBLIUI_RESULT_OK ? drawn : popped;
}
