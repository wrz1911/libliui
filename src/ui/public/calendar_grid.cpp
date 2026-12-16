#include "libliui/ui/calendar_grid.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace {

constexpr float grid_width = 336.0f;
constexpr float header_height = 24.0f;
constexpr float cell_height = 44.0f;
constexpr std::uint32_t columns = 7;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > header_height;
}

bool valid_text(const char *text, std::size_t capacity) noexcept {
    return std::memchr(text, '\0', capacity) != nullptr;
}

bool valid_desc(const libliui_ui_calendar_grid_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->week_start > 1 || desc->cells == nullptr ||
        desc->cell_count == 0 || desc->cell_count % columns != 0 ||
        desc->cell_count > columns * 6) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->cell_count; ++i) {
        const libliui_ui_calendar_cell &cell = desc->cells[i];
        if (cell.struct_size < sizeof(cell) ||
            !valid_text(cell.primary, sizeof(cell.primary)) ||
            !valid_text(cell.secondary, sizeof(cell.secondary))) {
            return false;
        }
    }
    return true;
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

libliui_result draw_centered(const libliui_ui_canvas *canvas,
                             libliui_rect area, const char *text,
                             std::uint32_t role, std::uint32_t color) {
    if (text == nullptr || text[0] == '\0') {
        return LIBLIUI_RESULT_OK;
    }
    const auto length =
        static_cast<std::uint32_t>(std::strlen(text));
    float width = 0.0f;
    libliui_result result = libliui_ui_canvas_measure_text(
        canvas, text, length, static_cast<libliui_ui_text_role>(role),
        static_cast<libliui_ui_theme_color_token>(color), &width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics metrics{};
    result = text_metrics(canvas, role, color, &metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float x = area.x + (area.width - width) * 0.5f;
    const float baseline =
        area.y + (area.height - metrics.line_height) * 0.5f +
        (metrics.line_height - metrics.ascent - metrics.descent) * 0.5f +
        metrics.ascent;
    return libliui_ui_canvas_draw_text(
        canvas, x, baseline, text, length,
        static_cast<libliui_ui_text_role>(role),
        static_cast<libliui_ui_theme_color_token>(color));
}

} // namespace

extern "C" libliui_result
libliui_ui_calendar_grid_measure(const libliui_ui_canvas *canvas,
                                 const libliui_ui_calendar_grid_desc *desc,
                                 float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float rows =
        static_cast<float>(desc->cell_count / columns);
    *out_width = grid_width;
    *out_height = header_height + rows * cell_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_calendar_grid_draw(const libliui_ui_canvas *canvas,
                              const libliui_ui_calendar_grid_desc *desc,
                              libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float cell_width = rect.width / static_cast<float>(columns);
    const float rows =
        static_cast<float>(desc->cell_count / columns);
    const float row_height = (rect.height - header_height) / rows;
    if (cell_width <= 0.0f || row_height <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    static constexpr const char *weekday_names[7] = {
        "日", "一", "二", "三", "四", "五", "六"};
    for (std::uint32_t column = 0; column < columns; ++column) {
        const std::uint32_t weekday =
            (desc->week_start + column) % columns;
        const libliui_rect area{rect.x + cell_width * column, rect.y,
                                cell_width, header_height};
        const libliui_result result = draw_centered(
            canvas, area, weekday_names[weekday], LIBLIUI_UI_TEXT_CAPTION,
            LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    for (std::uint32_t index = 0; index < desc->cell_count; ++index) {
        const libliui_ui_calendar_cell &cell = desc->cells[index];
        const std::uint32_t row = index / columns;
        const std::uint32_t column = index % columns;
        const libliui_rect area{rect.x + cell_width * column,
                                rect.y + header_height +
                                    row_height * row,
                                cell_width, row_height};
        const bool disabled =
            (cell.flags & LIBLIUI_UI_CALENDAR_CELL_DISABLED) != 0;
        const bool selected =
            (cell.flags & LIBLIUI_UI_CALENDAR_CELL_SELECTED) != 0;
        const bool today =
            (cell.flags & LIBLIUI_UI_CALENDAR_CELL_TODAY) != 0;
        const bool in_month =
            (cell.flags & LIBLIUI_UI_CALENDAR_CELL_IN_MONTH) != 0;
        const libliui_rect inset{area.x + 2.0f, area.y + 2.0f,
                                 std::max(0.0f, area.width - 4.0f),
                                 std::max(0.0f, area.height - 4.0f)};
        if (selected && !disabled) {
            libliui_result result = libliui_ui_canvas_fill(
                canvas, inset, 8.0f, LIBLIUI_UI_THEME_COLOR_ACCENT);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        } else if (today && !disabled) {
            libliui_result result = libliui_ui_canvas_stroke(
                canvas, inset, 8.0f, 1.0f,
                LIBLIUI_UI_THEME_COLOR_ACCENT);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        const bool dim = disabled || !in_month;
        const libliui_ui_theme_color_token primary_color =
            selected && !disabled
                ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                : dim ? LIBLIUI_UI_THEME_COLOR_FAINT
                      : LIBLIUI_UI_THEME_COLOR_TEXT;
        const libliui_ui_theme_color_token secondary_color =
            selected && !disabled
                ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                : dim ? LIBLIUI_UI_THEME_COLOR_FAINT
                      : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        const bool has_secondary = cell.secondary[0] != '\0';
        const float primary_height =
            has_secondary ? area.height * 0.55f : area.height;
        libliui_result result = draw_centered(
            canvas,
            libliui_rect{area.x, area.y, area.width, primary_height},
            cell.primary, LIBLIUI_UI_TEXT_LABEL, primary_color);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (has_secondary) {
            result = draw_centered(
                canvas,
                libliui_rect{area.x, area.y + area.height * 0.5f,
                             area.width, area.height * 0.5f},
                cell.secondary, LIBLIUI_UI_TEXT_CAPTION,
                secondary_color);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
    }
    return LIBLIUI_RESULT_OK;
}
