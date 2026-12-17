#include "libliui/ui/select.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace {

constexpr float default_height = 40.0f;
constexpr float minimum_width = 160.0f;
constexpr float icon_size = 16.0f;
constexpr float icon_gap = 8.0f;
constexpr const char *chevron_name = "chevron-down";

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

bool valid_state(std::uint32_t state) noexcept {
    return (state & ~(LIBLIUI_UI_SELECT_STATE_HOVERED |
                      LIBLIUI_UI_SELECT_STATE_FOCUSED |
                      LIBLIUI_UI_SELECT_STATE_DISABLED)) == 0;
}

bool valid_desc(const libliui_ui_select_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           valid_text(desc->value, desc->value_length) &&
           valid_text(desc->placeholder, desc->placeholder_length) &&
           valid_state(desc->state) && std::isfinite(desc->width);
}

float rounded_radius(const libliui_ui_theme *theme, float height) {
    float radius = 0.0f;
    if (libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                &radius) != LIBLIUI_RESULT_OK) {
        return 0.0f;
    }
    return std::min(height * 0.5f, radius * 2.0f);
}

std::string_view shown_text(const libliui_ui_select_desc *desc) noexcept {
    if (desc->value_length != 0) {
        return std::string_view(desc->value, desc->value_length);
    }
    if (desc->placeholder_length != 0) {
        return std::string_view(desc->placeholder,
                                desc->placeholder_length);
    }
    return {};
}

} // namespace

extern "C" libliui_result
libliui_ui_select_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_select_desc *desc,
                          float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float pad = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_FIELD_PAD_X, &pad);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float content = 0.0f;
    const std::string_view text = shown_text(desc);
    if (!text.empty()) {
        result = libliui_ui_canvas_measure_text(
            canvas, text.data(),
            static_cast<std::uint32_t>(text.size()),
            LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT, &content);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    *out_width = desc->width > 0.0f
                     ? desc->width
                     : std::max(minimum_width,
                                pad * 2.0f + content + icon_gap + icon_size);
    *out_height = default_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_select_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_select_desc *desc,
                       libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_SELECT_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_SELECT_STATE_FOCUSED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_SELECT_STATE_HOVERED) != 0;
    float pad = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_FIELD_PAD_X, &pad);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float radius = rounded_radius(canvas->theme, rect.height);
    if (!disabled) {
        result = libliui_ui_canvas_draw_shadow(
            canvas, rect, radius, 2.5f,
            LIBLIUI_UI_THEME_COLOR_SHADOW);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_FILL);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (!disabled) {
        result = libliui_ui_canvas_fill_gradient(
            canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_HOVER,
            LIBLIUI_UI_THEME_COLOR_FILL);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = libliui_ui_canvas_stroke(
            canvas, rect, radius, 1.0f,
            LIBLIUI_UI_THEME_COLOR_BORDER);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (hovered && !focused && !disabled) {
        result = libliui_ui_canvas_fill(
            canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_HOVER);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (focused && !disabled) {
        result = libliui_ui_canvas_stroke(
            canvas, rect, radius, 1.0f, LIBLIUI_UI_THEME_COLOR_ACCENT);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const bool has_value = desc->value_length != 0;
    const std::string_view text = shown_text(desc);
    const libliui_ui_theme_color_token foreground =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : has_value ? LIBLIUI_UI_THEME_COLOR_TEXT
                    : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    const libliui_ui_theme_color_token icon_color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                 : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    result = libliui_ui_canvas_draw_icon(
        canvas, chevron_name,
        static_cast<std::uint32_t>(std::string_view(chevron_name).size()),
        libliui_rect{rect.x + rect.width - pad - icon_size,
                     rect.y + (rect.height - icon_size) * 0.5f, icon_size,
                     icon_size},
        icon_color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (!text.empty()) {
        const float inner_x = rect.x + pad;
        const float inner_width =
            std::max(0.0f, rect.width - pad * 2.0f - icon_size - icon_gap);
        if (inner_width > 0.0f) {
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
            result = libliui_core_canvas_push_clip(
                canvas->core,
                libliui_rect{inner_x, rect.y, inner_width, rect.height});
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            const float baseline =
                std::round(rect.y +
                           (rect.height - metrics.line_height) * 0.5f +
                           metrics.ascent);
            const libliui_result drawn = libliui_ui_canvas_draw_text(
                canvas, inner_x, baseline, text.data(),
                static_cast<std::uint32_t>(text.size()),
                LIBLIUI_UI_TEXT_LABEL, foreground);
            const libliui_result popped =
                libliui_core_canvas_pop_clip(canvas->core);
            if (drawn != LIBLIUI_RESULT_OK) {
                return drawn;
            }
            if (popped != LIBLIUI_RESULT_OK) {
                return popped;
            }
        }
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
