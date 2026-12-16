#include "libliui/ui/spinner.h"

#include <cmath>
#include <cstdint>
#include <numbers>

namespace {

constexpr float tau = 2.0f * std::numbers::pi_v<float>;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_color(std::uint32_t color) noexcept {
    return color <= LIBLIUI_UI_THEME_COLOR_WATER;
}

} // namespace

extern "C" libliui_result
libliui_ui_spinner_draw(const libliui_ui_canvas *canvas,
                        const libliui_ui_spinner_desc *desc,
                        libliui_rect rect) {
    if (!valid_canvas(canvas) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) || desc->thickness <= 0.0f ||
        !std::isfinite(desc->thickness) || !std::isfinite(desc->phase) ||
        !valid_color(desc->color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float phase = desc->phase - std::floor(desc->phase);
    return libliui_ui_canvas_draw_arc(
        canvas, rect, desc->thickness, phase * tau, tau * 0.25f,
        static_cast<libliui_ui_theme_color_token>(desc->color));
}
