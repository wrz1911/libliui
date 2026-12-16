#include "libliui/ui/app_bar.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "libliui/ui/label.h"

namespace {

constexpr float bar_height = 56.0f;
constexpr float bar_padding = 16.0f;
constexpr float icon_size = 24.0f;
constexpr float icon_gap = 12.0f;
constexpr float text_gap = 2.0f;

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

bool valid_desc(const libliui_ui_app_bar_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->title != nullptr && desc->title_length != 0 &&
           valid_text(desc->subtitle, desc->subtitle_length) &&
           valid_text(desc->leading_icon, desc->leading_icon_length) &&
           valid_text(desc->trailing_icon, desc->trailing_icon_length) &&
           std::isfinite(desc->height) && desc->height >= 0.0f;
}

libliui_result measure_label(const libliui_ui_canvas *canvas,
                             const char *text, std::uint32_t length,
                             std::uint32_t role, std::uint32_t color,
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
    label.role = role;
    label.color = color;
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    return libliui_ui_label_measure(canvas, &label, out_width, out_height);
}

} // namespace

extern "C" libliui_result
libliui_ui_app_bar_measure(const libliui_ui_canvas *canvas,
                           const libliui_ui_app_bar_desc *desc,
                           float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float title_width = 0.0f;
    float title_height = 0.0f;
    libliui_result result = measure_label(
        canvas, desc->title, desc->title_length, LIBLIUI_UI_TEXT_HEADING,
        LIBLIUI_UI_THEME_COLOR_TEXT, &title_width, &title_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float subtitle_width = 0.0f;
    float subtitle_height = 0.0f;
    result = measure_label(
        canvas, desc->subtitle, desc->subtitle_length,
        LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
        &subtitle_width, &subtitle_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float width = bar_padding * 2.0f;
    if (desc->leading_icon_length != 0) {
        width += icon_size + icon_gap;
    }
    width += std::max(title_width, subtitle_width);
    if (desc->trailing_icon_length != 0) {
        width += icon_gap + icon_size;
    }
    *out_width = width;
    *out_height = desc->height > 0.0f ? desc->height : bar_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_app_bar_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_app_bar_desc *desc,
                        libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_result result = libliui_ui_canvas_fill(
        canvas, rect, 0.0f, LIBLIUI_UI_THEME_COLOR_SURFACE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_draw_separator(
        canvas,
        libliui_rect{rect.x, rect.y + rect.height - 1.0f, rect.width, 1.0f});
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (desc->leading_icon_length != 0) {
        result = libliui_ui_canvas_draw_icon(
            canvas, desc->leading_icon, desc->leading_icon_length,
            libliui_rect{rect.x + bar_padding,
                         rect.y + (rect.height - icon_size) * 0.5f,
                         icon_size, icon_size},
            LIBLIUI_UI_THEME_COLOR_TEXT);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (desc->trailing_icon_length != 0) {
        result = libliui_ui_canvas_draw_icon(
            canvas, desc->trailing_icon, desc->trailing_icon_length,
            libliui_rect{rect.x + rect.width - bar_padding - icon_size,
                         rect.y + (rect.height - icon_size) * 0.5f,
                         icon_size, icon_size},
            LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    float title_width = 0.0f;
    float title_height = 0.0f;
    result = measure_label(canvas, desc->title, desc->title_length,
                           LIBLIUI_UI_TEXT_HEADING,
                           LIBLIUI_UI_THEME_COLOR_TEXT, &title_width,
                           &title_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float subtitle_width = 0.0f;
    float subtitle_height = 0.0f;
    result = measure_label(
        canvas, desc->subtitle, desc->subtitle_length,
        LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
        &subtitle_width, &subtitle_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float content_x =
        rect.x + bar_padding +
        (desc->leading_icon_length != 0 ? icon_size + icon_gap : 0.0f);
    const float content_right =
        rect.x + rect.width - bar_padding -
        (desc->trailing_icon_length != 0 ? icon_size + icon_gap : 0.0f);
    const float content_width =
        std::max(0.0f, content_right - content_x);
    const float total_height =
        title_height + (subtitle_height > 0.0f
                            ? text_gap + subtitle_height
                            : 0.0f);
    float y = rect.y + (rect.height - total_height) * 0.5f;
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    label.text = desc->title;
    label.text_length = desc->title_length;
    label.role = LIBLIUI_UI_TEXT_HEADING;
    label.color = LIBLIUI_UI_THEME_COLOR_TEXT;
    result = libliui_ui_label_draw(
        canvas, &label,
        libliui_rect{content_x, y, content_width, title_height});
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (subtitle_height > 0.0f) {
        label.text = desc->subtitle;
        label.text_length = desc->subtitle_length;
        label.role = LIBLIUI_UI_TEXT_CAPTION;
        label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{content_x, y + title_height + text_gap,
                         content_width, subtitle_height});
    }
    return result;
}
