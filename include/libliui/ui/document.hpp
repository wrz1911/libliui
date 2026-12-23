#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/document.h"
#include "libliui/ui/document_table.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct DocumentRun {
    std::string_view text;
    TextRole role = TextRole::body;
    ThemeColor color = ThemeColor::text;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikethrough = false;
    bool mono = false;
    bool inline_code = false;
    std::string_view link;
};

struct DocumentBlock {
    std::span<const DocumentRun> runs;
    float spacing_before = 0.0f;
    float spacing_after = 0.0f;
    float indent = 0.0f;
    std::uint32_t style = 0; /* LIBLIUI_UI_DOCUMENT_BLOCK_* */
    float pad_x = 0.0f;
    float pad_y = 0.0f;
    const libliui_ui_document_table_desc *table = nullptr;
    const libliui_ui_document_image *image = nullptr;
};

struct DocumentDesc {
    std::span<const DocumentBlock> blocks;
};

struct DocumentLayout {
    float width = 0.0f;
    float height = 0.0f;
    std::uint32_t line_count = 0;
};

struct DocumentLink {
    bool hit = false;
    std::string_view link;
};

struct DocumentPosition {
    bool hit = false;
    std::uint32_t block = 0;
    std::uint32_t byte_offset = 0;
};

struct DocumentSelection {
    std::uint32_t start_block = 0;
    std::uint32_t start_byte = 0;
    std::uint32_t end_block = 0;
    std::uint32_t end_byte = 0;
};

/*
 * Small builder for public DocumentDesc values. add() borrows caller text for
 * as long as the builder or a made descriptor uses it; add_owned() keeps a
 * copy for dynamically generated text. make() returns spans into this builder
 * and the supplied blocks vector: both must stay alive and unmodified while
 * the descriptor is used. Lines are split on '\n'; each line becomes its own
 * single-run block.
 */
class DocumentBuilder {
public:
    struct Paragraph {
        std::size_t run = 0;
        std::size_t run_count = 1;
        float spacing_before = 0.0f;
        float spacing_after = 0.0f;
        float indent = 0.0f;
        std::uint32_t style = 0; /* LIBLIUI_UI_DOCUMENT_BLOCK_* */
        float pad_x = 0.0f;
        float pad_y = 0.0f;
        const libliui_ui_document_table_desc *table = nullptr;
    const libliui_ui_document_image *image = nullptr;
    };

    void add(std::string_view text, TextRole role, ThemeColor color,
             float before = 0.0f, float after = 0.0f,
             float indent = 0.0f, std::uint32_t style = 0,
             float pad_x = 0.0f, float pad_y = 0.0f) {
        std::size_t start = 0;
        for (;;) {
            const std::size_t end = text.find('\n', start);
            const std::string_view line =
                text.substr(start, end == std::string_view::npos
                                       ? std::string_view::npos
                                       : end - start);
            DocumentRun run;
            run.text = line;
            run.role = role;
            run.color = color;
            runs_.push_back(run);
            paragraphs_.push_back(Paragraph{runs_.size() - 1, 1, before,
                                            after, indent, style, pad_x,
                                            pad_y});
            before = 0.0f;
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1;
        }
    }

    void add_owned(std::string text, TextRole role, ThemeColor color,
                   float before = 0.0f, float after = 0.0f,
                   float indent = 0.0f, std::uint32_t style = 0,
                   float pad_x = 0.0f, float pad_y = 0.0f) {
        owned_text_.push_back(std::move(text));
        add(owned_text_.back(), role, color, before, after, indent, style,
            pad_x, pad_y);
    }

    // One paragraph made of several styled runs (bold spans, inline code,
    // links ...). The run text is borrowed and must outlive the descriptor.
    void add_runs(std::vector<DocumentRun> runs, float before = 0.0f,
                  float after = 0.0f, float indent = 0.0f,
                  std::uint32_t style = 0, float pad_x = 0.0f,
                  float pad_y = 0.0f) {
        if (runs.empty()) {
            return;
        }
        const std::size_t first = runs_.size();
        const std::size_t count = runs.size();
        runs_.insert(runs_.end(), runs.begin(), runs.end());
        paragraphs_.push_back(Paragraph{first, count, before, after,
                                        indent, style, pad_x, pad_y});
    }

    // Same as add_runs(), but every run's text (and link) is copied into the
    // builder-owned storage first, so callers may pass views into temporaries.
    void add_owned_runs(std::vector<DocumentRun> runs,
                        float before = 0.0f, float after = 0.0f,
                        float indent = 0.0f, std::uint32_t style = 0,
                        float pad_x = 0.0f, float pad_y = 0.0f) {
        std::vector<DocumentRun> owned;
        owned.reserve(runs.size());
        for (DocumentRun &run : runs) {
            if (run.text.empty() && run.link.empty()) {
                continue;
            }
            if (!run.text.empty()) {
                owned_text_.push_back(std::string(run.text));
                run.text = owned_text_.back();
            }
            if (!run.link.empty()) {
                owned_text_.push_back(std::string(run.link));
                run.link = owned_text_.back();
            }
            owned.push_back(run);
        }
        if (owned.empty()) {
            return;
        }
        const std::size_t first = runs_.size();
        const std::size_t count = owned.size();
        runs_.insert(runs_.end(), owned.begin(), owned.end());
        paragraphs_.push_back(Paragraph{first, count, before, after,
                                        indent, style, pad_x, pad_y});
    }

    // Adds a TABLE block and deep-copies the descriptor, cells, text and links.
    // This is intended for parser callbacks whose source descriptors are
    // borrowed only for the duration of the callback.
    void add_owned_table(const libliui_ui_document_table_desc &table,
                         float before = 0.0f, float after = 0.0f,
                         float indent = 0.0f) {
        auto owned = copy_table(table);
        if (!owned) {
            return;
        }
        const libliui_ui_document_table_desc *descriptor = &owned->desc;
        owned_tables_.push_back(std::move(owned));
        paragraphs_.push_back(Paragraph{
            runs_.size(), 0, before, after, indent,
            LIBLIUI_UI_DOCUMENT_BLOCK_TABLE, 0.0f, 0.0f, descriptor});
    }

    // Adds an IMAGE block and copies its source/alt/link strings.
    void add_owned_image(const libliui_ui_document_image &image,
                         float before = 0.0f, float after = 0.0f,
                         float indent = 0.0f) {
        auto owned = copy_image(image);
        if (!owned) {
            return;
        }
        const libliui_ui_document_image *descriptor = &owned->desc;
        owned_images_.push_back(std::move(owned));
        paragraphs_.push_back(Paragraph{
            runs_.size(), 0, before, after, indent,
            LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE, 0.0f, 0.0f, nullptr, descriptor});
    }

    // A block without text runs, e.g. LIBLIUI_UI_DOCUMENT_BLOCK_RULE.
    void add_empty_block(std::uint32_t style, float before = 0.0f,
                         float after = 0.0f, float indent = 0.0f) {
        paragraphs_.push_back(Paragraph{runs_.size(), 0, before, after,
                                        indent, style, 0.0f, 0.0f});
    }

    [[nodiscard]] DocumentDesc make(
        std::vector<DocumentBlock> &blocks) const {
        blocks.clear();
        blocks.reserve(paragraphs_.size());
        for (const Paragraph &paragraph : paragraphs_) {
            blocks.push_back(DocumentBlock{
                .runs = paragraph.run_count == 0
                            ? std::span<const DocumentRun>{}
                            : std::span<const DocumentRun>(
                                  runs_.data() + paragraph.run,
                                  paragraph.run_count),
                .spacing_before = paragraph.spacing_before,
                .spacing_after = paragraph.spacing_after,
                .indent = paragraph.indent,
                .style = paragraph.style,
                .pad_x = paragraph.pad_x,
                .pad_y = paragraph.pad_y,
                .table = paragraph.table,
                .image = paragraph.image,
            });
        }
        return DocumentDesc{.blocks = blocks};
    }

    void clear() noexcept {
        runs_.clear();
        paragraphs_.clear();
        owned_text_.clear();
        owned_tables_.clear();
        owned_images_.clear();
    }

    [[nodiscard]] bool empty() const noexcept {
        return paragraphs_.empty();
    }

    [[nodiscard]] std::size_t paragraph_count() const noexcept {
        return paragraphs_.size();
    }

    [[nodiscard]] const std::vector<Paragraph> &
    paragraphs() const noexcept {
        return paragraphs_;
    }

    [[nodiscard]] const std::vector<DocumentRun> &
    runs() const noexcept {
        return runs_;
    }

private:
    struct OwnedCell {
        std::vector<libliui_ui_document_block> blocks;
        std::vector<std::vector<libliui_ui_document_run>> runs;
    };

    struct OwnedImage;

    struct OwnedTable {
        libliui_ui_document_table_desc desc{};
        std::vector<float> widths;
        std::vector<std::uint32_t> flags;
        std::vector<const char *> links;
        std::vector<std::uint32_t> link_lengths;
        std::vector<std::uint32_t> row_spans;
        std::vector<std::uint32_t> column_spans;
        std::vector<std::uint32_t> alignments;
        std::vector<libliui_ui_document_desc> cells;
        std::vector<OwnedCell> storage;
        std::deque<std::string> strings;
        std::vector<std::unique_ptr<OwnedTable>> nested;
        std::vector<std::unique_ptr<OwnedImage>> images;
    };

    struct OwnedImage {
        libliui_ui_document_image desc{};
        std::deque<std::string> strings;
    };

    static std::unique_ptr<OwnedImage>
    copy_image(const libliui_ui_document_image &source) {
        if ((source.source_length != 0 && source.source == nullptr) ||
            (source.alt_length != 0 && source.alt == nullptr) ||
            (source.link_length != 0 && source.link == nullptr)) {
            return nullptr;
        }
        auto out = std::make_unique<OwnedImage>();
        out->desc = source;
        out->desc.struct_size = sizeof(out->desc);
        if (source.source_length != 0) {
            out->strings.emplace_back(source.source, source.source_length);
            out->desc.source = out->strings.back().data();
        }
        if (source.alt_length != 0) {
            out->strings.emplace_back(source.alt, source.alt_length);
            out->desc.alt = out->strings.back().data();
        }
        if (source.link_length != 0) {
            out->strings.emplace_back(source.link, source.link_length);
            out->desc.link = out->strings.back().data();
        }
        return out;
    }

    static bool has_table_field(
        const libliui_ui_document_table_desc &desc, std::size_t offset,
        std::size_t size) noexcept {
        return desc.struct_size >= offset + size;
    }

    static const char *copy_string(const char *data, std::uint32_t length,
                                   OwnedTable &owner) {
        if (length == 0) {
            return nullptr;
        }
        owner.strings.emplace_back(data, length);
        return owner.strings.back().data();
    }

    static bool copy_document(const libliui_ui_document_desc &source,
                              OwnedCell &out, OwnedTable &owner) {
        if ((source.block_count != 0 && source.blocks == nullptr) ||
            source.block_count > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        out.blocks.resize(source.block_count);
        out.runs.resize(source.block_count);
        for (std::uint32_t b = 0; b < source.block_count; ++b) {
            const libliui_ui_document_block &input = source.blocks[b];
            if ((input.run_count != 0 && input.runs == nullptr)) {
                return false;
            }
            libliui_ui_document_block &block = out.blocks[b];
            block = input;
            block.struct_size = sizeof(block);
            out.runs[b].resize(input.run_count);
            for (std::uint32_t r = 0; r < input.run_count; ++r) {
                const libliui_ui_document_run &source_run = input.runs[r];
                if ((source_run.utf8_length != 0 &&
                     source_run.utf8 == nullptr) ||
                    (source_run.link_length != 0 &&
                     source_run.link == nullptr)) {
                    return false;
                }
                libliui_ui_document_run &run = out.runs[b][r];
                run = source_run;
                run.struct_size = sizeof(run);
                run.utf8 = copy_string(source_run.utf8,
                                       source_run.utf8_length, owner);
                run.link = copy_string(source_run.link,
                                       source_run.link_length, owner);
            }
            block.runs = out.runs[b].empty() ? nullptr : out.runs[b].data();
            block.table = nullptr;
            block.image = nullptr;
            if (input.struct_size >=
                    offsetof(libliui_ui_document_block, table) +
                        sizeof(input.table) &&
                input.table != nullptr) {
                auto nested = copy_table(*input.table);
                if (!nested) {
                    return false;
                }
                block.table = &nested->desc;
                owner.nested.push_back(std::move(nested));
            }
            if (input.struct_size >=
                    offsetof(libliui_ui_document_block, image) +
                        sizeof(input.image) &&
                input.image != nullptr) {
                auto image = copy_image(*input.image);
                if (!image) {
                    return false;
                }
                block.image = &image->desc;
                owner.images.push_back(std::move(image));
            }
        }
        return true;
    }

    static std::unique_ptr<OwnedTable>
    copy_table(const libliui_ui_document_table_desc &source) {
        if (source.row_count == 0 || source.column_count == 0 ||
            source.cells == nullptr || source.column_widths == nullptr ||
            (source.cell_links == nullptr) !=
                (source.cell_link_lengths == nullptr)) {
            return nullptr;
        }
        const std::size_t count =
            static_cast<std::size_t>(source.row_count) * source.column_count;
        if (source.column_count != 0 &&
            count / source.column_count != source.row_count) {
            return nullptr;
        }
        auto out = std::make_unique<OwnedTable>();
        out->desc = source;
        out->desc.struct_size = sizeof(out->desc);
        out->widths.assign(source.column_widths,
                           source.column_widths + source.column_count);
        out->cells.resize(count);
        out->storage.resize(count);
        if (source.cell_flags != nullptr) {
            out->flags.assign(source.cell_flags, source.cell_flags + count);
        }
        if (source.cell_links != nullptr) {
            out->links.resize(count);
            out->link_lengths.assign(source.cell_link_lengths,
                                     source.cell_link_lengths + count);
            for (std::size_t i = 0; i < count; ++i) {
                if (source.cell_link_lengths[i] != 0 &&
                    source.cell_links[i] == nullptr) {
                    return nullptr;
                }
                out->links[i] = copy_string(source.cell_links[i],
                                            source.cell_link_lengths[i], *out);
            }
        }
        if (has_table_field(
                source, offsetof(libliui_ui_document_table_desc,
                                 cell_column_spans),
                sizeof(source.cell_column_spans))) {
            if (source.cell_row_spans != nullptr) {
                out->row_spans.assign(source.cell_row_spans,
                                      source.cell_row_spans + count);
            }
            if (source.cell_column_spans != nullptr) {
                out->column_spans.assign(source.cell_column_spans,
                                         source.cell_column_spans + count);
            }
        }
        if (has_table_field(
                source, offsetof(libliui_ui_document_table_desc,
                                 cell_alignments),
                sizeof(source.cell_alignments)) &&
            source.cell_alignments != nullptr) {
            out->alignments.assign(source.cell_alignments,
                                   source.cell_alignments + count);
        }
        if (!has_table_field(
                source, offsetof(libliui_ui_document_table_desc,
                                 available_width),
                sizeof(source.available_width))) {
            out->desc.flags = 0;
            out->desc.available_width = 0.0f;
        }
        for (std::size_t i = 0; i < count; ++i) {
            out->cells[i] = source.cells[i];
            out->cells[i].struct_size = sizeof(out->cells[i]);
            if (!copy_document(source.cells[i], out->storage[i], *out)) {
                return nullptr;
            }
            out->cells[i].blocks = out->storage[i].blocks.empty()
                                       ? nullptr
                                       : out->storage[i].blocks.data();
        }
        out->desc.cells = out->cells.data();
        out->desc.column_widths = out->widths.data();
        out->desc.cell_flags = out->flags.empty() ? nullptr : out->flags.data();
        out->desc.cell_links = out->links.empty() ? nullptr : out->links.data();
        out->desc.cell_link_lengths =
            out->link_lengths.empty() ? nullptr : out->link_lengths.data();
        out->desc.cell_row_spans =
            out->row_spans.empty() ? nullptr : out->row_spans.data();
        out->desc.cell_column_spans =
            out->column_spans.empty() ? nullptr : out->column_spans.data();
        out->desc.cell_alignments =
            out->alignments.empty() ? nullptr : out->alignments.data();
        return out;
    }

    std::vector<DocumentRun> runs_;
    std::vector<Paragraph> paragraphs_;
    std::deque<std::string> owned_text_;
    std::vector<std::unique_ptr<OwnedTable>> owned_tables_;
    std::vector<std::unique_ptr<OwnedImage>> owned_images_;
};

namespace detail {

struct DocumentView {
    std::vector<libliui_ui_document_run> runs;
    std::vector<libliui_ui_document_block> blocks;
};

inline std::expected<DocumentView, Error>
make_document_view(const DocumentDesc &desc) {
    DocumentView view;
    std::size_t total_runs = 0;
    for (const DocumentBlock &block : desc.blocks) {
        if (block.runs.size() >
            std::numeric_limits<std::uint32_t>::max() - total_runs) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        total_runs += block.runs.size();
    }
    view.runs.reserve(total_runs);
    view.blocks.reserve(desc.blocks.size());
    for (const DocumentBlock &block : desc.blocks) {
        if (block.runs.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const std::size_t run_offset = view.runs.size();
        for (const DocumentRun &run : block.runs) {
            if (run.text.size() > std::numeric_limits<std::uint32_t>::max() ||
                run.link.size() > std::numeric_limits<std::uint32_t>::max()) {
                return std::unexpected(
                    make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
            }
            libliui_ui_document_run public_run{};
            public_run.struct_size = sizeof(public_run);
            public_run.utf8 = run.text.empty() ? nullptr : run.text.data();
            public_run.utf8_length =
                static_cast<std::uint32_t>(run.text.size());
            public_run.role = static_cast<std::uint32_t>(run.role);
            public_run.color = static_cast<std::uint32_t>(run.color);
            public_run.flags =
                (run.bold ? LIBLIUI_UI_DOCUMENT_RUN_BOLD : 0u) |
                (run.italic ? LIBLIUI_UI_DOCUMENT_RUN_ITALIC : 0u) |
                (run.underline ? LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE : 0u) |
                (run.strikethrough
                     ? LIBLIUI_UI_DOCUMENT_RUN_STRIKETHROUGH
                     : 0u) |
                (run.mono ? LIBLIUI_UI_DOCUMENT_RUN_MONO : 0u) |
                (run.inline_code
                     ? LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE
                     : 0u);
            public_run.link = run.link.empty() ? nullptr : run.link.data();
            public_run.link_length =
                static_cast<std::uint32_t>(run.link.size());
            view.runs.push_back(public_run);
        }
        libliui_ui_document_block public_block{};
        public_block.struct_size = sizeof(public_block);
        public_block.runs =
            view.runs.empty() ? nullptr : view.runs.data() + run_offset;
        public_block.run_count =
            static_cast<std::uint32_t>(block.runs.size());
        public_block.spacing_before = block.spacing_before;
        public_block.spacing_after = block.spacing_after;
        public_block.indent = block.indent;
        public_block.style = block.style;
        public_block.pad_x = block.pad_x;
        public_block.pad_y = block.pad_y;
        public_block.table = block.table;
        public_block.image = block.image;
        view.blocks.push_back(public_block);
    }
    return view;
}

inline libliui_ui_document_desc
public_document_desc(const DocumentDesc &desc, DocumentView &view) {
    (void)desc;
    libliui_ui_document_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.blocks =
        view.blocks.empty() ? nullptr : view.blocks.data();
    public_desc.block_count =
        static_cast<std::uint32_t>(view.blocks.size());
    return public_desc;
}

} // namespace detail

inline std::expected<DocumentLayout, Error>
measure_document(const Canvas &canvas, const DocumentDesc &desc,
                 float max_width) {
    auto view = detail::make_document_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_desc public_desc =
        detail::public_document_desc(desc, *view);
    libliui_ui_document_layout layout{};
    layout.struct_size = sizeof(layout);
    const libliui_result result = libliui_ui_document_measure(
        canvas.native_handle(), &public_desc, max_width, &layout);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DocumentLayout{layout.width, layout.height, layout.line_count};
}

inline std::expected<void, Error>
draw_document(const Canvas &canvas, core::Rect rect,
              const DocumentDesc &desc) {
    auto view = detail::make_document_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_desc public_desc =
        detail::public_document_desc(desc, *view);
    return to_expected(libliui_ui_document_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

inline std::expected<void, Error>
draw_document_selection(const Canvas &canvas, core::Rect rect,
                        const DocumentDesc &desc,
                        const DocumentSelection &selection) {
    auto view = detail::make_document_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_desc public_desc =
        detail::public_document_desc(desc, *view);
    libliui_ui_document_selection public_selection{};
    public_selection.struct_size = sizeof(public_selection);
    public_selection.start_block = selection.start_block;
    public_selection.start_byte = selection.start_byte;
    public_selection.end_block = selection.end_block;
    public_selection.end_byte = selection.end_byte;
    return to_expected(libliui_ui_document_draw_selection(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height},
        &public_selection));
}

inline std::expected<DocumentPosition, Error>
document_position_at(const Canvas &canvas, const DocumentDesc &desc,
                     float max_width, float x, float y) {
    auto view = detail::make_document_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_desc public_desc =
        detail::public_document_desc(desc, *view);
    libliui_ui_document_position position{};
    position.struct_size = sizeof(position);
    const libliui_result result = libliui_ui_document_position_at(
        canvas.native_handle(), &public_desc, max_width, x, y, &position);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DocumentPosition{position.hit, position.block,
                            position.byte_offset};
}

inline std::expected<DocumentLink, Error>
document_link_at(const Canvas &canvas, const DocumentDesc &desc,
                 float max_width, float x, float y) {
    auto view = detail::make_document_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_document_desc public_desc =
        detail::public_document_desc(desc, *view);
    bool hit = false;
    const char *link = nullptr;
    std::uint32_t link_length = 0;
    const libliui_result result = libliui_ui_document_link_at(
        canvas.native_handle(), &public_desc, max_width, x, y, &hit, &link,
        &link_length);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    if (!hit || link == nullptr || link_length == 0) {
        return DocumentLink{};
    }
    return DocumentLink{true, std::string_view(link, link_length)};
}

/*
 * Offscreen document hit tester. It borrows the theme, owns its shaping
 * context, and never draws; use it from event handlers when no frame Canvas
 * exists. Construct once and reuse. Calls are not thread-safe.
 */
class DocumentHitTester {
public:
    DocumentHitTester(const DocumentHitTester &) = delete;
    DocumentHitTester &operator=(const DocumentHitTester &) = delete;

    DocumentHitTester(DocumentHitTester &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    DocumentHitTester &operator=(DocumentHitTester &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_document_hit_tester_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~DocumentHitTester() {
        if (handle_ != nullptr) {
            libliui_ui_document_hit_tester_destroy(handle_);
        }
    }

    static std::expected<DocumentHitTester, Error>
    create(const Theme &theme) {
        libliui_ui_document_hit_tester *handle = nullptr;
        const libliui_result result =
            libliui_ui_document_hit_tester_create(
                theme.native_handle(), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return DocumentHitTester(handle);
    }

    [[nodiscard]] std::expected<DocumentLayout, Error>
    measure(const DocumentDesc &desc, float max_width) const {
        auto view = detail::make_document_view(desc);
        if (!view) {
            return std::unexpected(view.error());
        }
        const libliui_ui_document_desc public_desc =
            detail::public_document_desc(desc, *view);
        libliui_ui_document_layout layout{};
        layout.struct_size = sizeof(layout);
        const libliui_result result =
            libliui_ui_document_hit_tester_measure(
                handle_, &public_desc, max_width, &layout);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return DocumentLayout{layout.width, layout.height,
                              layout.line_count};
    }

    [[nodiscard]] std::expected<DocumentPosition, Error>
    position_at(const DocumentDesc &desc, float max_width, float x,
                float y) const {
        auto view = detail::make_document_view(desc);
        if (!view) {
            return std::unexpected(view.error());
        }
        const libliui_ui_document_desc public_desc =
            detail::public_document_desc(desc, *view);
        libliui_ui_document_position position{};
        position.struct_size = sizeof(position);
        const libliui_result result =
            libliui_ui_document_hit_tester_position_at(
                handle_, &public_desc, max_width, x, y, &position);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return DocumentPosition{position.hit, position.block,
                                position.byte_offset};
    }

    [[nodiscard]] std::expected<DocumentLink, Error>
    link_at(const DocumentDesc &desc, float max_width, float x,
            float y) const {
        auto view = detail::make_document_view(desc);
        if (!view) {
            return std::unexpected(view.error());
        }
        const libliui_ui_document_desc public_desc =
            detail::public_document_desc(desc, *view);
        bool hit = false;
        const char *link = nullptr;
        std::uint32_t link_length = 0;
        const libliui_result result =
            libliui_ui_document_hit_tester_link_at(
                handle_, &public_desc, max_width, x, y, &hit, &link,
                &link_length);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (!hit || link == nullptr || link_length == 0) {
            return DocumentLink{};
        }
        return DocumentLink{true, std::string_view(link, link_length)};
    }

private:
    explicit DocumentHitTester(
        libliui_ui_document_hit_tester *handle) noexcept
    : handle_(handle) {}

    libliui_ui_document_hit_tester *handle_ = nullptr;
};

} // namespace libliui::ui
