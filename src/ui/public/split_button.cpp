#include "libliui/ui/split_button.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "libliui/ui/theme.h"

namespace {

constexpr float default_height = 40.0f;
constexpr float arrow_width = 28.0f;
constexpr float icon_size = 16.0f;
constexpr float icon_with_label = 22.0f;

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
    return (state & ~(LIBLIUI_UI_BUTTON_STATE_HOVERED |
                      LIBLIUI_UI_BUTTON_STATE_PRESSED |
                      LIBLIUI_UI_BUTTON_STATE_FOCUSED |
                      LIBLIUI_UI_BUTTON_STATE_DISABLED)) == 0;
}

bool valid_desc(const libliui_ui_split_button_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->label != nullptr && desc->label_length != 0 &&
           (desc->icon != nullptr || desc->icon_length == 0) &&
           desc->kind <= LIBLIUI_UI_BUTTON_DANGER &&
           valid_state(desc->main_state) && valid_state(desc->arrow_state) &&
           std::isfinite(desc->height) && desc->height >= 0.0f;
}

float button_height(const libliui_ui_split_button_desc *desc) noexcept {
    return desc->height > 0.0f ? desc->height : default_height;
}

libliui_ui_button_desc button_desc(
    const libliui_ui_split_button_desc *desc) noexcept {
    libliui_ui_button_desc button{};
    button.struct_size = sizeof(button);
    button.label = desc->label;
    button.label_length = desc->label_length;
    button.icon = desc->icon;
    button.icon_length = desc->icon_length;
    button.kind = desc->kind;
    button.state = 0;
    button.height = desc->height;
    return button;
}

libliui_result fill_radii_theme(const libliui_ui_canvas *canvas,
                                libliui_rect rect,
                                libliui_ui_theme_color_token token,
                                std::array<float, 4> radii) {
    libliui_color color{};
    libliui_result result =
        libliui_ui_theme_color(canvas->theme, token, &color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    return libliui_core_canvas_fill_rect_radii(canvas->core, rect, color,
                                              radii.data());
}

libliui_result fill_tint(const libliui_ui_canvas *canvas, libliui_rect rect,
                         float radius, const std::array<float, 4> &radii,
                         libliui_ui_theme_color_token token, float alpha) {
    libliui_color color{};
    const libliui_result result =
        libliui_ui_theme_color(canvas->theme, token, &color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    color.a *= alpha;
    return libliui_core_canvas_fill_rect_radii(canvas->core, rect, color,
                                              radii.data());
}

} // namespace

extern "C" libliui_result
libliui_ui_split_button_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_split_button_desc *desc, float *out_width,
    float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_ui_button_desc button = button_desc(desc);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result =
        libliui_ui_button_measure(canvas, &button, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    *out_width = width + arrow_width;
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_split_button_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_split_button_desc *desc,
                             libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect) ||
        rect.width <= arrow_width) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->main_state & LIBLIUI_UI_BUTTON_STATE_DISABLED) != 0 ||
        (desc->arrow_state & LIBLIUI_UI_BUTTON_STATE_DISABLED) != 0;
    const bool main_hovered =
        (desc->main_state & LIBLIUI_UI_BUTTON_STATE_HOVERED) != 0;
    const bool main_pressed =
        (desc->main_state & LIBLIUI_UI_BUTTON_STATE_PRESSED) != 0;
    const bool arrow_hovered =
        (desc->arrow_state & LIBLIUI_UI_BUTTON_STATE_HOVERED) != 0;
    const bool arrow_pressed =
        (desc->arrow_state & LIBLIUI_UI_BUTTON_STATE_PRESSED) != 0;
    float theme_radius = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_RADIUS, &theme_radius);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float radius =
        std::min(rect.height * 0.5f, std::max(0.0f, theme_radius) * 2.0f);
    const bool has_background =
        desc->kind != LIBLIUI_UI_BUTTON_GHOST;
    if (has_background) {
        if (!disabled && desc->kind == LIBLIUI_UI_BUTTON_TONAL) {
            result = fill_tint(canvas, rect, radius,
                               {radius, radius, radius, radius},
                               LIBLIUI_UI_THEME_COLOR_ACCENT, 0.13f);
        } else {
            const libliui_ui_theme_color_token background =
                disabled ? LIBLIUI_UI_THEME_COLOR_FILL
                : desc->kind == LIBLIUI_UI_BUTTON_PRIMARY
                    ? LIBLIUI_UI_THEME_COLOR_ACCENT
                : desc->kind == LIBLIUI_UI_BUTTON_DANGER
                    ? LIBLIUI_UI_THEME_COLOR_DANGER
                    : LIBLIUI_UI_THEME_COLOR_FILL;
            result = libliui_ui_canvas_fill(canvas, rect, radius, background);
        }
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const libliui_rect main_rect{rect.x, rect.y, rect.width - arrow_width,
                                 rect.height};
    const libliui_rect arrow_rect{rect.x + rect.width - arrow_width, rect.y,
                                  arrow_width, rect.height};
    if (!disabled) {
        if (main_hovered || main_pressed) {
            result = fill_radii_theme(
                canvas, main_rect,
                main_pressed ? LIBLIUI_UI_THEME_COLOR_PRESS
                             : LIBLIUI_UI_THEME_COLOR_HOVER,
                {radius, 0.0f, 0.0f, radius});
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        if (arrow_hovered || arrow_pressed) {
            result = fill_radii_theme(
                canvas, arrow_rect,
                arrow_pressed ? LIBLIUI_UI_THEME_COLOR_PRESS
                              : LIBLIUI_UI_THEME_COLOR_HOVER,
                {0.0f, radius, radius, 0.0f});
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
    }
    libliui_color divider{};
    result = libliui_ui_theme_color(
        canvas->theme,
        (desc->kind == LIBLIUI_UI_BUTTON_PRIMARY ||
         desc->kind == LIBLIUI_UI_BUTTON_DANGER) && !disabled
            ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
            : LIBLIUI_UI_THEME_COLOR_LINE,
        &divider);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if ((desc->kind == LIBLIUI_UI_BUTTON_PRIMARY ||
         desc->kind == LIBLIUI_UI_BUTTON_DANGER) && !disabled) {
        divider.a *= 0.35f;
    }
    result = libliui_core_canvas_fill_rect(
        canvas->core,
        libliui_rect{rect.x + rect.width - arrow_width,
                     rect.y + 8.0f, 1.0f,
                     std::max(0.0f, rect.height - 16.0f)},
        divider, 0.5f);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_ui_theme_color_token foreground =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : (desc->kind == LIBLIUI_UI_BUTTON_PRIMARY ||
           desc->kind == LIBLIUI_UI_BUTTON_DANGER)
            ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
        : desc->kind == LIBLIUI_UI_BUTTON_TONAL
            ? LIBLIUI_UI_THEME_COLOR_ACCENT
            : LIBLIUI_UI_THEME_COLOR_TEXT;
    libliui_text_style style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL, foreground, &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float label_width = 0.0f;
    result = libliui_core_canvas_measure_text(
        canvas->core, desc->label, desc->label_length, &style,
        &label_width);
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
    const bool has_icon = desc->icon_length != 0;
    if (has_icon) {
        const float start = has_icon
            ? main_rect.x +
                  (main_rect.width - label_width - icon_with_label) * 0.5f -
                  2.0f
            : 0.0f;
        result = libliui_ui_canvas_draw_icon(
            canvas, desc->icon, desc->icon_length,
            libliui_rect{start,
                         rect.y + (rect.height - icon_size) * 0.5f,
                         icon_size, icon_size},
            foreground);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const float label_x =
        has_icon
            ? main_rect.x +
                  (main_rect.width - label_width - icon_with_label) * 0.5f -
                  2.0f + icon_with_label
            : main_rect.x + (main_rect.width - label_width) * 0.5f;
    const float baseline =
        rect.y + (rect.height - metrics.line_height) * 0.5f +
        (metrics.line_height - metrics.ascent - metrics.descent) * 0.5f +
        metrics.ascent;
    result = libliui_ui_canvas_draw_text(
        canvas, label_x, baseline, desc->label, desc->label_length,
        LIBLIUI_UI_TEXT_LABEL, foreground);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const std::string_view chevron = "chevron-down";
    result = libliui_ui_canvas_draw_icon(
        canvas, chevron.data(),
        static_cast<std::uint32_t>(chevron.size()),
        libliui_rect{arrow_rect.x + (arrow_rect.width - icon_size) * 0.5f,
                     rect.y + (rect.height - icon_size) * 0.5f, icon_size,
                     icon_size},
        foreground);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (!disabled &&
        ((desc->main_state & LIBLIUI_UI_BUTTON_STATE_FOCUSED) != 0 ||
         (desc->arrow_state & LIBLIUI_UI_BUTTON_STATE_FOCUSED) != 0)) {
        result = libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return result;
}
