#include "libliui/ui/list.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float list_padding = 8.0f;
constexpr float row_height = 48.0f;
constexpr float row_padding = 8.0f;
constexpr float icon_size = 20.0f;
constexpr float icon_gap = 10.0f;
constexpr float text_gap = 2.0f;
constexpr float min_width = 200.0f;
constexpr float max_width = 360.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return (text != nullptr && length != 0) ||
           (text == nullptr && length == 0);
}

bool valid_flags(std::uint32_t flags) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_LIST_ITEM_SELECTED | LIBLIUI_UI_LIST_ITEM_DISABLED;
    return (flags & ~known) == 0;
}

bool valid_desc(const libliui_ui_list_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->item_count == 0 || desc->labels == nullptr ||
        desc->label_lengths == nullptr || desc->details == nullptr ||
        desc->detail_lengths == nullptr || desc->icons == nullptr ||
        desc->icon_lengths == nullptr || desc->flags == nullptr) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if (!valid_text(desc->labels[i], desc->label_lengths[i]) ||
            desc->label_lengths[i] == 0 ||
            !valid_text(desc->details[i], desc->detail_lengths[i]) ||
            !valid_text(desc->icons[i], desc->icon_lengths[i]) ||
            !valid_flags(desc->flags[i])) {
            return false;
        }
    }
    return desc->hovered >= -1 && desc->focused >= -1 &&
           (desc->hovered < 0 ||
            static_cast<std::uint32_t>(desc->hovered) < desc->item_count) &&
           (desc->focused < 0 ||
            static_cast<std::uint32_t>(desc->focused) < desc->item_count);
}

bool has_icons(const libliui_ui_list_desc *desc) noexcept {
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if (desc->icon_lengths[i] != 0) {
            return true;
        }
    }
    return false;
}

libliui_result text_metrics(const libliui_ui_canvas *canvas,
                            std::uint32_t role, std::uint32_t color,
                            libliui_core_text_metrics *out_metrics) {
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, static_cast<libliui_ui_text_role>(role),
        static_cast<libliui_ui_theme_color_token>(color), &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    out_metrics->struct_size = sizeof(*out_metrics);
    return libliui_core_canvas_text_metrics(canvas->core, &style,
                                            out_metrics);
}

float line_baseline(float top, const libliui_core_text_metrics &metrics) {
    return top + (metrics.line_height - metrics.ascent - metrics.descent) *
                     0.5f +
           metrics.ascent;
}

} // namespace

extern "C" libliui_result
libliui_ui_list_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_list_desc *desc,
                        float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float max_text_width = 0.0f;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        float width = 0.0f;
        if (desc->label_lengths[i] != 0) {
            const libliui_result result = libliui_ui_canvas_measure_text(
                canvas, desc->labels[i], desc->label_lengths[i],
                LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT, &width);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            max_text_width = std::max(max_text_width, width);
        }
        if (desc->detail_lengths[i] != 0) {
            const libliui_result result = libliui_ui_canvas_measure_text(
                canvas, desc->details[i], desc->detail_lengths[i],
                LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
                &width);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            max_text_width = std::max(max_text_width, width);
        }
    }
    const float content_width =
        row_padding * 2.0f + max_text_width +
        (has_icons(desc) ? icon_size + icon_gap : 0.0f);
    *out_width =
        std::clamp(content_width + list_padding * 2.0f, min_width, max_width);
    *out_height = list_padding * 2.0f +
                  static_cast<float>(desc->item_count) * row_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_list_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_list_desc *desc, libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float radius = 0.0f;
    const libliui_result radius_result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_RADIUS, &radius);
    if (radius_result != LIBLIUI_RESULT_OK) {
        return radius_result;
    }
    radius = std::max(0.0f, radius) + 2.0f;
    const float panel_radius =
        std::min(rect.height * 0.5f, radius);
    libliui_result result = libliui_ui_canvas_draw_shadow(
        canvas,
        libliui_rect{rect.x, rect.y + 4.0f, rect.width, rect.height},
        panel_radius, 16.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_fill(
        canvas, rect, panel_radius, LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, panel_radius, 1.0f,
        LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics label_metrics{};
    result = text_metrics(canvas, LIBLIUI_UI_TEXT_LABEL,
                          LIBLIUI_UI_THEME_COLOR_TEXT, &label_metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics detail_metrics{};
    result = text_metrics(canvas, LIBLIUI_UI_TEXT_CAPTION,
                          LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &detail_metrics);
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
    const bool icons = has_icons(desc);
    const float row_radius =
        std::min(row_height * 0.5f, radius);
    float y = rect.y + list_padding;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        const std::uint32_t flags = desc->flags[i];
        const bool selected =
            (flags & LIBLIUI_UI_LIST_ITEM_SELECTED) != 0;
        const bool disabled =
            (flags & LIBLIUI_UI_LIST_ITEM_DISABLED) != 0;
        const bool hovered = static_cast<int>(i) == desc->hovered;
        const bool focused = static_cast<int>(i) == desc->focused;
        const libliui_rect row{rect.x + list_padding, y,
                               std::max(0.0f,
                                        rect.width - list_padding * 2.0f),
                               row_height};
        if (selected && !disabled) {
            result = libliui_ui_canvas_fill(
                canvas, row, row_radius, LIBLIUI_UI_THEME_COLOR_ACCENT);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        } else if ((hovered || focused) && !disabled) {
            result = libliui_ui_canvas_fill(
                canvas, row, row_radius, LIBLIUI_UI_THEME_COLOR_HOVER);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        const bool selected_visible = selected && !disabled;
        const libliui_ui_theme_color_token primary_color =
            selected_visible ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
            : disabled       ? LIBLIUI_UI_THEME_COLOR_FAINT
                             : LIBLIUI_UI_THEME_COLOR_TEXT;
        const libliui_ui_theme_color_token detail_color =
            selected_visible ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
            : disabled       ? LIBLIUI_UI_THEME_COLOR_FAINT
                             : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        const libliui_ui_theme_color_token icon_color =
            selected_visible ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
            : disabled       ? LIBLIUI_UI_THEME_COLOR_FAINT
                             : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        if (icons) {
            if (desc->icon_lengths[i] != 0) {
                result = libliui_ui_canvas_draw_icon(
                    canvas, desc->icons[i], desc->icon_lengths[i],
                    libliui_rect{row.x + row_padding,
                                 row.y + (row.height - icon_size) * 0.5f,
                                 icon_size, icon_size},
                    icon_color);
                if (result != LIBLIUI_RESULT_OK) {
                    return finish(result);
                }
            }
        }
        const float text_x =
            row.x + row_padding + (icons ? icon_size + icon_gap : 0.0f);
        const bool has_detail = desc->detail_lengths[i] != 0;
        const float total_height =
            label_metrics.line_height +
            (has_detail ? text_gap + detail_metrics.line_height : 0.0f);
        const float top =
            row.y + (row.height - total_height) * 0.5f;
        result = libliui_ui_canvas_draw_text(
            canvas, text_x, line_baseline(top, label_metrics),
            desc->labels[i], desc->label_lengths[i],
            LIBLIUI_UI_TEXT_LABEL, primary_color);
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        if (has_detail) {
            result = libliui_ui_canvas_draw_text(
                canvas, text_x,
                line_baseline(top + label_metrics.line_height + text_gap,
                              detail_metrics),
                desc->details[i], desc->detail_lengths[i],
                LIBLIUI_UI_TEXT_CAPTION, detail_color);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        if (focused && !disabled) {
            result = libliui_ui_canvas_draw_focus_ring(canvas, row);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        y += row_height;
    }
    return finish(LIBLIUI_RESULT_OK);
}

extern "C" libliui_result
libliui_ui_list_item_at(const libliui_ui_list_desc *desc, libliui_rect rect,
                        float x, float y, bool *out_hit,
                        std::int32_t *out_index) {
    if (!valid_desc(desc) || !valid_rect(rect) || out_hit == nullptr ||
        out_index == nullptr || !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_index = -1;
    const float left = rect.x + list_padding;
    const float right = rect.x + rect.width - list_padding;
    const float top = rect.y + list_padding;
    if (x < left || x >= right || y < top) {
        return LIBLIUI_RESULT_OK;
    }
    const int index = static_cast<int>((y - top) / row_height);
    if (index < 0 || index >= static_cast<int>(desc->item_count)) {
        return LIBLIUI_RESULT_OK;
    }
    *out_hit = true;
    *out_index = index;
    return LIBLIUI_RESULT_OK;
}
