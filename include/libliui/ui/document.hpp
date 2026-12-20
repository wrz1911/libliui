#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/document.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct DocumentRun {
    std::string_view text;
    TextRole role = TextRole::body;
    ThemeColor color = ThemeColor::text;
    bool bold = false;
    bool underline = false;
    std::string_view link;
};

struct DocumentBlock {
    std::span<const DocumentRun> runs;
    float spacing_before = 0.0f;
    float spacing_after = 0.0f;
    float indent = 0.0f;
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
        float spacing_before = 0.0f;
        float spacing_after = 0.0f;
        float indent = 0.0f;
    };

    void add(std::string_view text, TextRole role, ThemeColor color,
             float before = 0.0f, float after = 0.0f,
             float indent = 0.0f) {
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
            paragraphs_.push_back(
                Paragraph{runs_.size() - 1, before, after, indent});
            before = 0.0f;
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1;
        }
    }

    void add_owned(std::string text, TextRole role, ThemeColor color,
                   float before = 0.0f, float after = 0.0f,
                   float indent = 0.0f) {
        owned_text_.push_back(std::move(text));
        add(owned_text_.back(), role, color, before, after, indent);
    }

    [[nodiscard]] DocumentDesc make(
        std::vector<DocumentBlock> &blocks) const {
        blocks.clear();
        blocks.reserve(paragraphs_.size());
        for (const Paragraph &paragraph : paragraphs_) {
            blocks.push_back(DocumentBlock{
                .runs = std::span<const DocumentRun>(
                    runs_.data() + paragraph.run, 1),
                .spacing_before = paragraph.spacing_before,
                .spacing_after = paragraph.spacing_after,
                .indent = paragraph.indent,
            });
        }
        return DocumentDesc{.blocks = blocks};
    }

    void clear() noexcept {
        runs_.clear();
        paragraphs_.clear();
        owned_text_.clear();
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
    std::vector<DocumentRun> runs_;
    std::vector<Paragraph> paragraphs_;
    std::deque<std::string> owned_text_;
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
                (run.underline ? LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE : 0u);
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
