#include "libliui/ui/color_palette.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "libliui/core/canvas.h"

namespace {

constexpr float default_swatch = 24.0f;
constexpr float gap = 6.0f;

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
           std::isfinite(color.b) && std::isfinite(color.a);
}

bool valid_index(std::int32_t index, std::uint32_t count) noexcept {
    return index >= -1 &&
           (index < 0 || static_cast<std::uint32_t>(index) < count);
}

bool valid_desc(const libliui_ui_color_palette_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->colors == nullptr || desc->color_count == 0 ||
        desc->columns == 0 || desc->columns > desc->color_count ||
        !valid_index(desc->selected, desc->color_count) ||
        !valid_index(desc->hovered, desc->color_count) ||
        !valid_index(desc->focused, desc->color_count) ||
        !std::isfinite(desc->swatch_size) || desc->swatch_size < 0.0f) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->color_count; ++i) {
        if (!valid_color(desc->colors[i])) {
            return false;
        }
    }
    return true;
}

float swatch_size(const libliui_ui_color_palette_desc *desc) noexcept {
    return desc->swatch_size > 0.0f ? desc->swatch_size : default_swatch;
}

} // namespace

extern "C" libliui_result
libliui_ui_color_palette_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_color_palette_desc *desc, float *out_width,
    float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float size = swatch_size(desc);
    const std::uint32_t rows =
        (desc->color_count + desc->columns - 1) / desc->columns;
    *out_width =
        static_cast<float>(desc->columns) * size +
        static_cast<float>(desc->columns - 1) * gap;
    *out_height = static_cast<float>(rows) * size +
                  static_cast<float>(rows - 1) * gap;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_color_palette_draw(const libliui_ui_canvas *canvas,
                              const libliui_ui_color_palette_desc *desc,
                              libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float size = swatch_size(desc);
    for (std::uint32_t i = 0; i < desc->color_count; ++i) {
        const std::uint32_t column = i % desc->columns;
        const std::uint32_t row = i / desc->columns;
        const libliui_rect cell{
            rect.x + static_cast<float>(column) * (size + gap),
            rect.y + static_cast<float>(row) * (size + gap), size, size};
        const libliui_color source = desc->colors[i];
        libliui_color color{
            std::clamp(source.r, 0.0f, 1.0f),
            std::clamp(source.g, 0.0f, 1.0f),
            std::clamp(source.b, 0.0f, 1.0f),
            std::clamp(source.a, 0.0f, 1.0f)};
        const float radius = std::min(cell.width, cell.height) * 0.25f;
        libliui_result result = libliui_core_canvas_fill_rect(
            canvas->core, cell, color, radius);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const bool selected = static_cast<int>(i) == desc->selected;
        const bool hovered = static_cast<int>(i) == desc->hovered;
        result = libliui_ui_canvas_stroke(
            canvas, cell, radius, selected ? 2.0f : 1.0f,
            selected ? LIBLIUI_UI_THEME_COLOR_ACCENT
            : hovered ? LIBLIUI_UI_THEME_COLOR_TEXT_DIM
                      : LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (static_cast<int>(i) == desc->focused) {
            result = libliui_ui_canvas_draw_focus_ring(canvas, cell);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
    }
    return LIBLIUI_RESULT_OK;
}
