#include "libliui/ui/menu_bar.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float bar_height = 40.0f;
constexpr float bar_padding = 8.0f;
constexpr float item_padding = 12.0f;
constexpr float item_height = 32.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_flags(std::uint32_t flags) noexcept {
    return (flags & ~LIBLIUI_UI_MENU_BAR_ITEM_DISABLED) == 0;
}

bool valid_index(std::int32_t index, std::uint32_t count) noexcept {
    return index >= -1 &&
           (index < 0 || static_cast<std::uint32_t>(index) < count);
}

bool valid_desc(const libliui_ui_menu_bar_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->item_count == 0 || desc->labels == nullptr ||
        desc->label_lengths == nullptr || desc->flags == nullptr ||
        !valid_index(desc->selected, desc->item_count) ||
        !valid_index(desc->hovered, desc->item_count) ||
        !valid_index(desc->focused, desc->item_count)) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if (desc->labels[i] == nullptr || desc->label_lengths[i] == 0 ||
            !valid_flags(desc->flags[i])) {
            return false;
        }
    }
    return true;
}

libliui_result label_width(const libliui_ui_canvas *canvas,
                           const char *label, std::uint32_t length,
                           float *out_width) {
    return libliui_ui_canvas_measure_text(
        canvas, label, length, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT, out_width);
}

libliui_result text_metrics(const libliui_ui_canvas *canvas,
                            libliui_core_text_metrics *out_metrics) {
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT,
        &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    out_metrics->struct_size = sizeof(*out_metrics);
    return libliui_core_canvas_text_metrics(canvas->core, &style,
                                            out_metrics);
}

} // namespace

extern "C" libliui_result
libliui_ui_menu_bar_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_menu_bar_desc *desc,
                            float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float width = bar_padding * 2.0f;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        float label = 0.0f;
        const libliui_result result =
            label_width(canvas, desc->labels[i], desc->label_lengths[i],
                        &label);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        width += label + item_padding * 2.0f;
    }
    *out_width = width;
    *out_height = bar_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_menu_bar_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_menu_bar_desc *desc,
                         libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_result result = libliui_ui_canvas_fill(
        canvas, rect, 8.0f, LIBLIUI_UI_THEME_COLOR_SURFACE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, 8.0f, 1.0f,
        LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics metrics{};
    result = text_metrics(canvas, &metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_core_canvas_push_clip(canvas->core, rect);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    auto finish = [&](libliui_result value) {
        const libliui_result popped =
            libliui_core_canvas_pop_clip(canvas->core);
        return value != LIBLIUI_RESULT_OK ? value : popped;
    };
    float x = rect.x + bar_padding;
    const float item_y = rect.y + (rect.height - item_height) * 0.5f;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        float label = 0.0f;
        result = label_width(canvas, desc->labels[i],
                             desc->label_lengths[i], &label);
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        const float item_width = label + item_padding * 2.0f;
        const libliui_rect item{x, item_y, item_width, item_height};
        const bool disabled =
            (desc->flags[i] & LIBLIUI_UI_MENU_BAR_ITEM_DISABLED) != 0;
        const bool selected = static_cast<int>(i) == desc->selected;
        const bool hovered = static_cast<int>(i) == desc->hovered;
        const bool focused = static_cast<int>(i) == desc->focused;
        if (selected && !disabled) {
            result = libliui_ui_canvas_fill(
                canvas, item, 6.0f, LIBLIUI_UI_THEME_COLOR_ACCENT);
        } else if ((hovered || focused) && !disabled) {
            result = libliui_ui_canvas_fill(
                canvas, item, 6.0f, LIBLIUI_UI_THEME_COLOR_HOVER);
        }
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        const bool selected_visible = selected && !disabled;
        const libliui_ui_theme_color_token text_color =
            selected_visible ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
            : disabled       ? LIBLIUI_UI_THEME_COLOR_FAINT
                             : LIBLIUI_UI_THEME_COLOR_TEXT;
        const float baseline =
            item.y + (item.height - metrics.line_height) * 0.5f +
            (metrics.line_height - metrics.ascent - metrics.descent) *
                0.5f +
            metrics.ascent;
        result = libliui_ui_canvas_draw_text(
            canvas, x + item_padding, baseline, desc->labels[i],
            desc->label_lengths[i], LIBLIUI_UI_TEXT_LABEL, text_color);
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        if (focused && !disabled) {
            result = libliui_ui_canvas_draw_focus_ring(canvas, item);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        x += item_width;
    }
    return finish(LIBLIUI_RESULT_OK);
}
