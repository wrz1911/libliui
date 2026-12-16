#pragma once

#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <span>
#include <string>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/calendar_grid.h"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class CalendarCellFlag : std::uint32_t {
    in_month = LIBLIUI_UI_CALENDAR_CELL_IN_MONTH,
    today = LIBLIUI_UI_CALENDAR_CELL_TODAY,
    selected = LIBLIUI_UI_CALENDAR_CELL_SELECTED,
    disabled = LIBLIUI_UI_CALENDAR_CELL_DISABLED,
};

constexpr CalendarCellFlag operator|(CalendarCellFlag a,
                                     CalendarCellFlag b) noexcept {
    return static_cast<CalendarCellFlag>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct CalendarCell {
    CalendarCellFlag flags = static_cast<CalendarCellFlag>(0);
    std::int32_t year = 0;
    std::uint32_t month = 0;
    std::uint32_t day = 0;
    std::string primary;
    std::string secondary;
};

struct CalendarGridDesc {
    std::uint32_t week_start = 0;
    std::span<const CalendarCell> cells;
};

struct CalendarGridSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline bool fixed_text_ok(const std::string &text, std::size_t capacity) {
    return text.size() < capacity &&
           text.find('\0') == std::string::npos;
}

inline std::expected<std::vector<libliui_ui_calendar_cell>, Error>
make_calendar_cells(std::span<const CalendarCell> cells) {
    std::vector<libliui_ui_calendar_cell> public_cells;
    public_cells.reserve(cells.size());
    for (const CalendarCell &cell : cells) {
        if (!fixed_text_ok(cell.primary, 16) ||
            !fixed_text_ok(cell.secondary, 64)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_ui_calendar_cell public_cell{};
        public_cell.struct_size = sizeof(public_cell);
        public_cell.flags = static_cast<std::uint32_t>(cell.flags);
        public_cell.year = cell.year;
        public_cell.month = cell.month;
        public_cell.day = cell.day;
        std::memcpy(public_cell.primary, cell.primary.data(),
                    cell.primary.size());
        std::memcpy(public_cell.secondary, cell.secondary.data(),
                    cell.secondary.size());
        public_cells.push_back(public_cell);
    }
    return public_cells;
}
} // namespace detail

inline std::expected<CalendarGridSize, Error>
measure_calendar_grid(const Canvas &canvas, const CalendarGridDesc &desc) {
    auto public_cells = detail::make_calendar_cells(desc.cells);
    if (!public_cells) {
        return std::unexpected(public_cells.error());
    }
    libliui_ui_calendar_grid_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.week_start = desc.week_start;
    public_desc.cells = public_cells->data();
    public_desc.cell_count =
        static_cast<std::uint32_t>(public_cells->size());
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_calendar_grid_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return CalendarGridSize{width, height};
}

inline std::expected<void, Error>
draw_calendar_grid(const Canvas &canvas, core::Rect rect,
                   const CalendarGridDesc &desc) {
    auto public_cells = detail::make_calendar_cells(desc.cells);
    if (!public_cells) {
        return std::unexpected(public_cells.error());
    }
    libliui_ui_calendar_grid_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.week_start = desc.week_start;
    public_desc.cells = public_cells->data();
    public_desc.cell_count =
        static_cast<std::uint32_t>(public_cells->size());
    return to_expected(libliui_ui_calendar_grid_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
