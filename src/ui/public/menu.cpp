#include "libliui/ui/menu.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float menu_padding = 6.0f;
constexpr float item_height = 34.0f;
constexpr float separator_height = 9.0f;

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
    constexpr std::uint32_t known =
        LIBLIUI_UI_MENU_ITEM_DISABLED | LIBLIUI_UI_MENU_ITEM_CHECKED |
        LIBLIUI_UI_MENU_ITEM_DANGER | LIBLIUI_UI_MENU_ITEM_SEPARATOR;
    return (flags & ~known) == 0;
}

bool valid_item_text(const char *text, std::uint32_t length) noexcept {
    return (text != nullptr && length != 0) || (text == nullptr && length == 0);
}

bool valid_desc(const libliui_ui_menu_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->item_count == 0 || desc->labels == nullptr ||
        desc->label_lengths == nullptr || desc->icons == nullptr ||
        desc->icon_lengths == nullptr || desc->flags == nullptr) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if (!valid_item_text(desc->labels[i], desc->label_lengths[i]) ||
            !valid_item_text(desc->icons[i], desc->icon_lengths[i]) ||
            !valid_flags(desc->flags[i])) {
            return false;
        }
        const bool separator =
            (desc->flags[i] & LIBLIUI_UI_MENU_ITEM_SEPARATOR) != 0;
        if (!separator && desc->label_lengths[i] == 0) {
            return false;
        }
    }
    if (desc->hovered < -1 ||
        (desc->hovered >= 0 &&
         static_cast<std::uint32_t>(desc->hovered) >= desc->item_count) ||
        desc->focused < -1 ||
        (desc->focused >= 0 &&
         static_cast<std::uint32_t>(desc->focused) >= desc->item_count)) {
        return false;
    }
    return true;
}

float theme_radius(const libliui_ui_theme *theme) {
    float radius = 0.0f;
    if (libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                &radius) != LIBLIUI_RESULT_OK) {
        return 0.0f;
    }
    return std::max(0.0f, radius);
}

bool has_icons(const libliui_ui_menu_desc *desc) noexcept {
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if ((desc->flags[i] & LIBLIUI_UI_MENU_ITEM_SEPARATOR) == 0 &&
            desc->icon_lengths[i] != 0) {
            return true;
        }
    }
    return false;
}

libliui_rect item_band(const libliui_ui_menu_desc &desc, libliui_rect rect,
                       std::uint32_t index) noexcept {
    float y = rect.y + menu_padding;
    for (std::uint32_t i = 0; i < index; ++i) {
        y += (desc.flags[i] & LIBLIUI_UI_MENU_ITEM_SEPARATOR) != 0
                 ? separator_height
                 : item_height;
    }
    const bool separator =
        (desc.flags[index] & LIBLIUI_UI_MENU_ITEM_SEPARATOR) != 0;
    return libliui_rect{rect.x + menu_padding, y,
                        std::max(0.0f, rect.width - 18.0f),
                        separator ? separator_height : item_height};
}

} // namespace

extern "C" libliui_result
libliui_ui_menu_item_rect(const libliui_ui_menu_desc *desc,
                          libliui_rect rect, uint32_t index,
                          libliui_rect *out_rect) {
    if (!valid_desc(desc) || !valid_rect(rect) || index >= desc->item_count ||
        out_rect == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_rect = item_band(*desc, rect, index);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_menu_item_at(const libliui_ui_menu_desc *desc,
                        libliui_rect rect, float x, float y,
                        bool *out_hit, int32_t *out_index) {
    if (!valid_desc(desc) || !valid_rect(rect) || !std::isfinite(x) ||
        !std::isfinite(y) || out_hit == nullptr || out_index == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_index = -1;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if ((desc->flags[i] & LIBLIUI_UI_MENU_ITEM_SEPARATOR) != 0) {
            continue;
        }
        const libliui_rect band = item_band(*desc, rect, i);
        if (x >= band.x && x < band.x + band.width && y >= band.y &&
            y < band.y + band.height) {
            *out_hit = true;
            *out_index = static_cast<int32_t>(i);
            break;
        }
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_menu_measure(const libliui_ui_canvas *canvas,
                        const libliui_ui_menu_desc *desc,
                        float *out_width,
                        float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float max_content = 0.0f;
    float height = menu_padding * 2.0f;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        const std::uint32_t flags = desc->flags[i];
        if ((flags & LIBLIUI_UI_MENU_ITEM_SEPARATOR) != 0) {
            height += separator_height;
            continue;
        }
        float label_width = 0.0f;
        if (desc->label_lengths[i] != 0) {
            const libliui_result result = libliui_ui_canvas_measure_text(
                canvas, desc->labels[i], desc->label_lengths[i],
                LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT,
                &label_width);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        max_content = std::max(
            max_content,
            label_width +
                ((flags & LIBLIUI_UI_MENU_ITEM_CHECKED) != 0 ? 18.0f : 0.0f));
        height += item_height;
    }
    const float width = std::clamp(
        max_content + (has_icons(desc) ? 64.0f : 40.0f), 136.0f, 320.0f);
    *out_width = width;
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_menu_draw(const libliui_ui_canvas *canvas,
                     const libliui_ui_menu_desc *desc,
                     libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float radius = std::min(rect.height * 0.5f,
                                  theme_radius(canvas->theme) + 2.0f);
    libliui_result result = libliui_ui_canvas_draw_shadow(
        canvas, libliui_rect{rect.x, rect.y + 6.0f, rect.width, rect.height},
        radius, 24.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_draw_shadow(
        canvas, libliui_rect{rect.x, rect.y + 1.5f, rect.width, rect.height},
        radius, 4.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, radius, 1.0f, LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_text_style style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT,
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
    auto finish = [&](libliui_result value) {
        const libliui_result popped =
            libliui_core_canvas_pop_clip(canvas->core);
        return value != LIBLIUI_RESULT_OK ? value : popped;
    };
    const bool icons = has_icons(desc);
    const float row_radius =
        std::min(item_height * 0.5f, theme_radius(canvas->theme));
    float y = rect.y + menu_padding;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        const std::uint32_t flags = desc->flags[i];
        if ((flags & LIBLIUI_UI_MENU_ITEM_SEPARATOR) != 0) {
            result = libliui_ui_canvas_draw_separator(
                canvas,
                libliui_rect{rect.x + 10.0f, y + 4.0f,
                             std::max(0.0f, rect.width - 20.0f), 1.0f});
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
            y += separator_height;
            continue;
        }
        const bool disabled =
            (flags & LIBLIUI_UI_MENU_ITEM_DISABLED) != 0;
        const bool danger = (flags & LIBLIUI_UI_MENU_ITEM_DANGER) != 0;
        const bool checked = (flags & LIBLIUI_UI_MENU_ITEM_CHECKED) != 0;
        const bool focused = static_cast<int>(i) == desc->focused;
        const bool hovered = static_cast<int>(i) == desc->hovered;
        const libliui_rect row{rect.x + menu_padding, y,
                               std::max(0.0f, rect.width - 18.0f),
                               item_height};
        if ((focused || hovered) && !disabled) {
            result = libliui_ui_canvas_fill(
                canvas, row, row_radius, LIBLIUI_UI_THEME_COLOR_HOVER);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        if (desc->icon_lengths[i] != 0) {
            const libliui_ui_theme_color_token color =
                disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                : danger ? LIBLIUI_UI_THEME_COLOR_DANGER
                         : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
            result = libliui_ui_canvas_draw_icon(
                canvas, desc->icons[i], desc->icon_lengths[i],
                libliui_rect{row.x + 10.0f,
                             row.y + (row.height - 16.0f) * 0.5f, 16.0f,
                             16.0f},
                color);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        const float label_x = row.x + (icons ? 36.0f : 12.0f);
        const float trail = checked ? 26.0f : 12.0f;
        const float label_width =
            std::max(0.0f, row.x + row.width - trail - label_x);
        if (desc->label_lengths[i] != 0 && label_width > 0.0f) {
            result = libliui_core_canvas_push_clip(
                canvas->core,
                libliui_rect{label_x, row.y, label_width, row.height});
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
            const float baseline =
                std::round(row.y + (row.height - metrics.line_height) * 0.5f +
                           metrics.ascent);
            const libliui_ui_theme_color_token color =
                disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                : danger ? LIBLIUI_UI_THEME_COLOR_DANGER
                         : LIBLIUI_UI_THEME_COLOR_TEXT;
            result = libliui_ui_canvas_draw_text(
                canvas, label_x, baseline, desc->labels[i],
                desc->label_lengths[i], LIBLIUI_UI_TEXT_LABEL, color);
            const libliui_result pop_label =
                libliui_core_canvas_pop_clip(canvas->core);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
            if (pop_label != LIBLIUI_RESULT_OK) {
                return finish(pop_label);
            }
        }
        if (checked) {
            result = libliui_ui_canvas_draw_icon(
                canvas, "check", 5,
                libliui_rect{row.x + row.width - 24.0f,
                             row.y + (row.height - 16.0f) * 0.5f, 16.0f,
                             16.0f},
                disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                         : LIBLIUI_UI_THEME_COLOR_ACCENT);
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
        y += item_height;
    }
    return finish(LIBLIUI_RESULT_OK);
}
