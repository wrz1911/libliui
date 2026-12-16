#include "libliui/ui/search_field.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "libliui/ui/label.h"

namespace {

constexpr float default_width = 240.0f;
constexpr float row_height = 40.0f;
constexpr float icon_size = 16.0f;
constexpr float left_padding = 12.0f;
constexpr float icon_gap = 8.0f;
constexpr float clear_gap = 12.0f;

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

bool valid_desc(const libliui_ui_search_field_desc *desc) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_SEARCH_FIELD_STATE_HOVERED |
        LIBLIUI_UI_SEARCH_FIELD_STATE_FOCUSED |
        LIBLIUI_UI_SEARCH_FIELD_STATE_DISABLED;
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           valid_text(desc->value, desc->value_length) &&
           valid_text(desc->placeholder, desc->placeholder_length) &&
           (desc->state & ~known) == 0 &&
           std::isfinite(desc->width) && desc->width >= 0.0f;
}

} // namespace

extern "C" libliui_result
libliui_ui_search_field_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_search_field_desc *desc,
                                float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = desc->width > 0.0f ? desc->width : default_width;
    *out_height = row_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_search_field_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_search_field_desc *desc,
                             libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_SEARCH_FIELD_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_SEARCH_FIELD_STATE_FOCUSED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_SEARCH_FIELD_STATE_HOVERED) != 0;
    float theme_radius = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_RADIUS, &theme_radius);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float radius =
        std::min(rect.height * 0.5f, std::max(0.0f, theme_radius) * 2.0f);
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
    const libliui_ui_theme_color_token icon_color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : focused ? LIBLIUI_UI_THEME_COLOR_TEXT
                  : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    const char *search_icon = "search";
    result = libliui_ui_canvas_draw_icon(
        canvas, search_icon, 6,
        libliui_rect{rect.x + left_padding,
                     rect.y + (rect.height - icon_size) * 0.5f, icon_size,
                     icon_size},
        icon_color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float clear_space =
        has_value ? clear_gap + icon_size + icon_gap : clear_gap;
    const float text_x = rect.x + left_padding + icon_size + icon_gap;
    const float text_width =
        std::max(0.0f, rect.x + rect.width - clear_space - text_x);
    const bool placeholder = !has_value && desc->placeholder_length != 0;
    const char *text = has_value ? desc->value
                      : placeholder ? desc->placeholder
                                    : nullptr;
    const std::uint32_t text_length =
        has_value ? desc->value_length
                  : placeholder ? desc->placeholder_length : 0;
    if (text_length != 0) {
        libliui_ui_label_desc label{};
        label.struct_size = sizeof(label);
        label.text = text;
        label.text_length = text_length;
        label.role = LIBLIUI_UI_TEXT_LABEL;
        label.color = disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                      : placeholder ? LIBLIUI_UI_THEME_COLOR_FAINT
                                    : LIBLIUI_UI_THEME_COLOR_TEXT;
        label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
        float text_height = 0.0f;
        float measured_width = 0.0f;
        result = libliui_ui_label_measure(canvas, &label,
                                          &measured_width, &text_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{text_x,
                         rect.y + (rect.height - text_height) * 0.5f,
                         text_width, text_height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (has_value) {
        const char *clear_icon = "x";
        result = libliui_ui_canvas_draw_icon(
            canvas, clear_icon, 1,
            libliui_rect{rect.x + rect.width - clear_gap - icon_size,
                         rect.y + (rect.height - icon_size) * 0.5f,
                         icon_size, icon_size},
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                     : LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
    }
    return result;
}
