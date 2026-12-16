#include "libliui/ui/text_area.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace {

constexpr float default_width = 240.0f;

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
    return (state & ~(LIBLIUI_UI_TEXT_AREA_STATE_HOVERED |
                      LIBLIUI_UI_TEXT_AREA_STATE_FOCUSED |
                      LIBLIUI_UI_TEXT_AREA_STATE_DISABLED)) == 0;
}

bool valid_desc(const libliui_ui_text_area_desc *desc) noexcept {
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

std::string_view displayed(const libliui_ui_text_area_desc *desc) noexcept {
    if (desc->value_length != 0) {
        return std::string_view(desc->value, desc->value_length);
    }
    if (desc->placeholder_length != 0) {
        return std::string_view(desc->placeholder, desc->placeholder_length);
    }
    return {};
}

std::uint32_t line_count(std::string_view text) noexcept {
    if (text.empty()) {
        return 1;
    }
    std::uint32_t count = 1;
    for (const char c : text) {
        if (c == '\n') {
            ++count;
        }
    }
    return count;
}

} // namespace

extern "C" libliui_result
libliui_ui_text_area_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_text_area_desc *desc,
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
    libliui_text_style style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT,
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
    const std::string_view text = displayed(desc);
    *out_width = desc->width > 0.0f ? desc->width : default_width;
    *out_height =
        pad * 2.0f + static_cast<float>(line_count(text)) * metrics.line_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_area_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_text_area_desc *desc,
                          libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_TEXT_AREA_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_TEXT_AREA_STATE_FOCUSED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_TEXT_AREA_STATE_HOVERED) != 0;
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
    libliui_text_style style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT,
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
    const libliui_rect inner{rect.x + pad, rect.y + pad,
                             std::max(0.0f, rect.width - 2.0f * pad),
                             std::max(0.0f, rect.height - 2.0f * pad)};
    result = libliui_core_canvas_push_clip(canvas->core, inner);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    auto finish = [&](libliui_result value) {
        const libliui_result popped =
            libliui_core_canvas_pop_clip(canvas->core);
        return value != LIBLIUI_RESULT_OK ? value : popped;
    };
    const std::string_view text = displayed(desc);
    const bool placeholder = desc->value_length == 0;
    const libliui_ui_theme_color_token color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : placeholder ? LIBLIUI_UI_THEME_COLOR_FAINT
                      : LIBLIUI_UI_THEME_COLOR_TEXT;
    std::size_t start = 0;
    std::uint32_t line = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::size_t length =
            end == std::string_view::npos ? text.size() - start : end - start;
        if (length != 0) {
            const float baseline =
                inner.y + static_cast<float>(line) * metrics.line_height +
                (metrics.line_height - metrics.ascent - metrics.descent) *
                    0.5f +
                metrics.ascent;
            result = libliui_ui_canvas_draw_text(
                canvas, inner.x, baseline, text.data() + start,
                static_cast<std::uint32_t>(length), LIBLIUI_UI_TEXT_BODY,
                color);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        ++line;
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    result = finish(LIBLIUI_RESULT_OK);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
