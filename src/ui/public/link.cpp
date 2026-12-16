#include "libliui/ui/link.h"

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

bool valid_state(std::uint32_t state) noexcept {
    return (state & ~(LIBLIUI_UI_LINK_STATE_HOVERED |
                      LIBLIUI_UI_LINK_STATE_FOCUSED |
                      LIBLIUI_UI_LINK_STATE_DISABLED)) == 0;
}

bool valid_role(std::uint32_t role) noexcept {
    return role <= LIBLIUI_UI_TEXT_MICRO;
}

bool valid_color(std::uint32_t color) noexcept {
    return color <= LIBLIUI_UI_THEME_COLOR_WATER;
}

bool valid_desc(const libliui_ui_link_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->label != nullptr && desc->label_length != 0 &&
           valid_role(desc->role) && valid_color(desc->color) &&
           valid_state(desc->state);
}

} // namespace

extern "C" libliui_result
libliui_ui_link_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_link_desc *desc,
                        float *out_width,
                        float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, static_cast<libliui_ui_text_role>(desc->role),
        static_cast<libliui_ui_theme_color_token>(desc->color), &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float width = 0.0f;
    result = libliui_core_canvas_measure_text(
        canvas->core, desc->label, desc->label_length, &style, &width);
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
    *out_width = std::ceil(width) + 1.0f;
    *out_height = metrics.line_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_link_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_link_desc *desc,
                     libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_LINK_STATE_DISABLED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_LINK_STATE_HOVERED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_LINK_STATE_FOCUSED) != 0;
    const libliui_ui_theme_color_token color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : hovered ? LIBLIUI_UI_THEME_COLOR_TEXT
                  : static_cast<libliui_ui_theme_color_token>(desc->color);
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, static_cast<libliui_ui_text_role>(desc->role), color,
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
    result = libliui_core_canvas_measure_text(
        canvas->core, desc->label, desc->label_length, &style, &text_width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float baseline =
        std::round(rect.y + (rect.height - metrics.line_height) * 0.5f +
                   metrics.ascent);
    result = libliui_ui_canvas_draw_text(
        canvas, rect.x, baseline, desc->label, desc->label_length,
        static_cast<libliui_ui_text_role>(desc->role), color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (hovered && !disabled) {
        libliui_color underline{style.color.r, style.color.g, style.color.b,
                                style.color.a * 0.55f};
        result = libliui_core_canvas_fill_rect(
            canvas->core,
            libliui_rect{rect.x, std::round(baseline + 2.0f), text_width,
                         1.0f},
            underline, 0.0f);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
