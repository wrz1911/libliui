#include "libliui/ui/card.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "libliui/ui/label.h"

namespace {

constexpr float padding = 16.0f;
constexpr float icon_size = 20.0f;
constexpr float icon_gap = 10.0f;
constexpr float gap = 4.0f;
constexpr float default_width = 320.0f;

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

bool valid_desc(const libliui_ui_card_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           (desc->title_length != 0 || desc->message_length != 0 ||
            desc->footer_length != 0) &&
           valid_text(desc->title, desc->title_length) &&
           valid_text(desc->message, desc->message_length) &&
           valid_text(desc->footer, desc->footer_length) &&
           valid_text(desc->icon, desc->icon_length) &&
           std::isfinite(desc->width) && desc->width >= 0.0f;
}

libliui_result measure_label(const libliui_ui_canvas *canvas,
                             const char *text, std::uint32_t length,
                             std::uint32_t role, std::uint32_t color,
                             float *out_height) {
    if (length == 0) {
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
    float width = 0.0f;
    return libliui_ui_label_measure(canvas, &label, &width, out_height);
}

} // namespace

extern "C" libliui_result
libliui_ui_card_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_card_desc *desc, float *out_width,
                        float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float title_height = 0.0f;
    libliui_result result =
        measure_label(canvas, desc->title, desc->title_length,
                      LIBLIUI_UI_TEXT_HEADING, LIBLIUI_UI_THEME_COLOR_TEXT,
                      &title_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float message_height = 0.0f;
    result = measure_label(canvas, desc->message, desc->message_length,
                           LIBLIUI_UI_TEXT_BODY,
                           LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &message_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float footer_height = 0.0f;
    result = measure_label(canvas, desc->footer, desc->footer_length,
                           LIBLIUI_UI_TEXT_CAPTION,
                           LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &footer_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float height = padding * 2.0f + title_height + message_height +
                   footer_height;
    if (title_height > 0.0f && message_height > 0.0f) {
        height += gap;
    }
    if ((title_height > 0.0f || message_height > 0.0f) &&
        footer_height > 0.0f) {
        height += gap;
    }
    *out_width = desc->width > 0.0f ? desc->width : default_width;
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_card_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_card_desc *desc, libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float radius = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_RADIUS, &radius);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    radius = std::min(rect.height * 0.5f, std::max(0.0f, radius) + 2.0f);
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, radius, 1.0f,
        LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float title_height = 0.0f;
    result = measure_label(canvas, desc->title, desc->title_length,
                           LIBLIUI_UI_TEXT_HEADING,
                           LIBLIUI_UI_THEME_COLOR_TEXT, &title_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float message_height = 0.0f;
    result = measure_label(canvas, desc->message, desc->message_length,
                           LIBLIUI_UI_TEXT_BODY,
                           LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &message_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float footer_height = 0.0f;
    result = measure_label(canvas, desc->footer, desc->footer_length,
                           LIBLIUI_UI_TEXT_CAPTION,
                           LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &footer_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float content_x =
        rect.x + padding + (desc->icon_length != 0 ? icon_size + icon_gap
                                                   : 0.0f);
    const float content_width =
        std::max(0.0f, rect.x + rect.width - padding - content_x);
    if (desc->icon_length != 0) {
        result = libliui_ui_canvas_draw_icon(
            canvas, desc->icon, desc->icon_length,
            libliui_rect{rect.x + padding, rect.y + padding, icon_size,
                         icon_size},
            LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    float y = rect.y + padding;
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    if (desc->title_length != 0) {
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
        y += title_height;
        if (desc->message_length != 0 || desc->footer_length != 0) {
            y += gap;
        }
    }
    if (desc->message_length != 0) {
        label.text = desc->message;
        label.text_length = desc->message_length;
        label.role = LIBLIUI_UI_TEXT_BODY;
        label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{content_x, y, content_width, message_height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        y += message_height;
        if (desc->footer_length != 0) {
            y += gap;
        }
    }
    if (desc->footer_length != 0) {
        label.text = desc->footer;
        label.text_length = desc->footer_length;
        label.role = LIBLIUI_UI_TEXT_CAPTION;
        label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{content_x, y, content_width, footer_height});
    }
    return result;
}
