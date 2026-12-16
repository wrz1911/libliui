#include "libliui/ui/number_input.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include "libliui/ui/button.h"
#include "libliui/ui/label.h"

namespace {

constexpr float button_width = 32.0f;
constexpr float default_width = 160.0f;
constexpr float min_width = 96.0f;
constexpr float row_height = 40.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_number_input_desc *desc) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_NUMBER_INPUT_STATE_HOVERED |
        LIBLIUI_UI_NUMBER_INPUT_STATE_FOCUSED |
        LIBLIUI_UI_NUMBER_INPUT_STATE_DISABLED;
    const auto valid_bound = [](std::int32_t value) {
        return value >= -1 && value <= 1;
    };
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           std::isfinite(desc->value) && std::isfinite(desc->minimum) &&
           std::isfinite(desc->maximum) &&
           desc->minimum <= desc->maximum &&
           desc->value >= desc->minimum &&
           desc->value <= desc->maximum &&
           std::isfinite(desc->step) && desc->step > 0.0 &&
           desc->decimals <= 9 &&
           (desc->suffix != nullptr || desc->suffix_length == 0) &&
           (desc->state & ~known) == 0 &&
           valid_bound(desc->hovered_button) &&
           valid_bound(desc->focused_button) &&
           std::isfinite(desc->width) && desc->width >= 0.0f;
}

float field_width(const libliui_ui_number_input_desc *desc) noexcept {
    const float width =
        desc->width > 0.0f ? desc->width : default_width;
    return std::max(min_width, width);
}

std::string formatted_value(const libliui_ui_number_input_desc *desc) {
    char buffer[96]{};
    const int length = std::snprintf(
        buffer, sizeof(buffer), "%.*f", static_cast<int>(desc->decimals),
        desc->value);
    std::string text;
    if (length > 0) {
        text.assign(buffer, static_cast<std::size_t>(
                                std::min(length,
                                         static_cast<int>(sizeof(buffer) - 1))));
    }
    if (desc->suffix_length != 0) {
        text.append(" ");
        text.append(desc->suffix, desc->suffix_length);
    }
    return text;
}

void draw_stepper_button(const libliui_ui_canvas *canvas,
                         libliui_rect rect, const char *label,
                         std::uint32_t label_length, bool disabled,
                         bool hovered, bool focused, libliui_result *result) {
    libliui_ui_button_desc button{};
    button.struct_size = sizeof(button);
    button.label = label;
    button.label_length = label_length;
    button.kind = LIBLIUI_UI_BUTTON_GHOST;
    button.height = rect.height;
    if (disabled) {
        button.state = LIBLIUI_UI_BUTTON_STATE_DISABLED;
    } else {
        if (hovered) {
            button.state |= LIBLIUI_UI_BUTTON_STATE_HOVERED;
        }
        if (focused) {
            button.state |= LIBLIUI_UI_BUTTON_STATE_FOCUSED;
        }
    }
    *result = libliui_ui_button_draw(canvas, &button, rect);
}

} // namespace

extern "C" libliui_result
libliui_ui_number_input_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_number_input_desc *desc, float *out_width,
    float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = field_width(desc);
    *out_height = row_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_number_input_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_number_input_desc *desc,
                             libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect) ||
        rect.width < button_width * 2.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_NUMBER_INPUT_STATE_DISABLED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_NUMBER_INPUT_STATE_HOVERED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_NUMBER_INPUT_STATE_FOCUSED) != 0;
    const bool at_min = desc->value <= desc->minimum;
    const bool at_max = desc->value >= desc->maximum;
    libliui_result result = LIBLIUI_RESULT_OK;
    draw_stepper_button(
        canvas,
        libliui_rect{rect.x, rect.y, button_width, rect.height},
        "−", 3, disabled || at_min,
        desc->hovered_button == 0, desc->focused_button == 0, &result);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    draw_stepper_button(
        canvas,
        libliui_rect{rect.x + rect.width - button_width, rect.y,
                     button_width, rect.height},
        "+", 1, disabled || at_max,
        desc->hovered_button == 1, desc->focused_button == 1, &result);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_rect field{rect.x + button_width, rect.y,
                             rect.width - button_width * 2.0f, rect.height};
    result = libliui_ui_canvas_fill(
        canvas, field, 6.0f,
        disabled ? LIBLIUI_UI_THEME_COLOR_FILL
        : hovered ? LIBLIUI_UI_THEME_COLOR_HOVER
                  : LIBLIUI_UI_THEME_COLOR_SURFACE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, field, 6.0f, 1.0f,
        disabled ? LIBLIUI_UI_THEME_COLOR_LINE
                 : LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const std::string text = formatted_value(desc);
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = text.data();
    label.text_length = static_cast<std::uint32_t>(text.size());
    label.role = LIBLIUI_UI_TEXT_BODY;
    label.color = disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                           : LIBLIUI_UI_THEME_COLOR_TEXT;
    label.align = LIBLIUI_UI_LABEL_ALIGN_CENTER;
    float text_width = 0.0f;
    float text_height = 0.0f;
    result = libliui_ui_label_measure(canvas, &label, &text_width,
                                      &text_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_label_draw(
        canvas, &label,
        libliui_rect{field.x + 8.0f,
                     field.y + (field.height - text_height) * 0.5f,
                     std::max(0.0f, field.width - 16.0f), text_height});
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (focused && !disabled) {
        result = libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    return LIBLIUI_RESULT_OK;
}
