#include "libliui/ui/icon.h"

#include <cmath>
#include <cstdint>

namespace {

constexpr float default_size = 20.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_icon_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->name != nullptr && desc->name_length != 0 &&
           desc->color <= LIBLIUI_UI_THEME_COLOR_WATER &&
           std::isfinite(desc->size) && desc->size >= 0.0f;
}

} // namespace

extern "C" libliui_result
libliui_ui_icon_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_icon_desc *desc,
                        float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float size = desc->size > 0.0f ? desc->size : default_size;
    *out_width = size;
    *out_height = size;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_icon_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_icon_desc *desc,
                     libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_ui_canvas_draw_icon(
        canvas, desc->name, desc->name_length, rect,
        static_cast<libliui_ui_theme_color_token>(desc->color));
}
