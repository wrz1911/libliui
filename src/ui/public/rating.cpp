#include "libliui/ui/rating.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace {

constexpr float default_size = 24.0f;
constexpr float gap = 4.0f;
constexpr std::uint32_t max_steps = 10;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_rating_desc *desc) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_RATING_STATE_HOVERED |
        LIBLIUI_UI_RATING_STATE_FOCUSED |
        LIBLIUI_UI_RATING_STATE_DISABLED;
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->maximum >= 1 && desc->maximum <= max_steps &&
           std::isfinite(desc->size) && desc->size >= 0.0f &&
           (desc->state & ~known) == 0;
}

float star_size(const libliui_ui_rating_desc *desc) noexcept {
    return desc->size > 0.0f ? desc->size : default_size;
}

} // namespace

extern "C" libliui_result
libliui_ui_rating_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_rating_desc *desc,
                          float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float size = star_size(desc);
    *out_width = static_cast<float>(desc->maximum) * size +
                 static_cast<float>(desc->maximum - 1) * gap;
    *out_height = size;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_rating_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_rating_desc *desc,
                       libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_RATING_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_RATING_STATE_FOCUSED) != 0;
    const float size = std::min(star_size(desc),
                                std::min(rect.width, rect.height));
    const std::uint32_t value = std::min(desc->value, desc->maximum);
    float x = rect.x;
    libliui_result result = LIBLIUI_RESULT_OK;
    for (std::uint32_t i = 0; i < desc->maximum; ++i) {
        const std::string_view icon =
            i < value ? std::string_view("star-fill")
                      : std::string_view("star");
        const libliui_ui_theme_color_token color =
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
            : i < value ? LIBLIUI_UI_THEME_COLOR_ACCENT
                        : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        result = libliui_ui_canvas_draw_icon(
            canvas, icon.data(),
            static_cast<std::uint32_t>(icon.size()),
            libliui_rect{x, rect.y + (rect.height - size) * 0.5f, size,
                         size},
            color);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        x += size + gap;
    }
    if (focused && !disabled) {
        result = libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return result;
}
