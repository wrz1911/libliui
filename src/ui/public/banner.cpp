#include "libliui/ui/banner.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "libliui/ui/label.h"

namespace {

constexpr float banner_width = 360.0f;
constexpr float pad = 16.0f;
constexpr float icon_size = 20.0f;
constexpr float icon_gap = 12.0f;
constexpr float line_gap = 4.0f;
constexpr float title_message_gap = 4.0f;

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

bool valid_desc(const libliui_ui_banner_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           (desc->title_length != 0 || desc->message_length != 0) &&
           valid_text(desc->title, desc->title_length) &&
           valid_text(desc->message, desc->message_length) &&
           valid_text(desc->icon, desc->icon_length) &&
           desc->tone <= LIBLIUI_UI_BANNER_TONE_DANGER;
}

libliui_result label_height(const libliui_ui_canvas *canvas,
                            const char *text, std::uint32_t length,
                            std::uint32_t role, std::uint32_t color,
                            float *out_height) {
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

libliui_ui_theme_color_token tone_color(std::uint32_t tone) noexcept {
    if (tone == LIBLIUI_UI_BANNER_TONE_ACCENT) {
        return LIBLIUI_UI_THEME_COLOR_ACCENT;
    }
    if (tone == LIBLIUI_UI_BANNER_TONE_DANGER) {
        return LIBLIUI_UI_THEME_COLOR_DANGER;
    }
    return LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
}

} // namespace

extern "C" libliui_result
libliui_ui_banner_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_banner_desc *desc,
                          float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float title_height = 0.0f;
    if (desc->title_length != 0) {
        libliui_result result = label_height(
            canvas, desc->title, desc->title_length, LIBLIUI_UI_TEXT_LABEL,
            LIBLIUI_UI_THEME_COLOR_TEXT, &title_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    float message_height = 0.0f;
    if (desc->message_length != 0) {
        libliui_result result = label_height(
            canvas, desc->message, desc->message_length,
            LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &message_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    *out_width = banner_width;
    *out_height =
        pad * 2.0f + title_height +
        (title_height > 0.0f && message_height > 0.0f
             ? title_message_gap
             : 0.0f) +
        message_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_banner_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_banner_desc *desc,
                       libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float title_height = 0.0f;
    if (desc->title_length != 0) {
        libliui_result result = label_height(
            canvas, desc->title, desc->title_length, LIBLIUI_UI_TEXT_LABEL,
            LIBLIUI_UI_THEME_COLOR_TEXT, &title_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    float message_height = 0.0f;
    if (desc->message_length != 0) {
        libliui_result result = label_height(
            canvas, desc->message, desc->message_length,
            LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &message_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    float theme_radius = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_RADIUS, &theme_radius);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float radius =
        std::min(rect.width * 0.5f, std::max(0.0f, theme_radius) + 2.0f);
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, radius, 1.0f, LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const char *icon = desc->icon_length != 0
                           ? desc->icon
                           : (desc->tone == LIBLIUI_UI_BANNER_TONE_DANGER
                                  ? "circle-alert"
                                  : "info");
    const std::uint32_t icon_length =
        desc->icon_length != 0
            ? desc->icon_length
            : static_cast<std::uint32_t>(std::string_view(icon).size());
    result = libliui_ui_canvas_draw_icon(
        canvas, icon, icon_length,
        libliui_rect{rect.x + pad, rect.y + pad, icon_size, icon_size},
        tone_color(desc->tone));
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float content_x = rect.x + pad + icon_size + icon_gap;
    const float content_width =
        std::max(0.0f, rect.width - (pad + icon_size + icon_gap) - pad);
    float y = rect.y + pad;
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    if (desc->title_length != 0) {
        label.text = desc->title;
        label.text_length = desc->title_length;
        label.role = LIBLIUI_UI_TEXT_LABEL;
        label.color = LIBLIUI_UI_THEME_COLOR_TEXT;
        label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{content_x, y, content_width, title_height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        y += title_height + line_gap;
    }
    if (desc->message_length != 0) {
        label.text = desc->message;
        label.text_length = desc->message_length;
        label.role = LIBLIUI_UI_TEXT_CAPTION;
        label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{content_x, y, content_width, message_height});
    }
    return result;
}
