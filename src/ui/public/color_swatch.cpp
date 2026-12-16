#include "libliui/ui/color_swatch.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "libliui/core/canvas.h"

namespace {

constexpr float default_size = 32.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_color_swatch_desc *desc) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_COLOR_SWATCH_STATE_HOVERED |
        LIBLIUI_UI_COLOR_SWATCH_STATE_FOCUSED |
        LIBLIUI_UI_COLOR_SWATCH_STATE_DISABLED;
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           std::isfinite(desc->color.r) &&
           std::isfinite(desc->color.g) &&
           std::isfinite(desc->color.b) &&
           std::isfinite(desc->color.a) &&
           (desc->state & ~known) == 0 &&
           std::isfinite(desc->size) && desc->size >= 0.0f;
}

float swatch_size(const libliui_ui_color_swatch_desc *desc) noexcept {
    return desc->size > 0.0f ? desc->size : default_size;
}

} // namespace

extern "C" libliui_result
libliui_ui_color_swatch_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_color_swatch_desc *desc,
                                float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = swatch_size(desc);
    *out_height = swatch_size(desc);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_color_swatch_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_color_swatch_desc *desc,
                             libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool hovered =
        (desc->state & LIBLIUI_UI_COLOR_SWATCH_STATE_HOVERED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_COLOR_SWATCH_STATE_FOCUSED) != 0;
    const bool disabled =
        (desc->state & LIBLIUI_UI_COLOR_SWATCH_STATE_DISABLED) != 0;
    const float radius =
        std::min(rect.width, rect.height) * 0.25f;
    libliui_color fill{
        std::clamp(desc->color.r, 0.0f, 1.0f),
        std::clamp(desc->color.g, 0.0f, 1.0f),
        std::clamp(desc->color.b, 0.0f, 1.0f),
        std::clamp(desc->color.a, 0.0f, 1.0f)};
    if (disabled) {
        fill.a *= 0.45f;
    }
    libliui_result result = libliui_core_canvas_fill_rect(
        canvas->core, rect, fill, radius);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_ui_theme_color_token border =
        disabled ? LIBLIUI_UI_THEME_COLOR_LINE
        : desc->selected ? LIBLIUI_UI_THEME_COLOR_ACCENT
        : hovered ? LIBLIUI_UI_THEME_COLOR_TEXT_DIM
                  : LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE;
    result = libliui_ui_canvas_stroke(
        canvas, rect, radius,
        desc->selected ? 2.0f : 1.0f, border);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (focused && !disabled) {
        result = libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return result;
}
