#include "libliui/ui/icon_button.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_size = 36.0f;
constexpr float default_icon_size = 18.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_icon_button_desc *desc) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_ICON_BUTTON_STATE_HOVERED |
        LIBLIUI_UI_ICON_BUTTON_STATE_PRESSED |
        LIBLIUI_UI_ICON_BUTTON_STATE_FOCUSED |
        LIBLIUI_UI_ICON_BUTTON_STATE_DISABLED;
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->icon != nullptr && desc->icon_length != 0 &&
           (desc->state & ~known) == 0 &&
           std::isfinite(desc->size) && desc->size >= 0.0f &&
           std::isfinite(desc->icon_size) &&
           desc->icon_size >= 0.0f;
}

float button_size(const libliui_ui_icon_button_desc *desc) noexcept {
    return desc->size > 0.0f ? desc->size : default_size;
}

float icon_size(const libliui_ui_icon_button_desc *desc) noexcept {
    return desc->icon_size > 0.0f ? desc->icon_size : default_icon_size;
}

} // namespace

extern "C" libliui_result
libliui_ui_icon_button_measure(const libliui_ui_canvas *canvas,
                               const libliui_ui_icon_button_desc *desc,
                               float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = button_size(desc);
    *out_height = button_size(desc);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_icon_button_draw(const libliui_ui_canvas *canvas,
                            const libliui_ui_icon_button_desc *desc,
                            libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_ICON_BUTTON_STATE_DISABLED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_ICON_BUTTON_STATE_HOVERED) != 0;
    const bool pressed =
        (desc->state & LIBLIUI_UI_ICON_BUTTON_STATE_PRESSED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_ICON_BUTTON_STATE_FOCUSED) != 0;
    const float radius = std::min(rect.width, rect.height) * 0.5f;
    libliui_result result = LIBLIUI_RESULT_OK;
    if (!disabled) {
        if (pressed) {
            result = libliui_ui_canvas_fill(
                canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_PRESS);
        } else if (hovered || desc->active) {
            result = libliui_ui_canvas_fill(
                canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_HOVER);
        }
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const libliui_ui_theme_color_token color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : desc->active
            ? LIBLIUI_UI_THEME_COLOR_ACCENT
            : LIBLIUI_UI_THEME_COLOR_TEXT;
    const float icon = std::min(icon_size(desc),
                                std::min(rect.width, rect.height));
    result = libliui_ui_canvas_draw_icon(
        canvas, desc->icon, desc->icon_length,
        libliui_rect{rect.x + (rect.width - icon) * 0.5f,
                     rect.y + (rect.height - icon) * 0.5f, icon, icon},
        color);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (focused && !disabled) {
        result = libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return result;
}
