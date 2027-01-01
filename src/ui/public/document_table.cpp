#include "libliui/ui/document_table.h"
#include "libliui/ui/theme.h"
#include "libliui/core/canvas.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <vector>

namespace {

constexpr std::uint32_t known_cell_flags =
    LIBLIUI_UI_DOCUMENT_TABLE_CELL_SELECTED;
constexpr float min_row_height = 24.0f;
constexpr std::size_t base_desc_size =
    offsetof(libliui_ui_document_table_desc, cell_row_spans);

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool has_span_fields(const libliui_ui_document_table_desc *desc) noexcept {
    return desc->struct_size >=
           offsetof(libliui_ui_document_table_desc, cell_column_spans) +
               sizeof(desc->cell_column_spans);
}

bool has_alignment_field(
    const libliui_ui_document_table_desc *desc) noexcept {
    return desc->struct_size >=
           offsetof(libliui_ui_document_table_desc, cell_alignments) +
               sizeof(desc->cell_alignments);
}

bool has_layout_fields(
    const libliui_ui_document_table_desc *desc) noexcept {
    return desc->struct_size >=
           offsetof(libliui_ui_document_table_desc, available_width) +
               sizeof(desc->available_width);
}

bool table_stretch(const libliui_ui_document_table_desc &desc) noexcept {
    return has_layout_fields(&desc) &&
           (desc.flags & LIBLIUI_UI_DOCUMENT_TABLE_STRETCH) != 0;
}

float table_column_width(const libliui_ui_document_table_desc &desc,
                         std::uint32_t column) noexcept {
    if (!table_stretch(desc)) {
        return desc.column_widths[column];
    }
    double total = 0.0;
    for (std::uint32_t c = 0; c < desc.column_count; ++c) {
        total += desc.column_widths[c];
    }
    if (total <= 0.0 || !std::isfinite(total)) {
        return 0.0f;
    }
    return static_cast<float>(desc.available_width *
                              desc.column_widths[column] / total);
}

std::uint32_t table_alignment(
    const libliui_ui_document_table_desc &desc, std::size_t index) noexcept {
    if (!has_alignment_field(&desc) || desc.cell_alignments == nullptr) {
        return LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_DEFAULT;
    }
    return desc.cell_alignments[index];
}

std::uint32_t span_or_one(const std::uint32_t *spans, std::size_t index) {
    return spans == nullptr ? 1u : std::max(1u, spans[index]);
}

bool valid_table(const libliui_ui_document_table_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < base_desc_size ||
        desc->row_count == 0 || desc->column_count == 0 ||
        desc->cells == nullptr || desc->column_widths == nullptr ||
        !std::isfinite(desc->pad_x) || desc->pad_x < 0.0f ||
        !std::isfinite(desc->pad_y) || desc->pad_y < 0.0f) {
        return false;
    }
    const std::uint64_t count =
        static_cast<std::uint64_t>(desc->row_count) * desc->column_count;
    if (count > std::numeric_limits<std::size_t>::max()) {
        return false;
    }
    const bool stretch = table_stretch(*desc);
    if (has_layout_fields(desc)) {
        if ((desc->flags & ~LIBLIUI_UI_DOCUMENT_TABLE_STRETCH) != 0 ||
            (stretch && (!std::isfinite(desc->available_width) ||
                         desc->available_width <= 0.0f)) ||
            (!stretch && desc->available_width != 0.0f)) {
            return false;
        }
    }
    for (std::uint32_t c = 0; c < desc->column_count; ++c) {
        if (!std::isfinite(desc->column_widths[c]) ||
            desc->column_widths[c] <= 0.0f) {
            return false;
        }
        const float width = table_column_width(*desc, c);
        if (!std::isfinite(width) || width <= desc->pad_x * 2.0f) {
            return false;
        }
    }
    if (has_alignment_field(desc) && desc->cell_alignments != nullptr) {
        for (std::uint64_t i = 0; i < count; ++i) {
            if (desc->cell_alignments[i] >
                LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT) {
                return false;
            }
        }
    }
    if (desc->cell_flags != nullptr) {
        for (std::uint64_t i = 0; i < count; ++i) {
            if ((desc->cell_flags[i] & ~known_cell_flags) != 0) {
                return false;
            }
        }
    }
    if ((desc->cell_links == nullptr) !=
        (desc->cell_link_lengths == nullptr)) {
        return false;
    }
    if (desc->cell_links != nullptr) {
        for (std::uint64_t i = 0; i < count; ++i) {
            if (desc->cell_link_lengths[i] != 0 &&
                desc->cell_links[i] == nullptr) {
                return false;
            }
        }
    }
    if (has_span_fields(desc)) {
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const std::size_t index =
                    static_cast<std::size_t>(r) * desc->column_count + c;
                if (desc->cell_row_spans != nullptr &&
                    desc->cell_row_spans[index] > desc->row_count - r) {
                    return false;
                }
                if (desc->cell_column_spans != nullptr &&
                    desc->cell_column_spans[index] >
                        desc->column_count - c) {
                    return false;
                }
            }
        }
    }
    return true;
}

template <typename Fn>
libliui_result guarded(Fn &&fn) {
    try {
        return fn();
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

float table_width(const libliui_ui_document_table_desc &desc) {
    if (table_stretch(desc)) {
        return desc.available_width;
    }
    float width = 0.0f;
    for (std::uint32_t c = 0; c < desc.column_count; ++c) {
        width += desc.column_widths[c];
    }
    return width;
}

struct TableGeometry {
    std::vector<std::uint32_t> row_spans;
    std::vector<std::uint32_t> column_spans;
    std::vector<std::uint8_t> covered;
};

bool build_table_geometry(const libliui_ui_document_table_desc &desc,
                          TableGeometry &geometry) {
    const std::size_t count =
        static_cast<std::size_t>(desc.row_count) * desc.column_count;
    geometry.row_spans.assign(count, 1);
    geometry.column_spans.assign(count, 1);
    geometry.covered.assign(count, 0);
    if (has_span_fields(&desc)) {
        for (std::size_t i = 0; i < count; ++i) {
            geometry.row_spans[i] =
                span_or_one(desc.cell_row_spans, i);
            geometry.column_spans[i] =
                span_or_one(desc.cell_column_spans, i);
        }
    }
    for (std::uint32_t r = 0; r < desc.row_count; ++r) {
        for (std::uint32_t c = 0; c < desc.column_count; ++c) {
            const std::size_t index =
                static_cast<std::size_t>(r) * desc.column_count + c;
            if (geometry.covered[index] != 0) {
                continue;
            }
            const std::uint32_t rows = geometry.row_spans[index];
            const std::uint32_t columns = geometry.column_spans[index];
            for (std::uint32_t rr = r; rr < r + rows; ++rr) {
                for (std::uint32_t cc = c; cc < c + columns; ++cc) {
                    if (rr == r && cc == c) {
                        continue;
                    }
                    const std::size_t target =
                        static_cast<std::size_t>(rr) *
                            desc.column_count +
                        cc;
                    if (geometry.covered[target] != 0) {
                        return false;
                    }
                    geometry.covered[target] = 1;
                }
            }
        }
    }
    return true;
}

bool find_cell_origin(const TableGeometry &geometry,
                      std::uint32_t row_count,
                      std::uint32_t column_count, std::uint32_t row,
                      std::uint32_t column, std::uint32_t &out_row,
                      std::uint32_t &out_column) {
    for (std::uint32_t r = 0; r < row_count; ++r) {
        for (std::uint32_t c = 0; c < column_count; ++c) {
            const std::size_t index =
                static_cast<std::size_t>(r) * column_count + c;
            if (geometry.covered[index] != 0) {
                continue;
            }
            const std::uint32_t rows = geometry.row_spans[index];
            const std::uint32_t columns = geometry.column_spans[index];
            if (row >= r && row < r + rows && column >= c &&
                column < c + columns) {
                out_row = r;
                out_column = c;
                return true;
            }
        }
    }
    return false;
}

float span_width(const libliui_ui_document_table_desc &desc,
                 std::uint32_t column, std::uint32_t columns) {
    float width = 0.0f;
    for (std::uint32_t c = column; c < column + columns; ++c) {
        width += table_column_width(desc, c);
    }
    return width;
}

template <typename MeasureCell>
libliui_result measure_rows_impl(const libliui_ui_document_table_desc &desc,
                                 const TableGeometry &geometry,
                                 std::vector<float> &row_heights,
                                 MeasureCell &&measure_cell,
                                 std::uint64_t *out_line_count = nullptr) {
    const std::size_t count =
        static_cast<std::size_t>(desc.row_count) * desc.column_count;
    row_heights.assign(desc.row_count, min_row_height);
    std::vector<std::uint32_t> row_lines(desc.row_count, 0);
    std::vector<float> spanning_required(count, 0.0f);
    for (std::uint32_t r = 0; r < desc.row_count; ++r) {
        for (std::uint32_t c = 0; c < desc.column_count; ++c) {
            const std::size_t index =
                static_cast<std::size_t>(r) * desc.column_count + c;
            if (geometry.covered[index] != 0) {
                continue;
            }
            const std::uint32_t rows = geometry.row_spans[index];
            const std::uint32_t columns = geometry.column_spans[index];
            const float width =
                span_width(desc, c, columns) - desc.pad_x * 2.0f;
            libliui_ui_document_layout cell_layout{};
            cell_layout.struct_size = sizeof(cell_layout);
            const libliui_result result =
                measure_cell(&desc.cells[index], width, &cell_layout);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            row_lines[r] = std::max(row_lines[r], cell_layout.line_count);
            const float required = cell_layout.height + desc.pad_y * 2.0f;
            if (rows == 1) {
                row_heights[r] = std::max(row_heights[r], required);
            } else {
                spanning_required[index] = required;
            }
        }
    }
    for (std::uint32_t r = 0; r < desc.row_count; ++r) {
        for (std::uint32_t c = 0; c < desc.column_count; ++c) {
            const std::size_t index =
                static_cast<std::size_t>(r) * desc.column_count + c;
            if (geometry.covered[index] != 0 ||
                geometry.row_spans[index] == 1) {
                continue;
            }
            const float required = spanning_required[index];
            const std::uint32_t rows = geometry.row_spans[index];
            float current = 0.0f;
            for (std::uint32_t rr = r; rr < r + rows; ++rr) {
                current += row_heights[rr];
            }
            if (required > current) {
                row_heights[r + rows - 1] += required - current;
            }
        }
    }
    for (const float height : row_heights) {
        if (!std::isfinite(height)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    if (out_line_count != nullptr) {
        *out_line_count = 0;
        for (const std::uint32_t lines : row_lines) {
            *out_line_count += lines;
        }
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result measure_rows(const libliui_ui_canvas *canvas,
                            const libliui_ui_document_table_desc &desc,
                            const TableGeometry &geometry,
                            std::vector<float> &row_heights,
                            std::uint64_t *out_line_count = nullptr) {
    return measure_rows_impl(
        desc, geometry, row_heights,
        [&](const libliui_ui_document_desc *cell, float width,
            libliui_ui_document_layout *layout) {
            return libliui_ui_document_measure(canvas, cell, width, layout);
        },
        out_line_count);
}

libliui_result aligned_content_x(const libliui_ui_canvas *canvas,
                                 const libliui_ui_document_table_desc &desc,
                                 std::size_t index, float width,
                                 float &x) {
    const std::uint32_t alignment = table_alignment(desc, index);
    if (alignment != LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER &&
        alignment != LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT) {
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_document_layout layout{};
    layout.struct_size = sizeof(layout);
    const libliui_result result = libliui_ui_document_measure(
        canvas, &desc.cells[index], width, &layout);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float available = std::max(0.0f, width - layout.width);
    x += alignment == LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER
             ? available * 0.5f
             : available;
    return LIBLIUI_RESULT_OK;
}

libliui_result aligned_content_x_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_table_desc &desc, std::size_t index,
    float width, float &x) {
    const std::uint32_t alignment = table_alignment(desc, index);
    if (alignment != LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER &&
        alignment != LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT) {
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_document_layout layout{};
    layout.struct_size = sizeof(layout);
    const libliui_result result = libliui_ui_document_hit_tester_measure(
        tester, &desc.cells[index], width, &layout);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float available = std::max(0.0f, width - layout.width);
    x += alignment == LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER
             ? available * 0.5f
             : available;
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" libliui_result
libliui_ui_document_table_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_document_table_desc *desc,
    libliui_ui_document_table_layout *out_layout) {
    if (!valid_canvas(canvas) || !valid_table(desc) || out_layout == nullptr ||
        out_layout->struct_size < sizeof(*out_layout)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        TableGeometry geometry;
        if (!build_table_geometry(*desc, geometry)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::vector<float> row_heights;
        std::uint64_t line_count = 0;
        const libliui_result result = measure_rows(
            canvas, *desc, geometry, row_heights, &line_count);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        float height = 0.0f;
        for (const float row : row_heights) {
            height += row;
        }
        if (line_count > std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        out_layout->width = table_width(*desc);
        out_layout->height = height;
        out_layout->line_count = static_cast<std::uint32_t>(line_count);
        return LIBLIUI_RESULT_OK;
    });
}

namespace libliui::ui::detail {

libliui_result measure_document_table_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_table_desc *desc,
    libliui_ui_document_table_layout *out_layout) {
    if (tester == nullptr || !valid_table(desc) || out_layout == nullptr ||
        out_layout->struct_size < sizeof(*out_layout)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        TableGeometry geometry;
        if (!build_table_geometry(*desc, geometry)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::vector<float> row_heights;
        std::uint64_t line_count = 0;
        const libliui_result result = measure_rows_impl(
            *desc, geometry, row_heights,
            [&](const libliui_ui_document_desc *cell, float width,
                libliui_ui_document_layout *layout) {
                return libliui_ui_document_hit_tester_measure(
                    tester, cell, width, layout);
            },
            &line_count);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        float height = 0.0f;
        for (const float row : row_heights) {
            height += row;
        }
        if (line_count > std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        out_layout->width = table_width(*desc);
        out_layout->height = height;
        out_layout->line_count = static_cast<std::uint32_t>(line_count);
        return LIBLIUI_RESULT_OK;
    });
}

libliui_result document_table_link_at_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_table_desc *desc, float x, float y,
    bool *out_hit, const char **out_link, std::uint32_t *out_link_length) {
    if (tester == nullptr || !valid_table(desc) || out_hit == nullptr ||
        out_link == nullptr || out_link_length == nullptr ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_link = nullptr;
    *out_link_length = 0;
    return guarded([&] {
        TableGeometry geometry;
        if (!build_table_geometry(*desc, geometry)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::vector<float> row_heights;
        const libliui_result result = measure_rows_impl(
            *desc, geometry, row_heights,
            [&](const libliui_ui_document_desc *cell, float width,
                libliui_ui_document_layout *layout) {
                return libliui_ui_document_hit_tester_measure(
                    tester, cell, width, layout);
            });
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        std::vector<float> row_prefix(desc->row_count + 1, 0.0f);
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            row_prefix[r + 1] = row_prefix[r] + row_heights[r];
        }
        std::vector<float> column_prefix(desc->column_count + 1, 0.0f);
        for (std::uint32_t c = 0; c < desc->column_count; ++c) {
            column_prefix[c + 1] =
                column_prefix[c] + table_column_width(*desc, c);
        }
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const std::size_t index =
                    static_cast<std::size_t>(r) * desc->column_count + c;
                if (geometry.covered[index] != 0) {
                    continue;
                }
                const std::uint32_t rows = geometry.row_spans[index];
                const std::uint32_t columns = geometry.column_spans[index];
                const float x0 = column_prefix[c];
                const float y0 = row_prefix[r];
                const float width = column_prefix[c + columns] - x0;
                const float height = row_prefix[r + rows] - y0;
                if (x < x0 || x >= x0 + width || y < y0 ||
                    y >= y0 + height) {
                    continue;
                }
                if (desc->cell_links != nullptr &&
                    desc->cell_link_lengths != nullptr &&
                    desc->cell_link_lengths[index] != 0) {
                    *out_hit = true;
                    *out_link = desc->cell_links[index];
                    *out_link_length = desc->cell_link_lengths[index];
                    return LIBLIUI_RESULT_OK;
                }
                float content_x = x0 + desc->pad_x;
                const libliui_result aligned = aligned_content_x_offscreen(
                    tester, *desc, index, width - desc->pad_x * 2.0f,
                    content_x);
                if (aligned != LIBLIUI_RESULT_OK) {
                    return aligned;
                }
                return libliui_ui_document_hit_tester_link_at(
                    tester, &desc->cells[index],
                    width - desc->pad_x * 2.0f, x - content_x,
                    y - y0 - desc->pad_y, out_hit, out_link,
                    out_link_length);
            }
        }
        return LIBLIUI_RESULT_OK;
    });
}

} // namespace libliui::ui::detail

extern "C" libliui_result
libliui_ui_document_table_cell_neighbor(
    const libliui_ui_document_table_desc *desc, std::uint32_t row,
    std::uint32_t column, std::uint32_t direction, bool *out_hit,
    std::uint32_t *out_row, std::uint32_t *out_column) {
    if (!valid_table(desc) || out_hit == nullptr || out_row == nullptr ||
        out_column == nullptr || direction > 3) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_row = 0;
    *out_column = 0;
    if (row >= desc->row_count || column >= desc->column_count) {
        return LIBLIUI_RESULT_OK;
    }
    return guarded([&] {
        TableGeometry geometry;
        if (!build_table_geometry(*desc, geometry)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::uint32_t origin_row = 0;
        std::uint32_t origin_column = 0;
        if (!find_cell_origin(geometry, desc->row_count,
                              desc->column_count, row, column,
                              origin_row, origin_column)) {
            return LIBLIUI_RESULT_OK;
        }
        const std::size_t index =
            static_cast<std::size_t>(origin_row) *
                desc->column_count +
            origin_column;
        const std::uint32_t rows = geometry.row_spans[index];
        const std::uint32_t columns = geometry.column_spans[index];
        std::uint32_t target_row = origin_row;
        std::uint32_t target_column = origin_column;
        if (direction == LIBLIUI_UI_DOCUMENT_TABLE_MOVE_UP) {
            if (origin_row == 0) {
                return LIBLIUI_RESULT_OK;
            }
            target_row = origin_row - 1;
        } else if (direction == LIBLIUI_UI_DOCUMENT_TABLE_MOVE_DOWN) {
            if (origin_row + rows >= desc->row_count) {
                return LIBLIUI_RESULT_OK;
            }
            target_row = origin_row + rows;
        } else if (direction == LIBLIUI_UI_DOCUMENT_TABLE_MOVE_LEFT) {
            if (origin_column == 0) {
                return LIBLIUI_RESULT_OK;
            }
            target_column = origin_column - 1;
        } else {
            if (origin_column + columns >= desc->column_count) {
                return LIBLIUI_RESULT_OK;
            }
            target_column = origin_column + columns;
        }
        if (!find_cell_origin(geometry, desc->row_count,
                              desc->column_count, target_row,
                              target_column, origin_row,
                              origin_column)) {
            return LIBLIUI_RESULT_OK;
        }
        *out_hit = true;
        *out_row = origin_row;
        *out_column = origin_column;
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_table_draw(const libliui_ui_canvas *canvas,
                               const libliui_ui_document_table_desc *desc,
                               libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_table(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        TableGeometry geometry;
        if (!build_table_geometry(*desc, geometry)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::vector<float> row_heights;
        libliui_result result =
            measure_rows(canvas, *desc, geometry, row_heights);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        std::vector<float> row_prefix(desc->row_count + 1, rect.y);
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            row_prefix[r + 1] = row_prefix[r] + row_heights[r];
        }
        std::vector<float> column_prefix(desc->column_count + 1, rect.x);
        for (std::uint32_t c = 0; c < desc->column_count; ++c) {
            column_prefix[c + 1] =
                column_prefix[c] + table_column_width(*desc, c);
        }
        result = libliui_core_canvas_push_clip(canvas->core, rect);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        // 表格视觉层次：8px 圆角外框内的表头底色 + 偶数数据行细斑马纹（兼容合并单元格与 selected 覆盖）。
        // 先画背景再画 selected HOVER 与文字、分隔线，保证选中态与文字永远在最上层。
        const float table_w = std::max(
            1.0f, column_prefix[desc->column_count] - column_prefix[0]);
        bool has_row_span = false;
        for (std::uint32_t r = 0; r < desc->row_count && !has_row_span; ++r) {
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const std::size_t idx =
                    static_cast<std::size_t>(r) * desc->column_count + c;
                if (geometry.covered[idx] == 0 &&
                    geometry.row_spans[idx] > 1) {
                    has_row_span = true;
                    break;
                }
            }
        }
        const auto fill_band = [&](float y, float h, bool round_top,
                                   bool round_bottom,
                                   const libliui_color &color) {
            if (h <= 0.0f) {
                return;
            }
            if (!round_top && !round_bottom) {
                (void)libliui_core_canvas_fill_rect(
                    canvas->core, libliui_rect{rect.x, y, table_w, h}, color,
                    0.0f);
                return;
            }
            (void)libliui_core_canvas_fill_rect(
                canvas->core, libliui_rect{rect.x, y, table_w, h}, color,
                8.0f);
            if (round_top && !round_bottom) {
                (void)libliui_core_canvas_fill_rect(
                    canvas->core,
                    libliui_rect{rect.x, y + h * 0.5f, table_w, h * 0.5f},
                    color, 0.0f);
            } else if (round_bottom && !round_top) {
                (void)libliui_core_canvas_fill_rect(
                    canvas->core,
                    libliui_rect{rect.x, y, table_w, h * 0.5f}, color, 0.0f);
            }
        };
        libliui_color header_bg{0.93f, 0.95f, 0.96f, 1.0f};
        (void)libliui_ui_theme_color(canvas->theme,
                                     LIBLIUI_UI_THEME_COLOR_FILL, &header_bg);
        // 斑马纹用 surface 与 fill 预混的不透明色（a=1）：避免半透明色在文档离屏/缓存合成中被多次累加导致逐行变亮。
        libliui_color surface_c{0.97f, 0.98f, 0.98f, 1.0f};
        (void)libliui_ui_theme_color(canvas->theme,
                                     LIBLIUI_UI_THEME_COLOR_SURFACE, &surface_c);
        libliui_color stripe_bg{};
        stripe_bg.r = surface_c.r * 0.55f + header_bg.r * 0.45f;
        stripe_bg.g = surface_c.g * 0.55f + header_bg.g * 0.45f;
        stripe_bg.b = surface_c.b * 0.55f + header_bg.b * 0.45f;
        stripe_bg.a = 1.0f;
        if (!has_row_span) {
            if (desc->row_count >= 1) {
                fill_band(row_prefix[0], row_prefix[1] - row_prefix[0], true,
                          desc->row_count == 1, header_bg);
            }
            for (std::uint32_t r = 2; r < desc->row_count; r += 2) {
                fill_band(row_prefix[r], row_prefix[r + 1] - row_prefix[r],
                          false, r + 1 == desc->row_count, stripe_bg);
            }
        } else {
            // 含纵向跨行合并时按实际非覆盖单元格画表头底色，避免跨行底色错位。
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                if (geometry.covered[c] != 0) continue;
                const std::uint32_t cs = geometry.column_spans[c];
                const float cw = column_prefix[c + cs] - column_prefix[c];
                (void)libliui_core_canvas_fill_rect(
                    canvas->core,
                    libliui_rect{column_prefix[c], row_prefix[0], cw,
                                 row_prefix[1] - row_prefix[0]},
                    header_bg, 0.0f);
            }
        }
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const std::size_t index =
                    static_cast<std::size_t>(r) * desc->column_count + c;
                if (geometry.covered[index] != 0) {
                    continue;
                }
                const std::uint32_t rows = geometry.row_spans[index];
                const std::uint32_t columns = geometry.column_spans[index];
                const float x = column_prefix[c];
                const float y = row_prefix[r];
                const float width = column_prefix[c + columns] - x;
                const float height = row_prefix[r + rows] - y;
                const libliui_rect cell{x, y, width, height};
                const bool selected =
                    desc->cell_flags != nullptr &&
                    (desc->cell_flags[index] &
                     LIBLIUI_UI_DOCUMENT_TABLE_CELL_SELECTED) != 0;
                if (selected) {
                    result = libliui_ui_canvas_fill(
                        canvas, cell, 0.0f, LIBLIUI_UI_THEME_COLOR_HOVER);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                }
                libliui_rect content{
                    x + desc->pad_x, y + desc->pad_y,
                    width - desc->pad_x * 2.0f,
                    height - desc->pad_y * 2.0f};
                if (desc->cells[index].block_count != 0 &&
                    content.width > 0.0f && content.height > 0.0f) {
                    result = aligned_content_x(canvas, *desc, index,
                                               content.width, content.x);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                    result = libliui_ui_document_draw(
                        canvas, &desc->cells[index], content);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                }
            }
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
        }
        if (result == LIBLIUI_RESULT_OK) {
            std::vector<std::uint8_t> blocked(
                static_cast<std::size_t>(desc->row_count) *
                    desc->column_count,
                0);
            for (std::uint32_t r = 0; r < desc->row_count; ++r) {
                for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                    const std::size_t index =
                        static_cast<std::size_t>(r) * desc->column_count +
                        c;
                    if (geometry.covered[index] != 0) {
                        continue;
                    }
                    const std::uint32_t rows = geometry.row_spans[index];
                    const std::uint32_t columns =
                        geometry.column_spans[index];
                    for (std::uint32_t rr = r; rr + 1 < r + rows; ++rr) {
                        for (std::uint32_t cc = c; cc < c + columns;
                             ++cc) {
                            blocked[static_cast<std::size_t>(rr) *
                                        desc->column_count +
                                    cc] = 1;
                        }
                    }
                }
            }
            for (std::uint32_t r = 0; r < desc->row_count; ++r) {
                const float y = row_prefix[r + 1] - 1.0f;
                std::uint32_t c = 0;
                while (c < desc->column_count) {
                    if (blocked[static_cast<std::size_t>(r) *
                                    desc->column_count +
                                c] != 0) {
                        ++c;
                        continue;
                    }
                    const std::uint32_t start = c;
                    while (c < desc->column_count &&
                           blocked[static_cast<std::size_t>(r) *
                                       desc->column_count +
                                   c] == 0) {
                        ++c;
                    }
                    result = libliui_ui_canvas_draw_separator(
                        canvas,
                        libliui_rect{column_prefix[start], y,
                                     column_prefix[c] -
                                         column_prefix[start],
                                     1.0f});
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                }
                if (result != LIBLIUI_RESULT_OK) {
                    break;
                }
            }
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_ui_canvas_stroke(
                canvas,
                libliui_rect{rect.x, rect.y, table_w,
                             std::max(1.0f, row_prefix[desc->row_count] - rect.y)},
                8.0f, 1.0f, LIBLIUI_UI_THEME_COLOR_LINE);
        }
        const libliui_result popped =
            libliui_core_canvas_pop_clip(canvas->core);
        return result != LIBLIUI_RESULT_OK ? result : popped;
    });
}

extern "C" libliui_result
libliui_ui_document_table_link_at(
    const libliui_ui_canvas *canvas,
    const libliui_ui_document_table_desc *desc, float x, float y,
    bool *out_hit, const char **out_link, std::uint32_t *out_link_length) {
    if (!valid_canvas(canvas) || !valid_table(desc) || out_hit == nullptr ||
        out_link == nullptr || out_link_length == nullptr ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_link = nullptr;
    *out_link_length = 0;
    return guarded([&] {
        TableGeometry geometry;
        if (!build_table_geometry(*desc, geometry)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::vector<float> row_heights;
        const libliui_result result =
            measure_rows(canvas, *desc, geometry, row_heights);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        std::vector<float> row_prefix(desc->row_count + 1, 0.0f);
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            row_prefix[r + 1] = row_prefix[r] + row_heights[r];
        }
        std::vector<float> column_prefix(desc->column_count + 1, 0.0f);
        for (std::uint32_t c = 0; c < desc->column_count; ++c) {
            column_prefix[c + 1] =
                column_prefix[c] + table_column_width(*desc, c);
        }
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const std::size_t index =
                    static_cast<std::size_t>(r) * desc->column_count + c;
                if (geometry.covered[index] != 0) {
                    continue;
                }
                const std::uint32_t rows = geometry.row_spans[index];
                const std::uint32_t columns =
                    geometry.column_spans[index];
                const float x0 = column_prefix[c];
                const float y0 = row_prefix[r];
                const float width =
                    column_prefix[c + columns] - x0;
                const float height =
                    row_prefix[r + rows] - y0;
                if (x < x0 || x >= x0 + width || y < y0 ||
                    y >= y0 + height) {
                    continue;
                }
                if (desc->cell_links != nullptr &&
                    desc->cell_link_lengths != nullptr &&
                    desc->cell_link_lengths[index] != 0) {
                    *out_hit = true;
                    *out_link = desc->cell_links[index];
                    *out_link_length = desc->cell_link_lengths[index];
                    return LIBLIUI_RESULT_OK;
                }
                float content_x = x0 + desc->pad_x;
                const libliui_result aligned = aligned_content_x(
                    canvas, *desc, index, width - desc->pad_x * 2.0f,
                    content_x);
                if (aligned != LIBLIUI_RESULT_OK) {
                    return aligned;
                }
                return libliui_ui_document_link_at(
                    canvas, &desc->cells[index],
                    width - desc->pad_x * 2.0f,
                    x - content_x, y - y0 - desc->pad_y,
                    out_hit, out_link, out_link_length);
            }
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_table_cell_at(const libliui_ui_canvas *canvas,
                                  const libliui_ui_document_table_desc *desc,
                                  float x, float y, bool *out_hit,
                                  std::uint32_t *out_row,
                                  std::uint32_t *out_column) {
    if (!valid_canvas(canvas) || !valid_table(desc) || out_hit == nullptr ||
        out_row == nullptr || out_column == nullptr || !std::isfinite(x) ||
        !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_row = 0;
    *out_column = 0;
    return guarded([&] {
        TableGeometry geometry;
        if (!build_table_geometry(*desc, geometry)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::vector<float> row_heights;
        const libliui_result result =
            measure_rows(canvas, *desc, geometry, row_heights);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        std::vector<float> row_prefix(desc->row_count + 1, 0.0f);
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            row_prefix[r + 1] = row_prefix[r] + row_heights[r];
        }
        std::vector<float> column_prefix(desc->column_count + 1, 0.0f);
        for (std::uint32_t c = 0; c < desc->column_count; ++c) {
            column_prefix[c + 1] =
                column_prefix[c] + table_column_width(*desc, c);
        }
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const std::size_t index =
                    static_cast<std::size_t>(r) * desc->column_count + c;
                if (geometry.covered[index] != 0) {
                    continue;
                }
                const std::uint32_t rows = geometry.row_spans[index];
                const std::uint32_t columns =
                    geometry.column_spans[index];
                if (x >= column_prefix[c] &&
                    x < column_prefix[c + columns] &&
                    y >= row_prefix[r] &&
                    y < row_prefix[r + rows]) {
                    *out_hit = true;
                    *out_row = r;
                    *out_column = c;
                    return LIBLIUI_RESULT_OK;
                }
            }
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_table_cell_rect(const libliui_ui_canvas *canvas,
                                    const libliui_ui_document_table_desc *desc,
                                    std::uint32_t row,
                                    std::uint32_t column, bool *out_hit,
                                    libliui_rect *out_rect,
                                    std::uint32_t *out_origin_row,
                                    std::uint32_t *out_origin_column) {
    if (!valid_canvas(canvas) || !valid_table(desc) || out_hit == nullptr ||
        out_rect == nullptr || out_origin_row == nullptr ||
        out_origin_column == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_rect = libliui_rect{0.0f, 0.0f, 0.0f, 0.0f};
    *out_origin_row = 0;
    *out_origin_column = 0;
    return guarded([&] {
        if (row >= desc->row_count || column >= desc->column_count) {
            return LIBLIUI_RESULT_OK;
        }
        TableGeometry geometry;
        if (!build_table_geometry(*desc, geometry)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::vector<float> row_heights;
        const libliui_result result =
            measure_rows(canvas, *desc, geometry, row_heights);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        std::vector<float> row_prefix(desc->row_count + 1, 0.0f);
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            row_prefix[r + 1] = row_prefix[r] + row_heights[r];
        }
        std::vector<float> column_prefix(desc->column_count + 1, 0.0f);
        for (std::uint32_t c = 0; c < desc->column_count; ++c) {
            column_prefix[c + 1] =
                column_prefix[c] + table_column_width(*desc, c);
        }
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const std::size_t index =
                    static_cast<std::size_t>(r) * desc->column_count + c;
                if (geometry.covered[index] != 0) {
                    continue;
                }
                const std::uint32_t rows = geometry.row_spans[index];
                const std::uint32_t columns =
                    geometry.column_spans[index];
                if (row < r || row >= r + rows || column < c ||
                    column >= c + columns) {
                    continue;
                }
                *out_hit = true;
                *out_origin_row = r;
                *out_origin_column = c;
                *out_rect = libliui_rect{
                    column_prefix[c], row_prefix[r],
                    column_prefix[c + columns] - column_prefix[c],
                    row_prefix[r + rows] - row_prefix[r]};
                return LIBLIUI_RESULT_OK;
            }
        }
        return LIBLIUI_RESULT_OK;
    });
}
