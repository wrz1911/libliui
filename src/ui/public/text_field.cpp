#include "libliui/ui/text_field.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace {

constexpr float default_height = 40.0f;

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
    return (state & ~(LIBLIUI_UI_TEXT_FIELD_STATE_HOVERED |
                      LIBLIUI_UI_TEXT_FIELD_STATE_FOCUSED |
                      LIBLIUI_UI_TEXT_FIELD_STATE_DISABLED)) == 0;
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr || length == 0;
}

bool valid_desc(const libliui_ui_text_field_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           valid_text(desc->value, desc->value_length) &&
           valid_text(desc->placeholder, desc->placeholder_length) &&
           valid_text(desc->icon, desc->icon_length) &&
           valid_text(desc->shortcut, desc->shortcut_length) &&
           valid_state(desc->state) && std::isfinite(desc->height) &&
           desc->height >= 0.0f;
}

float field_height(const libliui_ui_text_field_desc *desc) noexcept {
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

std::size_t count_codepoints(std::string_view text) noexcept {
    std::size_t count = 0;
    for (const unsigned char byte : text) {
        if ((byte & 0xc0u) != 0x80u) {
            ++count;
        }
    }
    return count;
}

std::string masked_value(std::string_view text) {
    std::string masked;
    masked.reserve(count_codepoints(text) * 3u);
    for (std::size_t i = 0; i < count_codepoints(text); ++i) {
        masked.append("\xe2\x80\xa2");
    }
    return masked;
}

struct ShownText {
    std::string text;
    bool is_placeholder = false;
};

ShownText shown_text(const libliui_ui_text_field_desc *desc) {
    if (desc->value_length != 0) {
        if (desc->secret) {
            ShownText shown;
            shown.text = masked_value(
                std::string_view(desc->value, desc->value_length));
            return shown;
        }
        return ShownText{
            .text = std::string(desc->value, desc->value_length)};
    }
    return ShownText{
        .text = desc->placeholder_length != 0
                    ? std::string(desc->placeholder,
                                  desc->placeholder_length)
                    : std::string{},
        .is_placeholder = true,
    };
}

} // namespace

extern "C" libliui_result
libliui_ui_text_field_measure(const libliui_ui_canvas *canvas,
                              const libliui_ui_text_field_desc *desc,
                              float *out_width,
                              float *out_height) {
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
    const ShownText shown = shown_text(desc);
    float content = 0.0f;
    if (!shown.text.empty()) {
        const libliui_ui_theme_color_token color =
            shown.is_placeholder ? LIBLIUI_UI_THEME_COLOR_FAINT
                                 : LIBLIUI_UI_THEME_COLOR_TEXT;
        result = libliui_ui_canvas_measure_text(
            canvas, shown.text.data(),
            static_cast<std::uint32_t>(shown.text.size()),
            LIBLIUI_UI_TEXT_LABEL, color, &content);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const float height = field_height(desc);
    float width = pad + (desc->icon_length != 0 ? 24.0f : 0.0f) + content;
    if (desc->value_length != 0) {
        width += height;
    } else {
        float key_width = 0.0f;
        if (desc->shortcut_length != 0) {
            float shortcut_width = 0.0f;
            result = libliui_ui_canvas_measure_text(
                canvas, desc->shortcut, desc->shortcut_length,
                LIBLIUI_UI_TEXT_MICRO, LIBLIUI_UI_THEME_COLOR_FAINT,
                &shortcut_width);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            key_width = std::max(18.0f, std::ceil(shortcut_width) + 10.0f);
        }
        width += key_width > 0.0f ? key_width + pad : pad;
    }
    *out_width = std::max(0.0f, width);
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_field_draw(const libliui_ui_canvas *canvas,
                           const libliui_ui_text_field_desc *desc,
                           libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_TEXT_FIELD_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_TEXT_FIELD_STATE_FOCUSED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_TEXT_FIELD_STATE_HOVERED) != 0;
    float pad = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_FIELD_PAD_X, &pad);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float radius = rounded_radius(canvas->theme, rect.height);
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_FILL);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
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
    const bool has_icon = desc->icon_length != 0;
    const bool has_shortcut = desc->shortcut_length != 0;
    const libliui_ui_theme_color_token foreground =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : focused ? LIBLIUI_UI_THEME_COLOR_TEXT
                  : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    if (has_icon) {
        result = libliui_ui_canvas_draw_icon(
            canvas, desc->icon, desc->icon_length,
            libliui_rect{rect.x + pad,
                         rect.y + (rect.height - 16.0f) * 0.5f, 16.0f,
                         16.0f},
            foreground);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const float inner_x = rect.x + pad + (has_icon ? 24.0f : 0.0f);
    float key_width = 0.0f;
    if (!has_value && has_shortcut && !focused) {
        float shortcut_width = 0.0f;
        result = libliui_ui_canvas_measure_text(
            canvas, desc->shortcut, desc->shortcut_length,
            LIBLIUI_UI_TEXT_MICRO, LIBLIUI_UI_THEME_COLOR_FAINT,
            &shortcut_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        key_width = std::max(18.0f, std::ceil(shortcut_width) + 10.0f);
    }
    const float right = rect.x + rect.width -
                        (has_value
                             ? rect.height
                             : (key_width > 0.0f ? key_width + pad : pad));
    const float inner_width = std::max(0.0f, right - inner_x);
    const ShownText shown = shown_text(desc);
    if (!shown.text.empty() && inner_width > 0.0f) {
        const libliui_ui_theme_color_token text_color =
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
            : shown.is_placeholder ? LIBLIUI_UI_THEME_COLOR_FAINT
                                   : LIBLIUI_UI_THEME_COLOR_TEXT;
        libliui_text_style style{};
        result = libliui_ui_canvas_text_style(
            canvas->theme, LIBLIUI_UI_TEXT_LABEL, text_color, &style);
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
        const libliui_rect clip{inner_x - 2.0f, rect.y,
                                inner_width + 4.0f, rect.height};
        result = libliui_core_canvas_push_clip(canvas->core, clip);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const float baseline =
            std::round(rect.y + (rect.height - metrics.line_height) * 0.5f +
                       metrics.ascent);
        result = libliui_ui_canvas_draw_text(
            canvas, inner_x, baseline, shown.text.data(),
            static_cast<std::uint32_t>(shown.text.size()),
            LIBLIUI_UI_TEXT_LABEL, text_color);
        const libliui_result pop_result =
            libliui_core_canvas_pop_clip(canvas->core);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (pop_result != LIBLIUI_RESULT_OK) {
            return pop_result;
        }
    }
    if (key_width > 0.0f) {
        libliui_text_style style{};
        result = libliui_ui_canvas_text_style(
            canvas->theme, LIBLIUI_UI_TEXT_MICRO,
            LIBLIUI_UI_THEME_COLOR_FAINT, &style);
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
        float shortcut_width = 0.0f;
        result = libliui_ui_canvas_measure_text(
            canvas, desc->shortcut, desc->shortcut_length, LIBLIUI_UI_TEXT_MICRO,
            LIBLIUI_UI_THEME_COLOR_FAINT, &shortcut_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const float cap_x = rect.x + rect.width - 8.0f - key_width;
        const float cap_y = rect.y + (rect.height - 18.0f) * 0.5f;
        const float baseline =
            std::round(cap_y + (18.0f - metrics.line_height) * 0.5f +
                       metrics.ascent);
        result = libliui_ui_canvas_draw_text(
            canvas, cap_x + (key_width - shortcut_width) * 0.5f, baseline,
            desc->shortcut, desc->shortcut_length, LIBLIUI_UI_TEXT_MICRO,
            LIBLIUI_UI_THEME_COLOR_FAINT);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
