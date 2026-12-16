#include "libliui/ui/breadcrumb.h"

#include <cmath>
#include <cstdint>

namespace {

constexpr float item_gap = 6.0f;
constexpr const char *default_separator = "›";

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
    return (text != nullptr && length != 0) ||
           (text == nullptr && length == 0);
}

bool valid_desc(const libliui_ui_breadcrumb_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->item_count == 0 || desc->labels == nullptr ||
        desc->label_lengths == nullptr ||
        !valid_text(desc->separator, desc->separator_length)) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if (!valid_text(desc->labels[i], desc->label_lengths[i]) ||
            desc->label_lengths[i] == 0) {
            return false;
        }
    }
    return desc->hovered >= -1 &&
           (desc->hovered < 0 ||
            static_cast<std::uint32_t>(desc->hovered) < desc->item_count);
}

libliui_result text_metrics(const libliui_ui_canvas *canvas,
                            libliui_core_text_metrics *out_metrics) {
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    out_metrics->struct_size = sizeof(*out_metrics);
    return libliui_core_canvas_text_metrics(canvas->core, &style,
                                            out_metrics);
}

const char *separator_text(const libliui_ui_breadcrumb_desc *desc,
                           std::uint32_t *length) noexcept {
    if (desc->separator == nullptr || desc->separator_length == 0) {
        *length = 3;
        return default_separator;
    }
    *length = desc->separator_length;
    return desc->separator;
}

} // namespace

extern "C" libliui_result
libliui_ui_breadcrumb_measure(const libliui_ui_canvas *canvas,
                              const libliui_ui_breadcrumb_desc *desc,
                              float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_text_metrics metrics{};
    libliui_result result = text_metrics(canvas, &metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float width = 0.0f;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        float label_width = 0.0f;
        result = libliui_ui_canvas_measure_text(
            canvas, desc->labels[i], desc->label_lengths[i],
            LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &label_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        width += label_width;
        if (i + 1 < desc->item_count) {
            std::uint32_t separator_length = 0;
            const char *separator =
                separator_text(desc, &separator_length);
            float separator_width = 0.0f;
            result = libliui_ui_canvas_measure_text(
                canvas, separator, separator_length,
                LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
                &separator_width);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            width += separator_width + item_gap * 2.0f;
        }
    }
    *out_width = width;
    *out_height = metrics.line_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_breadcrumb_draw(const libliui_ui_canvas *canvas,
                           const libliui_ui_breadcrumb_desc *desc,
                           libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_text_metrics metrics{};
    libliui_result result = text_metrics(canvas, &metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float baseline =
        rect.y + (rect.height - metrics.line_height) * 0.5f +
        (metrics.line_height - metrics.ascent - metrics.descent) * 0.5f +
        metrics.ascent;
    std::uint32_t separator_length = 0;
    const char *separator = separator_text(desc, &separator_length);
    float separator_width = 0.0f;
    result = libliui_ui_canvas_measure_text(
        canvas, separator, separator_length, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &separator_width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float x = rect.x;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        const libliui_ui_theme_color_token color =
            i + 1 == desc->item_count
                ? LIBLIUI_UI_THEME_COLOR_ACCENT
                : static_cast<int>(i) == desc->hovered
                      ? LIBLIUI_UI_THEME_COLOR_TEXT
                      : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        result = libliui_ui_canvas_draw_text(
            canvas, x, baseline, desc->labels[i], desc->label_lengths[i],
            LIBLIUI_UI_TEXT_LABEL, color);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        float label_width = 0.0f;
        result = libliui_ui_canvas_measure_text(
            canvas, desc->labels[i], desc->label_lengths[i],
            LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &label_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        x += label_width;
        if (i + 1 < desc->item_count) {
            x += item_gap;
            result = libliui_ui_canvas_draw_text(
                canvas, x, baseline, separator, separator_length,
                LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            x += separator_width + item_gap;
        }
    }
    return LIBLIUI_RESULT_OK;
}
