#pragma once

// Markdown -> DocumentBuilder renderer for libliui applications.
// Parsing is provided by the vendored md4c 0.6 parser (CommonMark 0.31.2 +
// GFM extensions). Raw HTML is disabled and treated as literal text; no
// network or file resource is loaded. See docs/history/MARKDOWN-RESEARCH.md.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/ui/document.hpp"
#include "libliui/ui/markdown.h"

namespace libliui::ui::markdown {

using libliui::ui::DocumentBuilder;
using libliui::ui::DocumentRun;
using libliui::ui::TextRole;
using libliui::ui::ThemeColor;

inline constexpr float kDefaultAfter = 8.0f;

/// Rendering options; all visual values are semantic UI roles/colors.
struct Options {
    float indent = 0.0f;
    float after = kDefaultAfter;
    TextRole body_role = TextRole::body;
    ThemeColor body_color = ThemeColor::text;
    /// Optional code-block copy link; called with the fenced-block ordinal.
    /// Return an empty string to omit the copy link.
    std::function<std::string(std::size_t)> code_copy_link;
    std::string code_copy_label = "复制";
    /// COMMONMARK_ONLY disables GFM and optional extensions. FOOTNOTES and
    /// ADMONITIONS are opt-in and disabled in the default dialect.
    std::uint32_t flags = 0;
    /// Explicit application resource hook used by IMAGE blocks. It may receive
    /// a null Canvas for offscreen measurement; no implicit I/O is performed.
    libliui_ui_document_image_resolve_fn image_resolve = nullptr;
    void *image_userdata = nullptr;
};

namespace detail {

struct RenderContext {
    DocumentBuilder *builder = nullptr;
    const Options *options = nullptr;
    std::string copy_link;
    bool failed = false;
};

inline const char *copy_link_callback(void *userdata,
                                      std::uint32_t ordinal,
                                      std::uint32_t *out_length) {
    auto *context = static_cast<RenderContext *>(userdata);
    if (out_length != nullptr) {
        *out_length = 0;
    }
    if (context == nullptr || context->options == nullptr ||
        !context->options->code_copy_link) {
        return nullptr;
    }
    try {
        context->copy_link =
            context->options->code_copy_link(ordinal);
    } catch (...) {
        context->copy_link.clear();
        context->failed = true;
        return nullptr;
    }
    if (context->copy_link.empty()) {
        return nullptr;
    }
    if (out_length != nullptr) {
        *out_length = static_cast<std::uint32_t>(
            context->copy_link.size());
    }
    return context->copy_link.data();
}

inline void block_callback(void *userdata,
                           const libliui_ui_document_block *block) {
    auto *context = static_cast<RenderContext *>(userdata);
    if (context == nullptr || context->builder == nullptr ||
        block == nullptr) {
        return;
    }
    try {
        if ((block->style & LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE) != 0) {
            if (block->image == nullptr) {
                context->failed = true;
                return;
            }
            context->builder->add_owned_image(
                *block->image, block->spacing_before,
                block->spacing_after, block->indent);
            return;
        }
        if ((block->style & LIBLIUI_UI_DOCUMENT_BLOCK_TABLE) != 0) {
            if (block->table == nullptr) {
                context->failed = true;
                return;
            }
            context->builder->add_owned_table(
                *block->table, block->spacing_before,
                block->spacing_after, block->indent);
            return;
        }
        if (block->run_count == 0) {
            context->builder->add_empty_block(
                block->style, block->spacing_before,
                block->spacing_after, block->indent);
            return;
        }
        std::vector<DocumentRun> runs;
        runs.reserve(block->run_count);
        for (std::uint32_t i = 0; i < block->run_count; ++i) {
            const libliui_ui_document_run &source = block->runs[i];
            DocumentRun run;
            if (source.utf8 != nullptr && source.utf8_length != 0) {
                run.text = std::string_view(source.utf8,
                                            source.utf8_length);
            }
            run.role = static_cast<TextRole>(source.role);
            run.color = static_cast<ThemeColor>(source.color);
            const std::uint32_t flags = source.flags;
            run.bold =
                (flags & LIBLIUI_UI_DOCUMENT_RUN_BOLD) != 0;
            run.italic =
                (flags & LIBLIUI_UI_DOCUMENT_RUN_ITALIC) != 0;
            run.underline =
                (flags & LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE) != 0;
            run.strikethrough =
                (flags & LIBLIUI_UI_DOCUMENT_RUN_STRIKETHROUGH) != 0;
            run.mono =
                (flags & LIBLIUI_UI_DOCUMENT_RUN_MONO) != 0;
            run.inline_code =
                (flags & LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE) != 0;
            if (source.link != nullptr && source.link_length != 0) {
                run.link = std::string_view(source.link,
                                            source.link_length);
            }
            runs.push_back(std::move(run));
        }
        context->builder->add_owned_runs(
            std::move(runs), block->spacing_before,
            block->spacing_after, block->indent, block->style,
            block->pad_x, block->pad_y);
    } catch (...) {
        context->failed = true;
    }
}

struct CodeBlocksContext {
    std::vector<std::string> *blocks = nullptr;
    bool failed = false;
};

inline void code_block_callback(void *userdata, const char *utf8,
                                std::uint32_t length) {
    auto *context = static_cast<CodeBlocksContext *>(userdata);
    if (context == nullptr || context->blocks == nullptr ||
        utf8 == nullptr) {
        return;
    }
    try {
        context->blocks->emplace_back(utf8, length);
    } catch (...) {
        context->failed = true;
    }
}

} // namespace detail

inline void render(DocumentBuilder &builder, std::string_view text,
                   const Options &options = {}) {
    if (text.size() > UINT32_MAX) {
        return;
    }
    detail::RenderContext context;
    context.builder = &builder;
    context.options = &options;
    libliui_ui_markdown_options public_options{};
    public_options.struct_size = sizeof(public_options);
    public_options.indent = options.indent;
    public_options.after = options.after;
    public_options.body_role =
        static_cast<std::uint32_t>(options.body_role);
    public_options.body_color =
        static_cast<std::uint32_t>(options.body_color);
    public_options.code_copy_label =
        options.code_copy_label.empty()
            ? nullptr
            : options.code_copy_label.data();
    public_options.code_copy_label_length =
        static_cast<std::uint32_t>(options.code_copy_label.size());
    public_options.code_copy_link = &detail::copy_link_callback;
    public_options.code_copy_userdata = &context;
    public_options.flags = options.flags;
    public_options.image_resolve = options.image_resolve;
    public_options.image_userdata = options.image_userdata;
    (void)libliui_ui_markdown_render(
        text.empty() ? "" : text.data(),
        static_cast<std::uint32_t>(text.size()), &public_options,
        &detail::block_callback, &context);
}

inline void render(DocumentBuilder &builder, std::string_view text,
                   float indent, float after = kDefaultAfter,
                   TextRole body_role = TextRole::body,
                   ThemeColor body_color = ThemeColor::text) {
    Options options;
    options.indent = indent;
    options.after = after;
    options.body_role = body_role;
    options.body_color = body_color;
    render(builder, text, options);
}

inline std::vector<std::string> code_blocks(std::string_view text) {
    std::vector<std::string> blocks;
    if (text.size() > UINT32_MAX) {
        return blocks;
    }
    detail::CodeBlocksContext context;
    context.blocks = &blocks;
    (void)libliui_ui_markdown_code_blocks(
        text.empty() ? "" : text.data(),
        static_cast<std::uint32_t>(text.size()),
        &detail::code_block_callback, &context);
    return blocks;
}

} // namespace libliui::ui::markdown
