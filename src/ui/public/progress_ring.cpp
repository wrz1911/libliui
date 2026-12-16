#include "libliui/ui/progress_ring.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace {

constexpr float default_size = 64.0f;
constexpr float default_thickness = 4.0f;
constexpr float tau = 2.0f * std::numbers::pi_v<float>;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_progress_ring_desc *desc) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_PROGRESS_RING_STATE_DISABLED;
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           std::isfinite(desc->value) &&
           std::isfinite(desc->size) && desc->size >= 0.0f &&
           std::isfinite(desc->thickness) && desc->thickness >= 0.0f &&
           (desc->state & ~known) == 0;
}

float ring_size(const libliui_ui_progress_ring_desc *desc) noexcept {
    return desc->size > 0.0f ? desc->size : default_size;
}

float ring_thickness(const libliui_ui_progress_ring_desc *desc) noexcept {
    return desc->thickness > 0.0f ? desc->thickness : default_thickness;
}

} // namespace

extern "C" libliui_result
libliui_ui_progress_ring_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_progress_ring_desc *desc, float *out_width,
    float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float size = ring_size(desc);
    const float thickness = ring_thickness(desc);
    if (thickness > size * 0.5f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = size;
    *out_height = size;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_progress_ring_draw(const libliui_ui_canvas *canvas,
                              const libliui_ui_progress_ring_desc *desc,
                              libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float size = std::min(rect.width, rect.height);
    const float thickness = ring_thickness(desc);
    if (thickness > size * 0.5f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_rect ring{
        rect.x + (rect.width - size) * 0.5f,
        rect.y + (rect.height - size) * 0.5f, size, size};
    libliui_result result = libliui_ui_canvas_draw_arc(
        canvas, ring, thickness, 0.0f, tau,
        LIBLIUI_UI_THEME_COLOR_LINE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float value = std::clamp(desc->value, 0.0f, 1.0f);
    if (value <= 0.0f) {
        return LIBLIUI_RESULT_OK;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_PROGRESS_RING_STATE_DISABLED) != 0;
    return libliui_ui_canvas_draw_arc(
        canvas, ring, thickness, 0.0f, tau * value,
        disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                 : LIBLIUI_UI_THEME_COLOR_ACCENT);
}
