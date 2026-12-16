#include "libliui/ui/image.h"

#include <cmath>
#include <cstdint>

namespace {

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_color(libliui_color color) noexcept {
    return std::isfinite(color.r) && std::isfinite(color.g) &&
           std::isfinite(color.b) && std::isfinite(color.a) &&
           color.r >= 0.0f && color.r <= 1.0f && color.g >= 0.0f &&
           color.g <= 1.0f && color.b >= 0.0f && color.b <= 1.0f &&
           color.a >= 0.0f && color.a <= 1.0f;
}

bool valid_desc(const libliui_ui_image_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->texture != nullptr && std::isfinite(desc->width) &&
           std::isfinite(desc->height) && std::isfinite(desc->radius) &&
           desc->radius >= 0.0f && valid_color(desc->tint);
}

libliui_color effective_tint(libliui_color tint) noexcept {
    if (tint.r == 0.0f && tint.g == 0.0f && tint.b == 0.0f &&
        tint.a == 0.0f) {
        return libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
    }
    return tint;
}

} // namespace

extern "C" libliui_result
libliui_ui_image_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_image_desc *desc,
                         float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::uint32_t texture_width = 0;
    std::uint32_t texture_height = 0;
    const libliui_result result = libliui_core_texture_get_size(
        desc->texture, &texture_width, &texture_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float width =
        desc->width > 0.0f ? desc->width : static_cast<float>(texture_width);
    const float height = desc->height > 0.0f
                             ? desc->height
                             : static_cast<float>(texture_height);
    if (width <= 0.0f || height <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    *out_width = width;
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_image_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_image_desc *desc,
                      libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_core_canvas_draw_texture(
        canvas->core, desc->texture, rect, effective_tint(desc->tint),
        desc->radius, 0.0f);
}
