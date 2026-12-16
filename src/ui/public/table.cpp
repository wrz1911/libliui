#include "libliui/ui/table.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace {

constexpr float table_padding = 8.0f;
constexpr float header_height = 32.0f;
constexpr float row_height = 36.0f;
constexpr float cell_padding = 8.0f;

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

bool valid_desc(const libliui_ui_table_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->column_count == 0 || desc->column_widths == nullptr) {
        return false;
    }
    if ((desc->headers == nullptr) != (desc->header_lengths == nullptr)) {
        return false;
    }
    if (desc->row_count != 0 &&
        (desc->cells == nullptr || desc->cell_lengths == nullptr)) {
        return false;
    }
    if ((desc->cells == nullptr) != (desc->cell_lengths == nullptr)) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->column_count; ++i) {
        if (!std::isfinite(desc->column_widths[i]) ||
            desc->column_widths[i] <= 0.0f) {
            return false;
        }
        if (desc->headers != nullptr &&
            !valid_text(desc->headers[i], desc->header_lengths[i])) {
            return false;
        }
    }
    for (std::uint32_t i = 0; i < desc->row_count; ++i) {
        for (std::uint32_t c = 0; c < desc->column_count; ++c) {
            const std::size_t index =
                static_cast<std::size_t>(i) * desc->column_count + c;
            if (!valid_text(desc->cells[index],
                            desc->cell_lengths[index])) {
                return false;
            }
        }
    }
    const auto valid_row = [&](std::int32_t row) {
        return row >= -1 &&
               (row < 0 ||
                static_cast<std::uint32_t>(row) < desc->row_count);
    };
    return valid_row(desc->hovered_row) && valid_row(desc->focused_row) &&
           valid_row(desc->selected_row);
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

libliui_result draw_cell(const libliui_ui_canvas *canvas,
                         libliui_rect cell, const char *text,
                         std::uint32_t length, std::uint32_t role,
                         std::uint32_t color) {
    libliui_result result =
        libliui_core_canvas_push_clip(canvas->core, cell);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    auto finish = [&](libliui_result value) {
        const libliui_result popped =
            libliui_core_canvas_pop_clip(canvas->core);
        return value != LIBLIUI_RESULT_OK ? value : popped;
    };
    if (text == nullptr || length == 0) {
        return finish(LIBLIUI_RESULT_OK);
    }
    libliui_core_text_metrics metrics{};
    result = text_metrics(canvas, role, color, &metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return finish(result);
    }
    const float baseline =
        cell.y + (cell.height - metrics.line_height) * 0.5f +
        (metrics.line_height - metrics.ascent - metrics.descent) * 0.5f +
        metrics.ascent;
    result = libliui_ui_canvas_draw_text(
        canvas, cell.x + cell_padding, baseline, text, length,
        static_cast<libliui_ui_text_role>(role),
        static_cast<libliui_ui_theme_color_token>(color));
    return finish(result);
}

} // namespace

extern "C" libliui_result
libliui_ui_table_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_table_desc *desc,
                         float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float width = table_padding * 2.0f;
    for (std::uint32_t i = 0; i < desc->column_count; ++i) {
        width += desc->column_widths[i];
    }
    const bool show_header =
        desc->headers != nullptr && desc->header_lengths != nullptr;
    *out_width = width;
    *out_height =
        table_padding * 2.0f +
        (show_header ? header_height : 0.0f) +
        static_cast<float>(desc->row_count) * row_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_table_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_table_desc *desc, libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float radius = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_RADIUS, &radius);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    radius = std::min(rect.height * 0.5f, std::max(0.0f, radius) + 2.0f);
    result = libliui_ui_canvas_draw_shadow(
        canvas,
        libliui_rect{rect.x, rect.y + 4.0f, rect.width, rect.height},
        radius, 16.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, radius, 1.0f,
        LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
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
    const bool show_header =
        desc->headers != nullptr && desc->header_lengths != nullptr;
    float y = rect.y + table_padding;
    if (show_header) {
        float x = rect.x + table_padding;
        for (std::uint32_t c = 0; c < desc->column_count; ++c) {
            const float width = desc->column_widths[c];
            result = draw_cell(
                canvas, libliui_rect{x, y, width, header_height},
                desc->headers[c], desc->header_lengths[c],
                LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
            x += width;
        }
        result = libliui_ui_canvas_draw_separator(
            canvas,
            libliui_rect{rect.x + table_padding, y + header_height - 1.0f,
                         std::max(0.0f,
                                  rect.width - table_padding * 2.0f),
                         1.0f});
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        y += header_height;
    }
    for (std::uint32_t r = 0; r < desc->row_count; ++r) {
        const bool selected =
            static_cast<std::int32_t>(r) == desc->selected_row;
        const bool hovered =
            static_cast<std::int32_t>(r) == desc->hovered_row;
        const bool focused =
            static_cast<std::int32_t>(r) == desc->focused_row;
        const libliui_rect row{rect.x + table_padding, y,
                               std::max(0.0f,
                                        rect.width - table_padding * 2.0f),
                               row_height};
        if (selected) {
            result = libliui_ui_canvas_fill(
                canvas, row, std::min(12.0f, row_height * 0.5f),
                LIBLIUI_UI_THEME_COLOR_ACCENT);
        } else if (hovered || focused) {
            result = libliui_ui_canvas_fill(
                canvas, row, std::min(12.0f, row_height * 0.5f),
                LIBLIUI_UI_THEME_COLOR_HOVER);
        }
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        const libliui_ui_theme_color_token color =
            selected ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                     : LIBLIUI_UI_THEME_COLOR_TEXT;
        float x = rect.x + table_padding;
        for (std::uint32_t c = 0; c < desc->column_count; ++c) {
            const float width = desc->column_widths[c];
            const std::size_t index =
                static_cast<std::size_t>(r) * desc->column_count + c;
            result = draw_cell(
                canvas, libliui_rect{x, y, width, row_height},
                desc->cells[index], desc->cell_lengths[index],
                LIBLIUI_UI_TEXT_LABEL, color);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
            x += width;
        }
        if (focused) {
            result = libliui_ui_canvas_draw_focus_ring(canvas, row);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        result = libliui_ui_canvas_draw_separator(
            canvas,
            libliui_rect{rect.x + table_padding, y + row_height - 1.0f,
                         std::max(0.0f,
                                  rect.width - table_padding * 2.0f),
                         1.0f});
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        y += row_height;
    }
    return finish(LIBLIUI_RESULT_OK);
}
