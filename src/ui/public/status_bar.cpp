#include "libliui/ui/status_bar.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "libliui/ui/label.h"

namespace {

constexpr float bar_padding = 8.0f;
constexpr float gap = 12.0f;
constexpr float row_height = 28.0f;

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

bool valid_desc(const libliui_ui_status_bar_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           (desc->left_length != 0 || desc->right_length != 0) &&
           valid_text(desc->left, desc->left_length) &&
           valid_text(desc->right, desc->right_length);
}

} // namespace

extern "C" libliui_result
libliui_ui_status_bar_measure(const libliui_ui_canvas *canvas,
                              const libliui_ui_status_bar_desc *desc,
                              float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float left_width = 0.0f;
    float right_width = 0.0f;
    libliui_result result = LIBLIUI_RESULT_OK;
    if (desc->left_length != 0) {
        result = libliui_ui_canvas_measure_text(
            canvas, desc->left, desc->left_length,
            LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &left_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (desc->right_length != 0) {
        result = libliui_ui_canvas_measure_text(
            canvas, desc->right, desc->right_length,
            LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &right_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    *out_width = bar_padding * 2.0f + left_width + right_width +
                 (left_width > 0.0f && right_width > 0.0f ? gap : 0.0f);
    *out_height = row_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_status_bar_draw(const libliui_ui_canvas *canvas,
                           const libliui_ui_status_bar_desc *desc,
                           libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_result result = libliui_ui_canvas_fill(
        canvas, rect, 6.0f, LIBLIUI_UI_THEME_COLOR_SURFACE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, 6.0f, 1.0f,
        LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.role = LIBLIUI_UI_TEXT_CAPTION;
    label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    float text_height = 0.0f;
    if (desc->left_length != 0) {
        float width = 0.0f;
        label.text = desc->left;
        label.text_length = desc->left_length;
        result = libliui_ui_label_measure(canvas, &label, &width,
                                          &text_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{rect.x + bar_padding,
                         rect.y + (rect.height - text_height) * 0.5f,
                         std::max(0.0f,
                                  rect.width - bar_padding * 2.0f),
                         text_height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (desc->right_length != 0) {
        float width = 0.0f;
        label.text = desc->right;
        label.text_length = desc->right_length;
        label.align = LIBLIUI_UI_LABEL_ALIGN_RIGHT;
        result = libliui_ui_label_measure(canvas, &label, &width,
                                          &text_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{rect.x + bar_padding,
                         rect.y + (rect.height - text_height) * 0.5f,
                         std::max(0.0f,
                                  rect.width - bar_padding * 2.0f),
                         text_height});
    }
    return result;
}
