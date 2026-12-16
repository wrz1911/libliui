#include "libliui/ui/skeleton.h"

#include <cmath>
#include <cstdint>

namespace {

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_color(std::uint32_t color) noexcept {
    return color <= LIBLIUI_UI_THEME_COLOR_WATER;
}

} // namespace

extern "C" libliui_result
libliui_ui_skeleton_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_skeleton_desc *desc,
                         libliui_rect rect) {
    if (!valid_canvas(canvas) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) || desc->radius < 0.0f ||
        !std::isfinite(desc->radius) || !valid_color(desc->color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_ui_canvas_fill(
        canvas, rect, desc->radius,
        static_cast<libliui_ui_theme_color_token>(desc->color));
}
