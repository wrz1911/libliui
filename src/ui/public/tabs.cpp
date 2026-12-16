#include "libliui/ui/tabs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>
#include <vector>

namespace {

constexpr float default_height = 40.0f;
constexpr float tab_gap = 16.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_state(std::uint32_t state) noexcept {
    return (state & ~(LIBLIUI_UI_TABS_STATE_FOCUSED |
                      LIBLIUI_UI_TABS_STATE_DISABLED)) == 0;
}

bool valid_desc(const libliui_ui_tabs_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        !valid_state(desc->state) || !std::isfinite(desc->height) ||
        desc->height < 0.0f) {
        return false;
    }
    if (desc->tab_count != 0 && (desc->labels == nullptr ||
                                 desc->label_lengths == nullptr)) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->tab_count; ++i) {
        if ((desc->labels[i] == nullptr && desc->label_lengths[i] != 0) ||
            (desc->labels[i] != nullptr && desc->label_lengths[i] == 0)) {
            return false;
        }
    }
    if (desc->selected < -1 ||
        (desc->selected >= 0 &&
         static_cast<std::uint32_t>(desc->selected) >= desc->tab_count) ||
        desc->hovered < -1 ||
        (desc->hovered >= 0 &&
         static_cast<std::uint32_t>(desc->hovered) >= desc->tab_count)) {
        return false;
    }
    return true;
}

float tabs_height(const libliui_ui_tabs_desc *desc) noexcept {
    return desc->height > 0.0f ? desc->height : default_height;
}

} // namespace

extern "C" libliui_result
libliui_ui_tabs_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_tabs_desc *desc,
                        float *out_width,
                        float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        float width = 0.0f;
        for (std::uint32_t i = 0; i < desc->tab_count; ++i) {
            if (desc->label_lengths[i] == 0) {
                continue;
            }
            float label_width = 0.0f;
            const libliui_result result = libliui_ui_canvas_measure_text(
                canvas, desc->labels[i], desc->label_lengths[i],
                LIBLIUI_UI_TEXT_LEAD, LIBLIUI_UI_THEME_COLOR_TEXT,
                &label_width);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            width += label_width;
        }
        if (desc->tab_count > 1) {
            width += tab_gap * static_cast<float>(desc->tab_count - 1);
        }
        *out_width = std::max(0.0f, width);
        *out_height = tabs_height(desc);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_tabs_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_tabs_desc *desc,
                     libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_TABS_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_TABS_STATE_FOCUSED) != 0;
    try {
        std::vector<float> widths(desc->tab_count, 0.0f);
        for (std::uint32_t i = 0; i < desc->tab_count; ++i) {
            if (desc->label_lengths[i] == 0) {
                continue;
            }
            const libliui_result result = libliui_ui_canvas_measure_text(
                canvas, desc->labels[i], desc->label_lengths[i],
                LIBLIUI_UI_TEXT_LEAD, LIBLIUI_UI_THEME_COLOR_TEXT,
                &widths[i]);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        libliui_text_style style{};
        libliui_result result = libliui_ui_canvas_text_style(
            canvas->theme, LIBLIUI_UI_TEXT_LEAD, LIBLIUI_UI_THEME_COLOR_TEXT,
            &style);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        libliui_core_text_metrics metrics{};
        metrics.struct_size = sizeof(metrics);
        result = libliui_core_canvas_text_metrics(canvas->core, &style,
                                                  &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = libliui_core_canvas_push_clip(canvas->core, rect);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const float baseline =
            std::round(rect.y + (rect.height - metrics.line_height) * 0.5f +
                       metrics.ascent);
        float x = rect.x;
        float underline_x = rect.x;
        float underline_width = 0.0f;
        for (std::uint32_t i = 0; i < desc->tab_count; ++i) {
            const bool is_selected = static_cast<int>(i) == desc->selected;
            const bool is_hovered = static_cast<int>(i) == desc->hovered;
            if (is_selected) {
                underline_x = x;
                underline_width = widths[i];
            }
            if (desc->label_lengths[i] != 0) {
                const libliui_ui_theme_color_token color =
                    disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                    : (is_selected || is_hovered)
                        ? LIBLIUI_UI_THEME_COLOR_TEXT
                        : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
                result = libliui_ui_canvas_draw_text(
                    canvas, x, baseline, desc->labels[i],
                    desc->label_lengths[i], LIBLIUI_UI_TEXT_LEAD, color);
                if (result != LIBLIUI_RESULT_OK) {
                    (void)libliui_core_canvas_pop_clip(canvas->core);
                    return result;
                }
            }
            x += widths[i] + tab_gap;
        }
        if (desc->selected >= 0 && underline_width > 0.0f) {
            result = libliui_ui_canvas_fill(
                canvas,
                libliui_rect{underline_x, rect.y + rect.height - 2.0f,
                             underline_width, 2.0f},
                1.0f,
                disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                         : LIBLIUI_UI_THEME_COLOR_ACCENT);
        }
        const libliui_result pop_result =
            libliui_core_canvas_pop_clip(canvas->core);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (pop_result != LIBLIUI_RESULT_OK) {
            return pop_result;
        }
        if (focused && !disabled && desc->selected >= 0 &&
            underline_width > 0.0f) {
            return libliui_ui_canvas_draw_focus_ring(
                canvas, libliui_rect{underline_x, rect.y, underline_width,
                                     rect.height});
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
