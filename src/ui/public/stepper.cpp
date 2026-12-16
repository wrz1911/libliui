#include "libliui/ui/stepper.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "libliui/ui/label.h"

namespace {

constexpr float circle_size = 24.0f;
constexpr float item_gap = 16.0f;
constexpr float label_gap = 6.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_stepper_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->step_count == 0 || desc->labels == nullptr ||
        desc->label_lengths == nullptr || desc->current >= desc->step_count) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->step_count; ++i) {
        const char *label = desc->labels[i];
        const std::uint32_t length = desc->label_lengths[i];
        if ((label == nullptr && length != 0) ||
            (label != nullptr && length == 0)) {
            return false;
        }
    }
    return true;
}

libliui_result measure_label(const libliui_ui_canvas *canvas,
                             const char *text, std::uint32_t length,
                             float *out_width, float *out_height) {
    if (length == 0) {
        *out_width = 0.0f;
        *out_height = 0.0f;
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = text;
    label.text_length = length;
    label.role = LIBLIUI_UI_TEXT_CAPTION;
    label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    label.align = LIBLIUI_UI_LABEL_ALIGN_CENTER;
    return libliui_ui_label_measure(canvas, &label, out_width, out_height);
}

libliui_result text_metrics(const libliui_ui_canvas *canvas,
                            std::uint32_t role, libliui_core_text_metrics *out) {
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, static_cast<libliui_ui_text_role>(role),
        LIBLIUI_UI_THEME_COLOR_TEXT, &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    out->struct_size = sizeof(*out);
    return libliui_core_canvas_text_metrics(canvas->core, &style, out);
}

} // namespace

extern "C" libliui_result
libliui_ui_stepper_measure(const libliui_ui_canvas *canvas,
                           const libliui_ui_stepper_desc *desc,
                           float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float total_width = 0.0f;
    float max_label_height = 0.0f;
    for (std::uint32_t i = 0; i < desc->step_count; ++i) {
        float label_width = 0.0f;
        float label_height = 0.0f;
        const libliui_result result = measure_label(
            canvas, desc->labels[i], desc->label_lengths[i], &label_width,
            &label_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        total_width += std::max(circle_size, label_width);
        if (i + 1 < desc->step_count) {
            total_width += item_gap;
        }
        max_label_height = std::max(max_label_height, label_height);
    }
    *out_width = total_width;
    *out_height = circle_size +
                  (max_label_height > 0.0f ? label_gap + max_label_height
                                           : 0.0f);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_stepper_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_stepper_desc *desc,
                        libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::vector<float> widths(desc->step_count, circle_size);
    float max_label_height = 0.0f;
    for (std::uint32_t i = 0; i < desc->step_count; ++i) {
        float label_width = 0.0f;
        float label_height = 0.0f;
        libliui_result result = measure_label(
            canvas, desc->labels[i], desc->label_lengths[i], &label_width,
            &label_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        widths[i] = std::max(circle_size, label_width);
        max_label_height = std::max(max_label_height, label_height);
    }
    libliui_core_text_metrics number_metrics{};
    libliui_result result =
        text_metrics(canvas, LIBLIUI_UI_TEXT_LABEL, &number_metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float x = rect.x;
    float previous_center = 0.0f;
    for (std::uint32_t i = 0; i < desc->step_count; ++i) {
        const float item_width = widths[i];
        const float center = x + item_width * 0.5f;
        if (i > 0) {
            const float line_x = previous_center + circle_size * 0.5f;
            const float line_width =
                std::max(0.0f, center - circle_size * 0.5f - line_x);
            if (line_width > 0.0f) {
                result = libliui_ui_canvas_fill(
                    canvas,
                    libliui_rect{line_x, rect.y + circle_size * 0.5f - 0.5f,
                                 line_width, 1.0f},
                    0.5f,
                    i <= desc->current ? LIBLIUI_UI_THEME_COLOR_ACCENT
                                       : LIBLIUI_UI_THEME_COLOR_LINE);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
            }
        }
        const bool completed = i < desc->current;
        const bool current = i == desc->current;
        const libliui_rect circle{center - circle_size * 0.5f, rect.y,
                                  circle_size, circle_size};
        result = libliui_ui_canvas_fill(
            canvas, circle, circle_size * 0.5f,
            (completed || current) ? LIBLIUI_UI_THEME_COLOR_ACCENT
                                   : LIBLIUI_UI_THEME_COLOR_FILL);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (completed) {
            const std::string_view icon = "check";
            result = libliui_ui_canvas_draw_icon(
                canvas, icon.data(),
                static_cast<std::uint32_t>(icon.size()),
                libliui_rect{center - 7.0f, rect.y + 5.0f, 14.0f, 14.0f},
                LIBLIUI_UI_THEME_COLOR_ON_ACCENT);
        } else {
            const std::string number = std::to_string(i + 1);
            result = libliui_ui_canvas_draw_text(
                canvas,
                center - [&] {
                    float width = 0.0f;
                    (void)libliui_ui_canvas_measure_text(
                        canvas, number.data(),
                        static_cast<std::uint32_t>(number.size()),
                        LIBLIUI_UI_TEXT_LABEL,
                        current ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                                : LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
                        &width);
                    return width * 0.5f;
                }(),
                rect.y + (circle_size - number_metrics.line_height) * 0.5f +
                    (number_metrics.line_height - number_metrics.ascent -
                     number_metrics.descent) *
                        0.5f +
                    number_metrics.ascent,
                number.data(),
                static_cast<std::uint32_t>(number.size()),
                LIBLIUI_UI_TEXT_LABEL,
                current ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                        : LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
        }
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (max_label_height > 0.0f) {
            libliui_ui_label_desc label{};
            label.struct_size = sizeof(label);
            label.text = desc->labels[i];
            label.text_length = desc->label_lengths[i];
            label.role = LIBLIUI_UI_TEXT_CAPTION;
            label.color = current ? LIBLIUI_UI_THEME_COLOR_TEXT
                                  : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
            label.align = LIBLIUI_UI_LABEL_ALIGN_CENTER;
            result = libliui_ui_label_draw(
                canvas, &label,
                libliui_rect{x, rect.y + circle_size + label_gap,
                             item_width, max_label_height});
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        previous_center = center;
        x += item_width + item_gap;
    }
    return LIBLIUI_RESULT_OK;
}
