#include "libliui/ui/chip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_height = 34.0f;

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
    return (state & ~(LIBLIUI_UI_CHIP_STATE_HOVERED |
                      LIBLIUI_UI_CHIP_STATE_PRESSED |
                      LIBLIUI_UI_CHIP_STATE_FOCUSED |
                      LIBLIUI_UI_CHIP_STATE_DISABLED)) == 0;
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr || length == 0;
}

bool valid_desc(const libliui_ui_chip_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           valid_text(desc->label, desc->label_length) &&
           valid_text(desc->icon, desc->icon_length) &&
           valid_text(desc->lead, desc->lead_length) &&
           valid_state(desc->state) && std::isfinite(desc->height) &&
           desc->height >= 0.0f;
}

float chip_height(const libliui_ui_chip_desc *desc) noexcept {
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
libliui_ui_chip_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_chip_desc *desc,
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
    const bool has_icon = desc->icon_length != 0;
    const bool has_lead = desc->lead_length != 0;
    *out_width = std::ceil(label_width) + 28.0f +
                 (has_icon ? 18.0f : 0.0f) +
                 (has_lead ? 22.0f : 0.0f);
    *out_height = chip_height(desc);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_chip_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_chip_desc *desc,
                     libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_CHIP_STATE_DISABLED) != 0;
    const bool pressed =
        (desc->state & LIBLIUI_UI_CHIP_STATE_PRESSED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_CHIP_STATE_HOVERED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_CHIP_STATE_FOCUSED) != 0;
    const float radius = rounded_radius(canvas->theme, rect.height);
    libliui_result result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_FILL);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (desc->selected) {
        libliui_color accent{};
        result = libliui_ui_theme_color(
            canvas->theme, LIBLIUI_UI_THEME_COLOR_ACCENT, &accent);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        accent.a = disabled ? 0.08f : 0.16f;
        result = libliui_core_canvas_fill_rect(canvas->core, rect,
                                               accent, radius);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (!disabled && (pressed || hovered)) {
        result = libliui_ui_canvas_fill(
            canvas, rect, radius,
            pressed ? LIBLIUI_UI_THEME_COLOR_PRESS
                    : LIBLIUI_UI_THEME_COLOR_HOVER);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const libliui_ui_theme_color_token foreground =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : desc->selected ? LIBLIUI_UI_THEME_COLOR_ACCENT
        : hovered ? LIBLIUI_UI_THEME_COLOR_TEXT
                  : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    const bool has_label = desc->label_length != 0;
    const bool has_icon = desc->icon_length != 0;
    const bool has_lead = desc->lead_length != 0;
    float label_width = 0.0f;
    libliui_text_style style{};
    libliui_core_text_metrics metrics{};
    if (has_label) {
        result = libliui_ui_canvas_text_style(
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
    const float lead_offset = has_lead ? 22.0f : 0.0f;
    if (has_lead) {
        result = libliui_ui_canvas_draw_icon(
            canvas, desc->lead, desc->lead_length,
            libliui_rect{rect.x + 12.0f,
                         rect.y + (rect.height - 16.0f) * 0.5f, 16.0f,
                         16.0f},
            foreground);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (has_label) {
        const float baseline = rect.y +
                               (rect.height - metrics.line_height) * 0.5f +
                               metrics.ascent;
        result = libliui_ui_canvas_draw_text(
            canvas, rect.x + 14.0f + lead_offset, baseline, desc->label,
            desc->label_length, LIBLIUI_UI_TEXT_LABEL, foreground);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (has_icon) {
        result = libliui_ui_canvas_draw_icon(
            canvas, desc->icon, desc->icon_length,
            libliui_rect{rect.x + 18.0f + lead_offset + label_width,
                         rect.y + (rect.height - 14.0f) * 0.5f, 14.0f,
                         14.0f},
            foreground);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
