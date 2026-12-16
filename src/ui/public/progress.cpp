#include "libliui/ui/progress.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_width = 240.0f;
constexpr float default_height = 8.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_progress_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           (desc->state &
            ~LIBLIUI_UI_PROGRESS_STATE_DISABLED) == 0 &&
           std::isfinite(desc->value) && std::isfinite(desc->width) &&
           std::isfinite(desc->height) && desc->width >= 0.0f &&
           desc->height >= 0.0f;
}

} // namespace

extern "C" libliui_result
libliui_ui_progress_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_progress_desc *desc,
                            float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = desc->width > 0.0f ? desc->width : default_width;
    *out_height = desc->height > 0.0f ? desc->height : default_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_progress_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_progress_desc *desc,
                         libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_PROGRESS_STATE_DISABLED) != 0;
    const float radius = std::min(rect.width, rect.height) * 0.5f;
    libliui_result result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_LINE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float value =
        std::clamp(std::isfinite(desc->value) ? desc->value : 0.0f, 0.0f,
                   1.0f);
    const float width = rect.width * value;
    if (width > 0.0f) {
        result = libliui_ui_canvas_fill(
            canvas, libliui_rect{rect.x, rect.y, width, rect.height},
            radius,
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                     : LIBLIUI_UI_THEME_COLOR_ACCENT);
    }
    return result;
}
