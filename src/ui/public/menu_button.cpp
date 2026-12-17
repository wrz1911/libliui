#include "libliui/ui/menu_button.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace {

constexpr float chevron_size = 16.0f;
constexpr float chevron_gap = 6.0f;
constexpr float right_padding = 12.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_menu_button_desc *desc) noexcept {
    constexpr std::uint32_t known_state =
        LIBLIUI_UI_BUTTON_STATE_HOVERED |
        LIBLIUI_UI_BUTTON_STATE_PRESSED |
        LIBLIUI_UI_BUTTON_STATE_FOCUSED |
        LIBLIUI_UI_BUTTON_STATE_DISABLED;
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->label != nullptr && desc->label_length != 0 &&
           (desc->icon != nullptr || desc->icon_length == 0) &&
           desc->kind <= LIBLIUI_UI_BUTTON_DANGER &&
           (desc->state & ~known_state) == 0 &&
           std::isfinite(desc->height) && desc->height >= 0.0f;
}

libliui_ui_button_desc button_desc(
    const libliui_ui_menu_button_desc *desc) noexcept {
    libliui_ui_button_desc button{};
    button.struct_size = sizeof(button);
    button.label = desc->label;
    button.label_length = desc->label_length;
    button.icon = desc->icon;
    button.icon_length = desc->icon_length;
    button.kind = desc->kind;
    button.state = desc->state;
    button.height = desc->height;
    return button;
}

} // namespace

extern "C" libliui_result
libliui_ui_menu_button_measure(const libliui_ui_canvas *canvas,
                               const libliui_ui_menu_button_desc *desc,
                               float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_ui_button_desc button = button_desc(desc);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result =
        libliui_ui_button_measure(canvas, &button, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    *out_width = width + chevron_gap + chevron_size;
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_menu_button_draw(const libliui_ui_canvas *canvas,
                            const libliui_ui_menu_button_desc *desc,
                            libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_ui_button_desc button = button_desc(desc);
    libliui_result result = libliui_ui_button_draw(canvas, &button, rect);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_BUTTON_STATE_DISABLED) != 0;
    const libliui_ui_theme_color_token color =
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
        : (desc->kind == LIBLIUI_UI_BUTTON_PRIMARY ||
           desc->kind == LIBLIUI_UI_BUTTON_DANGER)
            ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
        : desc->kind == LIBLIUI_UI_BUTTON_TONAL
            ? LIBLIUI_UI_THEME_COLOR_ACCENT
            : LIBLIUI_UI_THEME_COLOR_TEXT;
    const std::string_view chevron = "chevron-down";
    return libliui_ui_canvas_draw_icon(
        canvas, chevron.data(),
        static_cast<std::uint32_t>(chevron.size()),
        libliui_rect{
            rect.x + rect.width - right_padding - chevron_size,
            rect.y + (rect.height - chevron_size) * 0.5f, chevron_size,
            chevron_size},
        color);
}
