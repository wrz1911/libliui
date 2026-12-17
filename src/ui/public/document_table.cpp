#include "libliui/ui/document_table.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <new>
#include <vector>

namespace {

constexpr std::uint32_t known_cell_flags =
    LIBLIUI_UI_DOCUMENT_TABLE_CELL_SELECTED;
constexpr float min_row_height = 24.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_table(const libliui_ui_document_table_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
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
    for (std::uint32_t c = 0; c < desc->column_count; ++c) {
        if (!std::isfinite(desc->column_widths[c]) ||
            desc->column_widths[c] <= 0.0f ||
            desc->column_widths[c] <= desc->pad_x * 2.0f) {
            return false;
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
    float width = 0.0f;
    for (std::uint32_t c = 0; c < desc.column_count; ++c) {
        width += desc.column_widths[c];
    }
    return width;
}

libliui_result measure_rows(const libliui_ui_canvas *canvas,
                            const libliui_ui_document_table_desc &desc,
                            std::vector<float> &row_heights) {
    row_heights.clear();
    row_heights.reserve(desc.row_count);
    for (std::uint32_t r = 0; r < desc.row_count; ++r) {
        float height = min_row_height;
        for (std::uint32_t c = 0; c < desc.column_count; ++c) {
            const std::size_t index =
                static_cast<std::size_t>(r) * desc.column_count + c;
            libliui_ui_document_layout cell_layout{};
            cell_layout.struct_size = sizeof(cell_layout);
            const libliui_result result = libliui_ui_document_measure(
                canvas, &desc.cells[index],
                desc.column_widths[c] - desc.pad_x * 2.0f, &cell_layout);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            height = std::max(height, cell_layout.height + desc.pad_y * 2.0f);
        }
        if (!std::isfinite(height)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        row_heights.push_back(height);
    }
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
        std::vector<float> row_heights;
        const libliui_result result =
            measure_rows(canvas, *desc, row_heights);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        float height = 0.0f;
        for (const float row : row_heights) {
            height += row;
        }
        out_layout->width = table_width(*desc);
        out_layout->height = height;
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
        std::vector<float> row_heights;
        libliui_result result = measure_rows(canvas, *desc, row_heights);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = libliui_core_canvas_push_clip(canvas->core, rect);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        float y = rect.y;
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            float x = rect.x;
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const std::size_t index =
                    static_cast<std::size_t>(r) * desc->column_count + c;
                const float width = desc->column_widths[c];
                const float height = row_heights[r];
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
                const libliui_rect content{
                    x + desc->pad_x, y + desc->pad_y,
                    width - desc->pad_x * 2.0f,
                    height - desc->pad_y * 2.0f};
                if (desc->cells[index].block_count != 0 &&
                    content.width > 0.0f && content.height > 0.0f) {
                    result = libliui_ui_document_draw(
                        canvas, &desc->cells[index], content);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                }
                x += width;
            }
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
            result = libliui_ui_canvas_draw_separator(
                canvas,
                libliui_rect{rect.x, y + row_heights[r] - 1.0f,
                             table_width(*desc), 1.0f});
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
            y += row_heights[r];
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
        std::vector<float> row_heights;
        const libliui_result result =
            measure_rows(canvas, *desc, row_heights);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        float y0 = 0.0f;
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            if (y < y0 || y >= y0 + row_heights[r]) {
                y0 += row_heights[r];
                continue;
            }
            float x0 = 0.0f;
            for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                const float width = desc->column_widths[c];
                if (x >= x0 && x < x0 + width) {
                    const std::size_t index =
                        static_cast<std::size_t>(r) * desc->column_count + c;
                    if (desc->cell_links != nullptr &&
                        desc->cell_link_lengths[index] != 0) {
                        *out_hit = true;
                        *out_link = desc->cell_links[index];
                        *out_link_length = desc->cell_link_lengths[index];
                        return LIBLIUI_RESULT_OK;
                    }
                    return libliui_ui_document_link_at(
                        canvas, &desc->cells[index],
                        width - desc->pad_x * 2.0f,
                        x - x0 - desc->pad_x, y - y0 - desc->pad_y,
                        out_hit, out_link, out_link_length);
                }
                x0 += width;
            }
            return LIBLIUI_RESULT_OK;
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
        std::vector<float> row_heights;
        const libliui_result result =
            measure_rows(canvas, *desc, row_heights);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        float y0 = 0.0f;
        for (std::uint32_t r = 0; r < desc->row_count; ++r) {
            if (y >= y0 && y < y0 + row_heights[r]) {
                float x0 = 0.0f;
                for (std::uint32_t c = 0; c < desc->column_count; ++c) {
                    if (x >= x0 && x < x0 + desc->column_widths[c]) {
                        *out_hit = true;
                        *out_row = r;
                        *out_column = c;
                        return LIBLIUI_RESULT_OK;
                    }
                    x0 += desc->column_widths[c];
                }
                return LIBLIUI_RESULT_OK;
            }
            y0 += row_heights[r];
        }
        return LIBLIUI_RESULT_OK;
    });
}
