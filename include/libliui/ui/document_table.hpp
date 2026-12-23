#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/document.hpp"
#include "libliui/ui/document_table.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class DocumentTableAlignment : std::uint32_t {
    default_alignment = LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_DEFAULT,
    left = LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_LEFT,
    center = LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER,
    right = LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT,
};

struct DocumentTableCell {
    DocumentDesc document;
    std::string_view link;
    bool selected = false;
    std::uint32_t row_span = 1;
    std::uint32_t column_span = 1;
    DocumentTableAlignment alignment = DocumentTableAlignment::default_alignment;
};

struct DocumentTableDesc {
    std::span<const float> column_widths;
    std::span<const DocumentTableCell> cells;
    std::uint32_t row_count = 0;
    float pad_x = 8.0f;
    float pad_y = 4.0f;
    std::uint32_t flags = 0; /* LIBLIUI_UI_DOCUMENT_TABLE_* */
    float available_width = 0.0f;
};

struct DocumentTableLayout {
    float width = 0.0f;
    float height = 0.0f;
    std::uint32_t line_count = 0;
};

struct DocumentTableCellHit {
    bool hit = false;
    std::uint32_t row = 0;
    std::uint32_t column = 0;
};

struct DocumentTableCellRect {
    bool hit = false;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    std::uint32_t row = 0;
    std::uint32_t column = 0;
};

enum class DocumentTableMove : std::uint32_t {
    up = LIBLIUI_UI_DOCUMENT_TABLE_MOVE_UP,
    down = LIBLIUI_UI_DOCUMENT_TABLE_MOVE_DOWN,
    left = LIBLIUI_UI_DOCUMENT_TABLE_MOVE_LEFT,
    right = LIBLIUI_UI_DOCUMENT_TABLE_MOVE_RIGHT,
};

struct DocumentTableCellNeighbor {
    bool hit = false;
    std::uint32_t row = 0;
    std::uint32_t column = 0;
};

namespace detail {

struct DocumentTableView {
    std::vector<DocumentView> documents;
    std::vector<libliui_ui_document_desc> public_documents;
    std::vector<std::uint32_t> flags;
    std::vector<const char *> links;
    std::vector<std::uint32_t> link_lengths;
    std::vector<std::uint32_t> row_spans;
    std::vector<std::uint32_t> column_spans;
    std::vector<std::uint32_t> alignments;
};

inline std::expected<DocumentTableView, Error>
make_document_table_view(const DocumentTableDesc &desc) {
    if (desc.column_widths.empty() || desc.row_count == 0 ||
        desc.cells.size() !=
            static_cast<std::size_t>(desc.column_widths.size()) *
                desc.row_count) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    DocumentTableView view;
    view.documents.reserve(desc.cells.size());
    for (const DocumentTableCell &cell : desc.cells) {
        auto document = make_document_view(cell.document);
        if (!document) {
            return std::unexpected(document.error());
        }
        if (cell.link.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.documents.push_back(std::move(*document));
    }
    view.public_documents.reserve(desc.cells.size());
    view.flags.reserve(desc.cells.size());
    view.links.reserve(desc.cells.size());
    view.link_lengths.reserve(desc.cells.size());
    view.row_spans.reserve(desc.cells.size());
    view.column_spans.reserve(desc.cells.size());
    view.alignments.reserve(desc.cells.size());
    for (std::size_t i = 0; i < desc.cells.size(); ++i) {
        const DocumentTableCell &cell = desc.cells[i];
        libliui_ui_document_desc public_document{};
        public_document.struct_size = sizeof(public_document);
        public_document.blocks = view.documents[i].blocks.empty()
                                     ? nullptr
                                     : view.documents[i].blocks.data();
        public_document.block_count =
            static_cast<std::uint32_t>(view.documents[i].blocks.size());
        view.public_documents.push_back(public_document);
        view.flags.push_back(
            cell.selected ? LIBLIUI_UI_DOCUMENT_TABLE_CELL_SELECTED : 0u);
        view.links.push_back(cell.link.empty() ? nullptr : cell.link.data());
        view.link_lengths.push_back(
            static_cast<std::uint32_t>(cell.link.size()));
        view.row_spans.push_back(cell.row_span == 0 ? 1 : cell.row_span);
        view.column_spans.push_back(
            cell.column_span == 0 ? 1 : cell.column_span);
        view.alignments.push_back(
            static_cast<std::uint32_t>(cell.alignment));
    }
    return view;
}

inline libliui_ui_document_table_desc
public_document_table_desc(const DocumentTableDesc &desc,
                           DocumentTableView &view) {
    libliui_ui_document_table_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.row_count = desc.row_count;
    public_desc.column_count =
        static_cast<std::uint32_t>(desc.column_widths.size());
    public_desc.cells = view.public_documents.data();
    public_desc.column_widths = desc.column_widths.data();
    public_desc.cell_flags = view.flags.data();
    public_desc.cell_links = view.links.data();
    public_desc.cell_link_lengths = view.link_lengths.data();
    public_desc.pad_x = desc.pad_x;
    public_desc.pad_y = desc.pad_y;
    public_desc.cell_row_spans = view.row_spans.data();
    public_desc.cell_column_spans = view.column_spans.data();
    public_desc.cell_alignments = view.alignments.data();
    public_desc.flags = desc.flags;
    public_desc.available_width = desc.available_width;
    return public_desc;
}

} // namespace detail

inline std::expected<DocumentTableLayout, Error>
measure_document_table(const Canvas &canvas, const DocumentTableDesc &desc) {
    auto view = detail::make_document_table_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_table_desc public_desc =
        detail::public_document_table_desc(desc, *view);
    libliui_ui_document_table_layout layout{};
    layout.struct_size = sizeof(layout);
    const libliui_result result = libliui_ui_document_table_measure(
        canvas.native_handle(), &public_desc, &layout);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DocumentTableLayout{layout.width, layout.height};
}

inline std::expected<void, Error>
draw_document_table(const Canvas &canvas, core::Rect rect,
                    const DocumentTableDesc &desc) {
    auto view = detail::make_document_table_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_table_desc public_desc =
        detail::public_document_table_desc(desc, *view);
    return to_expected(libliui_ui_document_table_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

inline std::expected<DocumentLink, Error>
document_table_link_at(const Canvas &canvas, const DocumentTableDesc &desc,
                       float x, float y) {
    auto view = detail::make_document_table_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_table_desc public_desc =
        detail::public_document_table_desc(desc, *view);
    bool hit = false;
    const char *link = nullptr;
    std::uint32_t link_length = 0;
    const libliui_result result = libliui_ui_document_table_link_at(
        canvas.native_handle(), &public_desc, x, y, &hit, &link,
        &link_length);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    if (!hit || link == nullptr || link_length == 0) {
        return DocumentLink{};
    }
    return DocumentLink{true, std::string_view(link, link_length)};
}

inline std::expected<DocumentTableCellHit, Error>
document_table_cell_at(const Canvas &canvas, const DocumentTableDesc &desc,
                       float x, float y) {
    auto view = detail::make_document_table_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_table_desc public_desc =
        detail::public_document_table_desc(desc, *view);
    bool hit = false;
    std::uint32_t row = 0;
    std::uint32_t column = 0;
    const libliui_result result = libliui_ui_document_table_cell_at(
        canvas.native_handle(), &public_desc, x, y, &hit, &row, &column);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DocumentTableCellHit{hit, row, column};
}

inline std::expected<DocumentTableCellRect, Error>
document_table_cell_rect(const Canvas &canvas, const DocumentTableDesc &desc,
                         std::uint32_t row, std::uint32_t column) {
    auto view = detail::make_document_table_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_table_desc public_desc =
        detail::public_document_table_desc(desc, *view);
    bool hit = false;
    libliui_rect rect{};
    std::uint32_t origin_row = 0;
    std::uint32_t origin_column = 0;
    const libliui_result result = libliui_ui_document_table_cell_rect(
        canvas.native_handle(), &public_desc, row, column, &hit, &rect,
        &origin_row, &origin_column);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DocumentTableCellRect{hit, rect.x, rect.y, rect.width, rect.height,
                                 origin_row, origin_column};
}

inline std::expected<DocumentTableCellNeighbor, Error>
document_table_cell_neighbor(const DocumentTableDesc &desc,
                             std::uint32_t row, std::uint32_t column,
                             DocumentTableMove move) {
    auto view = detail::make_document_table_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_table_desc public_desc =
        detail::public_document_table_desc(desc, *view);
    bool hit = false;
    std::uint32_t out_row = 0;
    std::uint32_t out_column = 0;
    const libliui_result result =
        libliui_ui_document_table_cell_neighbor(
            &public_desc, row, column, static_cast<std::uint32_t>(move),
            &hit, &out_row, &out_column);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DocumentTableCellNeighbor{hit, out_row, out_column};
}

} // namespace libliui::ui
