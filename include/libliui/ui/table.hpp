#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/table.h"

namespace libliui::ui {

struct TableColumn {
    std::string_view label;
    float width = 0.0f;
};

struct TableRow {
    std::span<const std::string_view> cells;
};

struct TableDesc {
    std::span<const TableColumn> columns;
    std::span<const TableRow> rows;
    int hovered = -1;
    int focused = -1;
    int selected = -1;
};

struct TableSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct TableView {
    std::vector<const char *> headers;
    std::vector<std::uint32_t> header_lengths;
    std::vector<float> column_widths;
    std::vector<const char *> cells;
    std::vector<std::uint32_t> cell_lengths;
};

inline std::expected<TableView, Error> make_table_view(const TableDesc &desc) {
    if (desc.columns.empty()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    TableView view;
    view.headers.reserve(desc.columns.size());
    view.header_lengths.reserve(desc.columns.size());
    view.column_widths.reserve(desc.columns.size());
    for (const TableColumn &column : desc.columns) {
        if (column.label.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.headers.push_back(column.label.empty() ? nullptr
                                                    : column.label.data());
        view.header_lengths.push_back(
            static_cast<std::uint32_t>(column.label.size()));
        view.column_widths.push_back(column.width);
    }
    view.cells.reserve(desc.rows.size() * desc.columns.size());
    view.cell_lengths.reserve(desc.rows.size() * desc.columns.size());
    for (const TableRow &row : desc.rows) {
        if (row.cells.size() != desc.columns.size()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        for (const std::string_view cell : row.cells) {
            if (cell.size() >
                std::numeric_limits<std::uint32_t>::max()) {
                return std::unexpected(
                    make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
            }
            view.cells.push_back(cell.empty() ? nullptr : cell.data());
            view.cell_lengths.push_back(
                static_cast<std::uint32_t>(cell.size()));
        }
    }
    return view;
}

inline libliui_ui_table_desc public_table_desc(const TableDesc &desc,
                                               const TableView &view) {
    libliui_ui_table_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.headers =
        view.headers.empty() ? nullptr : view.headers.data();
    public_desc.header_lengths =
        view.header_lengths.empty() ? nullptr : view.header_lengths.data();
    public_desc.column_count =
        static_cast<std::uint32_t>(view.column_widths.size());
    public_desc.column_widths =
        view.column_widths.empty() ? nullptr : view.column_widths.data();
    public_desc.cells =
        view.cells.empty() ? nullptr : view.cells.data();
    public_desc.cell_lengths =
        view.cell_lengths.empty() ? nullptr : view.cell_lengths.data();
    public_desc.row_count = static_cast<std::uint32_t>(desc.rows.size());
    public_desc.hovered_row = desc.hovered;
    public_desc.focused_row = desc.focused;
    public_desc.selected_row = desc.selected;
    return public_desc;
}
} // namespace detail

inline std::expected<TableSize, Error>
measure_table(const Canvas &canvas, const TableDesc &desc) {
    auto view = detail::make_table_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_table_desc public_desc =
        detail::public_table_desc(desc, *view);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_table_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TableSize{width, height};
}

inline std::expected<void, Error>
draw_table(const Canvas &canvas, core::Rect rect, const TableDesc &desc) {
    auto view = detail::make_table_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_table_desc public_desc =
        detail::public_table_desc(desc, *view);
    return to_expected(libliui_ui_table_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
