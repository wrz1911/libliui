#include "libliui/ui/button.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_height = 40.0f;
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

bool valid_kind(std::uint32_t kind) noexcept {
    return kind <= LIBLIUI_UI_BUTTON_DANGER;
}

libliui_result fill_tint(const libliui_ui_canvas *canvas, libliui_rect rect,
                         float radius, libliui_ui_theme_color_token token,
                         float alpha) {
    libliui_color color{};
    const libliui_result result =
        libliui_ui_theme_color(canvas->theme, token, &color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    color.a *= alpha;
    return libliui_core_canvas_fill_rect(canvas->core, rect, color, radius);
}

libliui_result fill_dim_overlay(const libliui_ui_canvas *canvas,
                                libliui_rect rect, float radius,
                                float alpha) {
    const libliui_color overlay{0.0f, 0.0f, 0.0f, alpha};
    return libliui_core_canvas_fill_rect(canvas->core, rect, overlay, radius);
}

bool valid_state(std::uint32_t state) noexcept {
    return (state & ~(LIBLIUI_UI_BUTTON_STATE_HOVERED |
                      LIBLIUI_UI_BUTTON_STATE_PRESSED |
                      LIBLIUI_UI_BUTTON_STATE_FOCUSED |
                      LIBLIUI_UI_BUTTON_STATE_DISABLED)) == 0;
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr || length == 0;
}

bool valid_desc(const libliui_ui_button_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           valid_text(desc->label, desc->label_length) &&
           valid_text(desc->icon, desc->icon_length) &&
           valid_kind(desc->kind) && valid_state(desc->state) &&
           std::isfinite(desc->height) && desc->height >= 0.0f;
}

float button_height(const libliui_ui_button_desc *desc) noexcept {
    return desc->height > 0.0f ? desc->height : default_height;
}

float rounded_radius(const libliui_ui_theme *theme, float height) {
    float radius = 0.0f;
    if (libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                &radius) != LIBLIUI_RESULT_OK) {
        return 0.0f;
    }
    // 直接用主题圆角本身而非 2 倍值，避免按钮变成半圆药丸胶囊，保持微圆角。
    return std::min(height * 0.5f, std::max(0.0f, radius));
}

} // namespace

extern "C" libliui_result
libliui_ui_button_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_button_desc *desc,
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
    const bool has_label = desc->label_length != 0;
    const bool has_icon = desc->icon_length != 0;
    const float width = std::round(
        label_width + (has_icon ? icon_with_label : 0.0f) +
        (has_label ? (has_icon ? 32.0f : 36.0f) : 18.0f));
    *out_width = std::max(0.0f, width);
    *out_height = button_height(desc);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_button_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_button_desc *desc,
                       libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::uint32_t state = desc->state;
    const bool disabled =
        (state & LIBLIUI_UI_BUTTON_STATE_DISABLED) != 0;
    const bool pressed = (state & LIBLIUI_UI_BUTTON_STATE_PRESSED) != 0;
    const bool hovered = (state & LIBLIUI_UI_BUTTON_STATE_HOVERED) != 0;
    const bool focused = (state & LIBLIUI_UI_BUTTON_STATE_FOCUSED) != 0;

    libliui_ui_theme_color_token background =
        LIBLIUI_UI_THEME_COLOR_FILL;
    libliui_ui_theme_color_token foreground =
        LIBLIUI_UI_THEME_COLOR_TEXT;
    bool has_background = true;
    switch (desc->kind) {
        case LIBLIUI_UI_BUTTON_PRIMARY:
            background = LIBLIUI_UI_THEME_COLOR_ACCENT;
            foreground = LIBLIUI_UI_THEME_COLOR_ON_ACCENT;
            break;
        case LIBLIUI_UI_BUTTON_SECONDARY:
            background = LIBLIUI_UI_THEME_COLOR_FILL;
            foreground = LIBLIUI_UI_THEME_COLOR_TEXT;
            break;
        case LIBLIUI_UI_BUTTON_GHOST:
            has_background = false;
            foreground = LIBLIUI_UI_THEME_COLOR_TEXT;
            break;
        case LIBLIUI_UI_BUTTON_TONAL:
            background = LIBLIUI_UI_THEME_COLOR_ACCENT;
            foreground = LIBLIUI_UI_THEME_COLOR_ACCENT;
            break;
        case LIBLIUI_UI_BUTTON_DANGER:
            background = LIBLIUI_UI_THEME_COLOR_DANGER;
            foreground = LIBLIUI_UI_THEME_COLOR_ON_ACCENT;
            break;
        default:
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (disabled) {
        background = LIBLIUI_UI_THEME_COLOR_FILL;
        foreground = LIBLIUI_UI_THEME_COLOR_FAINT;
        has_background = desc->kind != LIBLIUI_UI_BUTTON_GHOST;
    }
    const float radius = rounded_radius(canvas->theme, rect.height);
    if (has_background) {
        libliui_result result = LIBLIUI_RESULT_OK;
        if (!disabled && desc->kind == LIBLIUI_UI_BUTTON_TONAL) {
            result = fill_tint(canvas, rect, radius,
                               LIBLIUI_UI_THEME_COLOR_ACCENT, 0.13f);
        } else {
            result = libliui_ui_canvas_fill(canvas, rect, radius,
                                            background);
        }
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        // 仅 secondary 保留 1px 细描边；按钮不画投影，遵循 line-over-depth。
        if (!disabled &&
            desc->kind == LIBLIUI_UI_BUTTON_SECONDARY) {
            result = libliui_ui_canvas_stroke(
                canvas, rect, radius, 1.0f,
                LIBLIUI_UI_THEME_COLOR_BORDER);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
    }
    if (!disabled && (pressed || hovered)) {
        libliui_result result = LIBLIUI_RESULT_OK;
        switch (desc->kind) {
            case LIBLIUI_UI_BUTTON_PRIMARY:
            case LIBLIUI_UI_BUTTON_DANGER:
                // 主色/危险按钮只叠半透明暗层加深，不覆盖成中性浅底导致白字失读。
                result = fill_dim_overlay(canvas, rect, radius,
                                          pressed ? 0.16f : 0.08f);
                break;
            case LIBLIUI_UI_BUTTON_TONAL:
                // tonal 按钮叠加同色相雾度加深，保留主题色文字对比。
                result = fill_tint(
                    canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_ACCENT,
                    pressed ? 0.14f : 0.08f);
                break;
            case LIBLIUI_UI_BUTTON_GHOST:
            case LIBLIUI_UI_BUTTON_SECONDARY:
                result = libliui_ui_canvas_fill(
                    canvas, rect, radius,
                    LIBLIUI_UI_THEME_COLOR_HOVER);
                if (result == LIBLIUI_RESULT_OK && pressed) {
                    result = fill_dim_overlay(canvas, rect, radius, 0.05f);
                }
                break;
            default:
                break;
        }
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }

    const bool has_label = desc->label_length != 0;
    const bool has_icon = desc->icon_length != 0;
    libliui_text_style style{};
    libliui_core_text_metrics metrics{};
    float label_width = 0.0f;
    if (has_label) {
        libliui_result result = libliui_ui_canvas_text_style(
            canvas->theme, LIBLIUI_UI_TEXT_LABEL, foreground, &style);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = libliui_core_canvas_measure_text(
            canvas->core, desc->label, desc->label_length, &style,
            &label_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        metrics.struct_size = sizeof(metrics);
        result = libliui_core_canvas_text_metrics(canvas->core, &style,
                                                  &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }

    float icon_x = rect.x;
    float label_x = rect.x;
    if (has_icon && has_label) {
        const float start = rect.x +
                            (rect.width - label_width - icon_with_label) *
                                0.5f -
                            2.0f;
        icon_x = start;
        label_x = start + icon_with_label;
    } else if (has_icon) {
        icon_x = rect.x + (rect.width - icon_size) * 0.5f;
    } else if (has_label) {
        label_x = rect.x + (rect.width - label_width) * 0.5f;
    }
    if (has_icon) {
        const libliui_result result = libliui_ui_canvas_draw_icon(
            canvas, desc->icon, desc->icon_length,
            libliui_rect{icon_x, rect.y + (rect.height - icon_size) * 0.5f,
                         icon_size, icon_size},
            foreground);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (has_label) {
        const float baseline = rect.y +
                               (rect.height - metrics.line_height) * 0.5f +
                               metrics.ascent;
        const libliui_result result = libliui_ui_canvas_draw_text(
            canvas, label_x, baseline, desc->label, desc->label_length,
            LIBLIUI_UI_TEXT_LABEL, foreground);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
