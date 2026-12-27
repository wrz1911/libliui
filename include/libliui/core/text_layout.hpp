#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/core/text_layout.h"

namespace libliui::core {

struct TextRun {
    std::string_view text;
    TextStyle style;
    std::uint32_t tag = 0;
};

struct TextLayout {
    float width = 0.0f;
    float height = 0.0f;
    std::uint32_t line_count = 0;
};

struct TextLine {
    core::Rect rect;
    float baseline = 0.0f;
    std::uint32_t begin_byte = 0;
    std::uint32_t end_byte = 0;
};

enum class TextAffinity : std::uint32_t {
    next = LIBLIUI_CORE_TEXT_AFFINITY_NEXT,
    previous = LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS,
};

struct TextCaret {
    core::Rect rect;
    std::uint32_t line = 0;
};

struct TextHit {
    bool hit = false;
    std::uint32_t tag = 0;
};

struct TextPosition {
    bool hit = false;
    std::uint32_t byte_offset = 0;
};

namespace detail {

inline std::expected<std::vector<libliui_core_text_run>, Error>
public_text_runs(std::span<const TextRun> runs) {
    std::vector<libliui_core_text_run> result;
    result.reserve(runs.size());
    for (const TextRun &run : runs) {
        if (run.text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_text_run public_run{};
        public_run.struct_size = sizeof(public_run);
        public_run.utf8 = run.text.empty() ? nullptr : run.text.data();
        public_run.utf8_length =
            static_cast<std::uint32_t>(run.text.size());
        public_run.style = public_text_style(run.style);
        public_run.tag = run.tag;
        result.push_back(public_run);
    }
    return result;
}

} // namespace detail

inline std::expected<TextLayout, Error>
measure_text_runs(const Canvas &canvas, std::span<const TextRun> runs,
                  float max_width) {
    auto public_runs = detail::public_text_runs(runs);
    if (!public_runs) {
        return std::unexpected(public_runs.error());
    }
    libliui_core_text_layout layout{};
    layout.struct_size = sizeof(layout);
    const libliui_result result = libliui_core_canvas_measure_text_runs(
        canvas.native_handle(), public_runs->data(),
        static_cast<std::uint32_t>(public_runs->size()), max_width, &layout);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TextLayout{layout.width, layout.height, layout.line_count};
}

inline std::expected<TextLayout, Error>
draw_text_runs(const Canvas &canvas, float x, float y,
               std::span<const TextRun> runs, float max_width) {
    auto public_runs = detail::public_text_runs(runs);
    if (!public_runs) {
        return std::unexpected(public_runs.error());
    }
    libliui_core_text_layout layout{};
    layout.struct_size = sizeof(layout);
    const libliui_result result = libliui_core_canvas_draw_text_runs(
        canvas.native_handle(), x, y, public_runs->data(),
        static_cast<std::uint32_t>(public_runs->size()), max_width, &layout);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TextLayout{layout.width, layout.height, layout.line_count};
}

struct TextCell {
    std::string_view text;
    TextStyle style;
    std::uint32_t column = 0;
    std::uint32_t row = 0;
    std::uint32_t span = 1;
};

inline std::expected<void, Error>
draw_text_cells(const Canvas &canvas, float x, float y, float cell_width,
                float cell_height, std::span<const TextCell> cells) {
    if (cells.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    std::vector<libliui_core_text_cell> public_cells;
    public_cells.reserve(cells.size());
    for (const TextCell &cell : cells) {
        if (cell.text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_text_cell item{};
        item.struct_size = sizeof(item);
        item.utf8 = cell.text.empty() ? nullptr : cell.text.data();
        item.utf8_length = static_cast<std::uint32_t>(cell.text.size());
        item.column = cell.column;
        item.row = cell.row;
        item.span = cell.span;
        item.style = detail::public_text_style(cell.style);
        public_cells.push_back(item);
    }
    const libliui_result result = libliui_core_canvas_draw_text_cells(
        canvas.native_handle(), x, y, cell_width, cell_height,
        public_cells.data(),
        static_cast<std::uint32_t>(public_cells.size()));
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return {};
}

inline std::expected<TextHit, Error>
hit_test_text_runs(const Canvas &canvas, std::span<const TextRun> runs,
                   float max_width, float x, float y) {
    auto public_runs = detail::public_text_runs(runs);
    if (!public_runs) {
        return std::unexpected(public_runs.error());
    }
    bool hit = false;
    std::uint32_t tag = 0;
    const libliui_result result = libliui_core_canvas_hit_test_text_runs(
        canvas.native_handle(), public_runs->data(),
        static_cast<std::uint32_t>(public_runs->size()), max_width, x, y, &hit,
        &tag);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TextHit{hit, tag};
}

inline std::expected<TextCaret, Error>
text_caret_at(const Canvas &canvas, std::span<const TextRun> runs,
              float max_width, std::uint32_t byte_offset,
              TextAffinity affinity = TextAffinity::next) {
    auto public_runs = detail::public_text_runs(runs);
    if (!public_runs) {
        return std::unexpected(public_runs.error());
    }
    libliui_core_text_caret_info caret{};
    caret.struct_size = sizeof(caret);
    const libliui_result result = libliui_core_canvas_text_runs_caret(
        canvas.native_handle(), public_runs->data(),
        static_cast<std::uint32_t>(public_runs->size()), max_width,
        byte_offset, static_cast<std::uint32_t>(affinity), &caret);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TextCaret{
        core::Rect{caret.rect.x, caret.rect.y, caret.rect.width,
                   caret.rect.height},
        caret.line};
}

inline std::expected<TextPosition, Error>
text_position_at(const Canvas &canvas, std::span<const TextRun> runs,
                 float max_width, float x, float y) {
    auto public_runs = detail::public_text_runs(runs);
    if (!public_runs) {
        return std::unexpected(public_runs.error());
    }
    bool hit = false;
    std::uint32_t byte_offset = 0;
    const libliui_result result = libliui_core_canvas_text_runs_position(
        canvas.native_handle(), public_runs->data(),
        static_cast<std::uint32_t>(public_runs->size()), max_width, x, y, &hit,
        &byte_offset);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TextPosition{hit, byte_offset};
}

inline std::expected<std::vector<core::Rect>, Error>
text_selection_rects(const Canvas &canvas, std::span<const TextRun> runs,
                     float max_width, std::uint32_t start_byte,
                     std::uint32_t end_byte) {
    auto public_runs = detail::public_text_runs(runs);
    if (!public_runs) {
        return std::unexpected(public_runs.error());
    }
    std::vector<core::Rect> rects;
    const libliui_result result = libliui_core_canvas_text_runs_selection(
        canvas.native_handle(), public_runs->data(),
        static_cast<std::uint32_t>(public_runs->size()), max_width, start_byte,
        end_byte,
        [](void *userdata, libliui_rect rect) {
            static_cast<std::vector<core::Rect> *>(userdata)->push_back(
                core::Rect{rect.x, rect.y, rect.width, rect.height});
        },
        &rects);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return rects;
}

inline std::expected<std::vector<TextLine>, Error>
text_lines(const Canvas &canvas, std::span<const TextRun> runs,
           float max_width) {
    auto public_runs = detail::public_text_runs(runs);
    if (!public_runs) {
        return std::unexpected(public_runs.error());
    }
    std::vector<TextLine> lines;
    const libliui_result result = libliui_core_canvas_text_runs_lines(
        canvas.native_handle(), public_runs->data(),
        static_cast<std::uint32_t>(public_runs->size()), max_width,
        [](void *userdata, const libliui_core_text_line *line) {
            static_cast<std::vector<TextLine> *>(userdata)->push_back(
                TextLine{
                    core::Rect{line->rect.x, line->rect.y,
                               line->rect.width, line->rect.height},
                    line->baseline,
                    line->begin_byte,
                    line->end_byte,
                });
        },
        &lines);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return lines;
}

} // namespace libliui::core
