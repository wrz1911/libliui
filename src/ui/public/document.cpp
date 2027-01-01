#include "libliui/ui/document.h"
#include "libliui/ui/document_table.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <vector>

#include "libliui/core/text_layout.h"
#include "libliui/core/path.h"

namespace libliui::ui::detail {
libliui_result measure_document_table_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_table_desc *desc,
    libliui_ui_document_table_layout *out_layout);
libliui_result document_table_link_at_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_table_desc *desc, float x, float y,
    bool *out_hit, const char **out_link, std::uint32_t *out_link_length);
}

namespace {

constexpr std::uint32_t text_run_flags =
    LIBLIUI_UI_DOCUMENT_RUN_BOLD | LIBLIUI_UI_DOCUMENT_RUN_ITALIC |
    LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE |
    LIBLIUI_UI_DOCUMENT_RUN_STRIKETHROUGH | LIBLIUI_UI_DOCUMENT_RUN_MONO;
constexpr std::uint32_t known_run_flags =
    text_run_flags | LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE;

constexpr std::uint32_t known_block_styles =
    LIBLIUI_UI_DOCUMENT_BLOCK_CODE | LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE |
    LIBLIUI_UI_DOCUMENT_BLOCK_RULE | LIBLIUI_UI_DOCUMENT_BLOCK_TABLE |
    LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE;
constexpr float document_code_radius = 8.0f;
constexpr float document_inline_code_radius = 4.0f;
constexpr float document_inline_code_pad_x = 4.0f;
constexpr float document_inline_code_pad_y = 1.5f;
constexpr float document_quote_bar = 3.0f;
constexpr float document_quote_gap = 9.0f;
constexpr float document_rule_height = 1.0f;

struct BlockStyle {
    std::uint32_t flags = 0;
    float pad_x = 0.0f;
    float pad_y = 0.0f;
};

struct BlockInset {
    float left = 0.0f;
    float right = 0.0f;
    float top = 0.0f;
    float bottom = 0.0f;
};

bool has_block_style_fields(const libliui_ui_document_block &block) noexcept {
    return block.struct_size >=
           offsetof(libliui_ui_document_block, pad_y) + sizeof(block.pad_y);
}

bool has_block_table_field(const libliui_ui_document_block &block) noexcept {
    return block.struct_size >=
           offsetof(libliui_ui_document_block, table) + sizeof(block.table);
}

bool is_table_block(const libliui_ui_document_block &block) noexcept {
    return has_block_style_fields(block) &&
           (block.style & LIBLIUI_UI_DOCUMENT_BLOCK_TABLE) != 0;
}

bool has_block_image_field(const libliui_ui_document_block &block) noexcept {
    return block.struct_size >=
           offsetof(libliui_ui_document_block, image) + sizeof(block.image);
}

bool is_image_block(const libliui_ui_document_block &block) noexcept {
    return has_block_style_fields(block) &&
           (block.style & LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE) != 0;
}

libliui_ui_document_table_desc table_descriptor(
    const libliui_ui_document_block &block, float max_width) noexcept {
    libliui_ui_document_table_desc desc = *block.table;
    if (desc.struct_size >=
            offsetof(libliui_ui_document_table_desc, available_width) +
                sizeof(desc.available_width) &&
        (desc.flags & LIBLIUI_UI_DOCUMENT_TABLE_STRETCH) != 0) {
        // Markdown 表格默认开启 STRETCH 且各列等宽权重；给拉伸宽度封顶 1080px，
        // 防止宽屏大消息区把两三列小表格拉成超宽变形横幅（measure/draw/hit 共用此函数高度自动同源）。
        desc.available_width =
            std::min(max_width - block.indent, 1200.0f);
    }
    return desc;
}

libliui_result measure_table_block(
    const libliui_ui_canvas *canvas, const libliui_ui_document_block &block,
    float max_width, libliui_ui_document_table_layout *out_layout) {
    if (max_width - block.indent <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_ui_document_table_desc desc =
        table_descriptor(block, max_width);
    return libliui_ui_document_table_measure(canvas, &desc, out_layout);
}

libliui_result measure_table_block_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_block &block, float max_width,
    libliui_ui_document_table_layout *out_layout) {
    if (max_width - block.indent <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_ui_document_table_desc desc =
        table_descriptor(block, max_width);
    return libliui::ui::detail::measure_document_table_offscreen(
        tester, &desc, out_layout);
}

struct ImageTextFallback {
    libliui_ui_document_run run{};
    libliui_ui_document_block block{};
    libliui_ui_document_desc document{};

    explicit ImageTextFallback(const libliui_ui_document_block &source) {
        const libliui_ui_document_image &image = *source.image;
        const char *text = image.alt_length != 0 ? image.alt : image.source;
        uint32_t length = image.alt_length != 0 ? image.alt_length
                                                : image.source_length;
        if (length == 0) {
            text = "image";
            length = 5;
        }
        run.struct_size = sizeof(run);
        run.utf8 = text;
        run.utf8_length = length;
        run.role = LIBLIUI_UI_TEXT_CAPTION;
        run.color = image.link_length != 0 ? LIBLIUI_UI_THEME_COLOR_ACCENT
                                           : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        run.flags = image.link_length != 0 ? LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE
                                           : 0u;
        run.link = image.link;
        run.link_length = image.link_length;
        block.struct_size = sizeof(block);
        block.runs = &run;
        block.run_count = 1;
        block.spacing_before = source.spacing_before;
        block.spacing_after = source.spacing_after;
        block.indent = source.indent;
        document.struct_size = sizeof(document);
        document.blocks = &block;
        document.block_count = 1;
    }
};

struct ResolvedImage {
    const libliui_core_image *image = nullptr;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

libliui_result resolve_image(const libliui_ui_canvas *canvas,
                             const libliui_ui_document_image &source,
                             ResolvedImage &out) {
    if (source.resolve == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    out = {};
    out.image = source.resolve(canvas != nullptr ? canvas->core : nullptr,
                               &source, &out.width, &out.height,
                               source.userdata);
    if (out.width == 0 || out.height == 0) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return LIBLIUI_RESULT_OK;
}

bool image_extent(const ResolvedImage &image, float available_width,
                  float &width, float &height) noexcept {
    if (!std::isfinite(available_width) || available_width <= 0.0f) {
        return false;
    }
    const float scale = std::min(
        1.0f, available_width / static_cast<float>(image.width));
    width = static_cast<float>(image.width) * scale;
    height = static_cast<float>(image.height) * scale;
    return std::isfinite(width) && std::isfinite(height) && width > 0.0f &&
           height > 0.0f;
}

libliui_result measure_image_block(
    const libliui_ui_canvas *canvas, const libliui_ui_document_block &block,
    float max_width, libliui_ui_document_layout *out_layout,
    ResolvedImage *resolved_out = nullptr) {
    ResolvedImage resolved;
    const libliui_result resolved_result =
        resolve_image(canvas, *block.image, resolved);
    if (resolved_out != nullptr) {
        *resolved_out = resolved;
    }
    if (resolved_result == LIBLIUI_RESULT_OK &&
        image_extent(resolved, max_width - block.indent, out_layout->width,
                     out_layout->height)) {
        out_layout->line_count = 1;
        return LIBLIUI_RESULT_OK;
    }
    ImageTextFallback fallback(block);
    return libliui_ui_document_measure(canvas, &fallback.document, max_width,
                                       out_layout);
}

libliui_result measure_image_block_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_block &block, float max_width,
    libliui_ui_document_layout *out_layout) {
    ResolvedImage resolved;
    if (resolve_image(nullptr, *block.image, resolved) == LIBLIUI_RESULT_OK &&
        image_extent(resolved, max_width - block.indent, out_layout->width,
                     out_layout->height)) {
        out_layout->line_count = 1;
        return LIBLIUI_RESULT_OK;
    }
    ImageTextFallback fallback(block);
    return libliui_ui_document_hit_tester_measure(
        tester, &fallback.document, max_width, out_layout);
}

libliui_result draw_image_block(const libliui_ui_canvas *canvas,
                                const libliui_ui_document_block &block,
                                libliui_rect rect) {
    ResolvedImage resolved;
    if (resolve_image(canvas, *block.image, resolved) == LIBLIUI_RESULT_OK &&
        resolved.image != nullptr) {
        libliui_rect target{};
        if (!image_extent(resolved, rect.width - block.indent, target.width,
                          target.height)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        target.x = rect.x + block.indent;
        target.y = rect.y;
        libliui_core_path *path = nullptr;
        libliui_result result = libliui_core_path_create(&path);
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_path_rect(path, target);
        }
        if (result == LIBLIUI_RESULT_OK) {
            libliui_core_paint paint{};
            paint.struct_size = sizeof(paint);
            paint.kind = LIBLIUI_CORE_PAINT_IMAGE;
            paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            paint.x0 = target.x;
            paint.y0 = target.y;
            paint.x1 = target.x + target.width;
            paint.y1 = target.y + target.height;
            paint.image_object = resolved.image;
            result = libliui_core_canvas_fill_path_paint(canvas->core, path,
                                                          &paint);
        }
        if (path != nullptr) {
            libliui_core_path_destroy(path);
        }
        return result;
    }
    ImageTextFallback fallback(block);
    return libliui_ui_document_draw(canvas, &fallback.document, rect);
}

libliui_result image_link_at(
    const libliui_ui_canvas *canvas, const libliui_ui_document_block &block,
    float max_width, float x, float y, bool *out_hit, const char **out_link,
    std::uint32_t *out_link_length) {
    ResolvedImage resolved;
    if (resolve_image(canvas, *block.image, resolved) == LIBLIUI_RESULT_OK &&
        resolved.image != nullptr) {
        libliui_rect target{};
        if (!image_extent(resolved, max_width - block.indent, target.width,
                          target.height)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (x >= block.indent && y >= 0.0f &&
            x < block.indent + target.width && y < target.height &&
            block.image->link_length != 0) {
            *out_hit = true;
            *out_link = block.image->link;
            *out_link_length = block.image->link_length;
        }
        return LIBLIUI_RESULT_OK;
    }
    ImageTextFallback fallback(block);
    return libliui_ui_document_link_at(
        canvas, &fallback.document, max_width, x, y, out_hit, out_link,
        out_link_length);
}

libliui_result image_link_at_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_block &block, float max_width, float x, float y,
    bool *out_hit, const char **out_link, std::uint32_t *out_link_length) {
    ResolvedImage resolved;
    if (resolve_image(nullptr, *block.image, resolved) == LIBLIUI_RESULT_OK &&
        resolved.image != nullptr) {
        libliui_rect target{};
        if (!image_extent(resolved, max_width - block.indent, target.width,
                          target.height)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (x >= block.indent && y >= 0.0f &&
            x < block.indent + target.width && y < target.height &&
            block.image->link_length != 0) {
            *out_hit = true;
            *out_link = block.image->link;
            *out_link_length = block.image->link_length;
        }
        return LIBLIUI_RESULT_OK;
    }
    ImageTextFallback fallback(block);
    return libliui_ui_document_hit_tester_link_at(
        tester, &fallback.document, max_width, x, y, out_hit, out_link,
        out_link_length);
}

BlockStyle block_style(const libliui_ui_document_block &block) noexcept {
    BlockStyle style;
    if (has_block_style_fields(block)) {
        style.flags = block.style;
        style.pad_x = block.pad_x;
        style.pad_y = block.pad_y;
    }
    return style;
}

BlockInset block_inset(const BlockStyle &style) noexcept {
    BlockInset inset;
    if ((style.flags & LIBLIUI_UI_DOCUMENT_BLOCK_CODE) != 0) {
        inset.left = style.pad_x;
        inset.right = style.pad_x;
        inset.top = style.pad_y;
        inset.bottom = style.pad_y;
    } else if ((style.flags & LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE) != 0) {
        inset.left = style.pad_x + document_quote_bar + document_quote_gap;
        inset.top = style.pad_y;
        inset.bottom = style.pad_y;
    }
    return inset;
}

// Text width available inside a block; <= 0 means the block cannot fit.
float block_text_width(const libliui_ui_document_block &block,
                       const BlockInset &inset, float max_width) noexcept {
    return max_width - block.indent - inset.left - inset.right;
}

// Height of a block without runs: spacing plus the hairline for RULE blocks.
float empty_block_height(const libliui_ui_document_block &block,
                         const BlockStyle &style) noexcept {
    return block.spacing_before + block.spacing_after +
           ((style.flags & LIBLIUI_UI_DOCUMENT_BLOCK_RULE) != 0
                ? document_rule_height
                : 0.0f);
}

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_block(const libliui_ui_document_block &block) noexcept {
    if (block.struct_size < offsetof(libliui_ui_document_block, style) ||
        (block.run_count != 0 && block.runs == nullptr) ||
        !std::isfinite(block.spacing_before) ||
        block.spacing_before < 0.0f ||
        !std::isfinite(block.spacing_after) ||
        block.spacing_after < 0.0f || !std::isfinite(block.indent) ||
        block.indent < 0.0f) {
        return false;
    }
    if (has_block_style_fields(block)) {
        if ((block.style & ~known_block_styles) != 0 ||
            !std::isfinite(block.pad_x) || block.pad_x < 0.0f ||
            !std::isfinite(block.pad_y) || block.pad_y < 0.0f) {
            return false;
        }
        if ((block.style & LIBLIUI_UI_DOCUMENT_BLOCK_TABLE) != 0) {
            if (block.style != LIBLIUI_UI_DOCUMENT_BLOCK_TABLE ||
                block.run_count != 0 || !has_block_table_field(block) ||
                block.table == nullptr) {
                return false;
            }
        } else if (has_block_table_field(block) && block.table != nullptr) {
            return false;
        }
        if ((block.style & LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE) != 0) {
            if (block.style != LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE ||
                block.run_count != 0 || !has_block_image_field(block) ||
                block.image == nullptr) {
                return false;
            }
        } else if (has_block_image_field(block) && block.image != nullptr) {
            return false;
        }
        // RULE draws a hairline and carries no text runs.
        if ((block.style & LIBLIUI_UI_DOCUMENT_BLOCK_RULE) != 0 &&
            block.run_count != 0) {
            return false;
        }
    }
    return true;
}

libliui_result build_runs(const libliui_ui_theme *theme,
                          const libliui_ui_document_block &block,
                          std::vector<libliui_core_text_run> &out) {
    out.clear();
    out.reserve(block.run_count);
    for (std::uint32_t i = 0; i < block.run_count; ++i) {
        const libliui_ui_document_run &run = block.runs[i];
        if (run.struct_size < sizeof(run) ||
            (run.utf8_length != 0 && run.utf8 == nullptr) ||
            (run.link_length != 0 && run.link == nullptr) ||
            (run.flags & ~known_run_flags) != 0) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        libliui_text_style base{};
        const libliui_result style_result = libliui_ui_canvas_text_style(
            theme, run.role, run.color, &base);
        if (style_result != LIBLIUI_RESULT_OK) {
            return style_result;
        }
        libliui_core_text_run core_run{};
        core_run.struct_size = sizeof(core_run);
        core_run.utf8 = run.utf8;
        core_run.utf8_length = run.utf8_length;
        core_run.style = base;
        core_run.style.flags = run.flags & text_run_flags;
        core_run.tag = i + 1;
        out.push_back(core_run);
    }
    return LIBLIUI_RESULT_OK;
}

bool block_length(const libliui_ui_document_block &block,
                  std::uint32_t &out_length) noexcept {
    std::uint64_t total = 0;
    for (std::uint32_t i = 0; i < block.run_count; ++i) {
        total += block.runs[i].utf8_length;
        if (total > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
    }
    out_length = static_cast<std::uint32_t>(total);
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

} // namespace

extern "C" libliui_result
libliui_ui_document_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_document_desc *desc,
                            float max_width,
                            libliui_ui_document_layout *out_layout) {
    if (!valid_canvas(canvas) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->block_count != 0 && desc->blocks == nullptr) ||
        out_layout == nullptr || out_layout->struct_size < sizeof(*out_layout) ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        float width = 0.0f;
        float height = 0.0f;
        std::uint64_t lines = 0;
        std::vector<libliui_core_text_run> runs;
        for (std::uint32_t i = 0; i < desc->block_count; ++i) {
            const libliui_ui_document_block &block = desc->blocks[i];
            if (!valid_block(block)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const BlockStyle style = block_style(block);
            if (is_image_block(block)) {
                libliui_ui_document_layout image_layout{};
                image_layout.struct_size = sizeof(image_layout);
                const libliui_result measured = measure_image_block(
                    canvas, block, max_width, &image_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                width = std::max(width, block.indent + image_layout.width);
                height += block.spacing_before + image_layout.height +
                          block.spacing_after;
                lines += image_layout.line_count;
                continue;
            }
            if (is_table_block(block)) {
                libliui_ui_document_table_layout table_layout{};
                table_layout.struct_size = sizeof(table_layout);
                const libliui_result measured = measure_table_block(
                    canvas, block, max_width, &table_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                width = std::max(width,
                                 block.indent + table_layout.width);
                height += block.spacing_before + table_layout.height +
                          block.spacing_after;
                lines += table_layout.line_count;
                continue;
            }
            if (block.run_count != 0) {
                const BlockInset inset = block_inset(style);
                const float text_width =
                    block_text_width(block, inset, max_width);
                if (text_width <= 0.0f) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const libliui_result build =
                    build_runs(canvas->theme, block, runs);
                if (build != LIBLIUI_RESULT_OK) {
                    return build;
                }
                libliui_core_text_layout block_layout{};
                block_layout.struct_size = sizeof(block_layout);
                const libliui_result measured =
                    libliui_core_canvas_measure_text_runs(
                        canvas->core, runs.data(),
                        static_cast<std::uint32_t>(runs.size()),
                        text_width, &block_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                width = std::max(
                    width, block.indent + inset.left + block_layout.width +
                               inset.right);
                height += block.spacing_before + inset.top +
                          block_layout.height + inset.bottom +
                          block.spacing_after;
                lines += block_layout.line_count;
            } else {
                height += empty_block_height(block, style);
            }
        }
        if (lines > std::numeric_limits<std::uint32_t>::max() ||
            !std::isfinite(width) || !std::isfinite(height)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        out_layout->width = width;
        out_layout->height = height;
        out_layout->line_count = static_cast<std::uint32_t>(lines);
        return LIBLIUI_RESULT_OK;
    });
}

namespace {

struct InlineCodeContext {
    libliui_core_canvas *canvas = nullptr;
    libliui_color color{};
    float dx = 0.0f;
    float dy = 0.0f;
    libliui_result result = LIBLIUI_RESULT_OK;
};

void fill_inline_code_rect(void *userdata, libliui_rect rect) {
    auto *context = static_cast<InlineCodeContext *>(userdata);
    if (context->result != LIBLIUI_RESULT_OK) {
        return;
    }
    rect.x += context->dx - document_inline_code_pad_x;
    rect.y += context->dy - document_inline_code_pad_y;
    rect.width += 2.0f * document_inline_code_pad_x;
    rect.height += 2.0f * document_inline_code_pad_y;
    if (rect.width <= 0.0f || rect.height <= 0.0f) {
        return;
    }
    context->result = libliui_core_canvas_fill_rect(
        context->canvas, rect, context->color, document_inline_code_radius);
}

libliui_result draw_inline_code_backgrounds(
    const libliui_ui_canvas *canvas, const libliui_ui_document_block &block,
    const std::vector<libliui_core_text_run> &runs, float text_width,
    float x, float y) {
    const auto has_inline_code = std::any_of(
        block.runs, block.runs + block.run_count, [](const auto &run) {
            return (run.flags & LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE) != 0 &&
                   run.utf8_length != 0;
        });
    if (!has_inline_code) {
        return LIBLIUI_RESULT_OK;
    }
    libliui_color fill{};
    // 优先主题自定义 inline_code_bg（景为行内代码提供与 surface/fill 都拉开对比的底色）；
    // 未提供该 token 的默认主题保持原 FILL 行为不变（不影响排版测量）。
    libliui_result result = libliui_ui_theme_custom_color(
        canvas->theme, "inline_code_bg",
        static_cast<std::uint32_t>(sizeof("inline_code_bg") - 1u), &fill);
    if (result != LIBLIUI_RESULT_OK) {
        result = libliui_ui_theme_color(
            canvas->theme, LIBLIUI_UI_THEME_COLOR_FILL, &fill);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    std::uint32_t offset = 0;
    for (std::uint32_t i = 0; i < block.run_count; ++i) {
        const libliui_ui_document_run &run = block.runs[i];
        if (run.utf8_length >
            std::numeric_limits<std::uint32_t>::max() - offset) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::uint32_t end = offset + run.utf8_length;
        if ((run.flags & LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE) != 0 &&
            offset < end) {
            InlineCodeContext context{canvas->core, fill, x, y,
                                      LIBLIUI_RESULT_OK};
            result = libliui_core_canvas_text_runs_selection(
                canvas->core, runs.data(),
                static_cast<std::uint32_t>(runs.size()), text_width, offset,
                end, fill_inline_code_rect, &context);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            if (context.result != LIBLIUI_RESULT_OK) {
                return context.result;
            }
        }
        offset = end;
    }
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" libliui_result
libliui_ui_document_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_document_desc *desc,
                         libliui_rect rect) {
    if (!valid_canvas(canvas) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->block_count != 0 && desc->blocks == nullptr) ||
        !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const libliui_result clip =
            libliui_core_canvas_push_clip(canvas->core, rect);
        if (clip != LIBLIUI_RESULT_OK) {
            return clip;
        }
        libliui_result result = LIBLIUI_RESULT_OK;
        float y = rect.y;
        std::vector<libliui_core_text_run> runs;
        for (std::uint32_t i = 0; i < desc->block_count; ++i) {
            const libliui_ui_document_block &block = desc->blocks[i];
            if (!valid_block(block)) {
                result = LIBLIUI_RESULT_INVALID_ARGUMENT;
                break;
            }
            const BlockStyle style = block_style(block);
            if (is_image_block(block)) {
                libliui_ui_document_layout image_layout{};
                image_layout.struct_size = sizeof(image_layout);
                result = measure_image_block(canvas, block, rect.width,
                                             &image_layout);
                if (result == LIBLIUI_RESULT_OK) {
                    result = draw_image_block(
                        canvas, block,
                        libliui_rect{rect.x, y + block.spacing_before,
                                     rect.width, image_layout.height});
                }
                if (result != LIBLIUI_RESULT_OK) {
                    break;
                }
                y += block.spacing_before + image_layout.height +
                     block.spacing_after;
                continue;
            }
            if (is_table_block(block)) {
                libliui_ui_document_table_layout table_layout{};
                table_layout.struct_size = sizeof(table_layout);
                result = measure_table_block(canvas, block, rect.width,
                                             &table_layout);
                if (result != LIBLIUI_RESULT_OK) {
                    break;
                }
                const libliui_ui_document_table_desc table =
                    table_descriptor(block, rect.width);
                result = libliui_ui_document_table_draw(
                    canvas, &table,
                    libliui_rect{rect.x + block.indent,
                                 y + block.spacing_before,
                                 rect.width - block.indent,
                                 table_layout.height});
                if (result != LIBLIUI_RESULT_OK) {
                    break;
                }
                y += block.spacing_before + table_layout.height +
                     block.spacing_after;
                continue;
            }
            if (block.run_count == 0) {
                if ((style.flags & LIBLIUI_UI_DOCUMENT_BLOCK_RULE) != 0) {
                    libliui_color line{};
                    result = libliui_ui_theme_custom_color(
                        canvas->theme, "rule_line",
                        static_cast<std::uint32_t>(sizeof("rule_line") - 1u),
                        &line);
                    if (result != LIBLIUI_RESULT_OK) {
                        result = libliui_ui_theme_color(
                            canvas->theme, LIBLIUI_UI_THEME_COLOR_LINE, &line);
                        if (result != LIBLIUI_RESULT_OK) {
                            break;
                        }
                    }
                    result = libliui_core_canvas_fill_rect(
                        canvas->core,
                        libliui_rect{rect.x + block.indent,
                                     y + block.spacing_before,
                                     rect.width - block.indent,
                                     document_rule_height},
                        line, 0.0f);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                }
                y += empty_block_height(block, style);
                continue;
            }
            const BlockInset inset = block_inset(style);
            const float text_width =
                block_text_width(block, inset, rect.width);
            if (text_width <= 0.0f) {
                result = LIBLIUI_RESULT_INVALID_ARGUMENT;
                break;
            }
            result = build_runs(canvas->theme, block, runs);
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
            libliui_core_text_layout block_layout{};
            block_layout.struct_size = sizeof(block_layout);
            result = libliui_core_canvas_measure_text_runs(
                canvas->core, runs.data(),
                static_cast<std::uint32_t>(runs.size()), text_width,
                &block_layout);
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
            const float box_top = y + block.spacing_before;
            const float box_height =
                inset.top + block_layout.height + inset.bottom;
            if ((style.flags & LIBLIUI_UI_DOCUMENT_BLOCK_CODE) != 0) {
                const auto is_plain_code_block = [](const libliui_ui_document_block &b) {
                    return (b.style & LIBLIUI_UI_DOCUMENT_BLOCK_CODE) != 0 &&
                           (b.style & (LIBLIUI_UI_DOCUMENT_BLOCK_TABLE | LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE)) == 0;
                };
                const bool prev_joined = (i > 0) &&
                    is_plain_code_block(desc->blocks[i - 1]) &&
                    desc->blocks[i - 1].spacing_after == 0.0f &&
                    block.spacing_before == 0.0f;
                const bool next_joined = (i + 1 < desc->block_count) &&
                    is_plain_code_block(desc->blocks[i + 1]) &&
                    block.spacing_after == 0.0f &&
                    desc->blocks[i + 1].spacing_before == 0.0f;
                if (!prev_joined) {
                    // 连续紧贴的 CODE 块（如代码头栏 + 代码体）合并画一张圆角外卡，消除双圆角耳朵与重叠接缝线。
                    float chain_height = box_height;
                    if (next_joined) {
                        for (std::uint32_t j = i + 1; j < desc->block_count; ++j) {
                            const auto &nb = desc->blocks[j];
                            const BlockInset nin = block_inset(block_style(nb));
                            libliui_core_text_layout nl{};
                            nl.struct_size = sizeof(nl);
                            float bh = nin.top + nin.bottom + 16.0f;
                            if (nb.run_count != 0) {
                                std::vector<libliui_core_text_run> nruns;
                                if (build_runs(canvas->theme, nb, nruns) == LIBLIUI_RESULT_OK &&
                                    libliui_core_canvas_measure_text_runs(canvas->core, nruns.data(), static_cast<std::uint32_t>(nruns.size()),
                                        block_text_width(nb, nin, rect.width), &nl) == LIBLIUI_RESULT_OK) {
                                    bh = nin.top + nl.height + nin.bottom;
                                }
                            }
                            chain_height += nb.spacing_before + bh + nb.spacing_after;
                            const bool j_next = (j + 1 < desc->block_count) &&
                                is_plain_code_block(desc->blocks[j + 1]) &&
                                nb.spacing_after == 0.0f && desc->blocks[j + 1].spacing_before == 0.0f;
                            if (!j_next) break;
                        }
                    }
                    libliui_color fill{};
                    result = libliui_ui_theme_color(
                        canvas->theme, LIBLIUI_UI_THEME_COLOR_FILL, &fill);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                    const libliui_rect outer_rect{rect.x + block.indent, box_top,
                        rect.width - block.indent, chain_height};
                    result = libliui_core_canvas_fill_rect(
                        canvas->core, outer_rect, fill, document_code_radius);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                    libliui_color line{};
                    result = libliui_ui_theme_color(
                        canvas->theme, LIBLIUI_UI_THEME_COLOR_LINE, &line);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                    result = libliui_core_canvas_stroke_rect(
                        canvas->core, outer_rect, line, document_code_radius, 1.0f);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                }
            } else if ((style.flags & LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE) != 0) {
                libliui_color line{};
                // 优先主题自定义 quote_bar（柔和青瓷引用竖条）；默认主题回退原 LINE。
                result = libliui_ui_theme_custom_color(
                    canvas->theme, "quote_bar",
                    static_cast<std::uint32_t>(sizeof("quote_bar") - 1u), &line);
                if (result != LIBLIUI_RESULT_OK) {
                    result = libliui_ui_theme_color(
                        canvas->theme, LIBLIUI_UI_THEME_COLOR_LINE, &line);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                }
                const auto is_same_quote = [&](const libliui_ui_document_block &b) {
                    return (b.style & LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE) != 0 &&
                           (b.style & (LIBLIUI_UI_DOCUMENT_BLOCK_TABLE |
                                       LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE)) == 0 &&
                           b.indent == block.indent;
                };
                const bool prev_quote_joined =
                    i > 0 && is_same_quote(desc->blocks[i - 1]);
                if (!prev_quote_joined) {
                    // 连续同层级 QUOTE 块链合并画一根贯穿竖线（测量与文字坐标完全不动），
                    // 总高度精确止于链末块 box_bottom（不含链末块 spacing_after）。
                    float chain_h = box_height;
                    for (std::uint32_t j = i + 1; j < desc->block_count; ++j) {
                        const auto &nb = desc->blocks[j];
                        if (!is_same_quote(nb)) break;
                        const BlockInset nin = block_inset(block_style(nb));
                        libliui_core_text_layout nl{};
                        nl.struct_size = sizeof(nl);
                        float bh = nin.top + nin.bottom + 16.0f;
                        if (nb.run_count != 0) {
                            std::vector<libliui_core_text_run> nruns;
                            if (build_runs(canvas->theme, nb, nruns) == LIBLIUI_RESULT_OK &&
                                libliui_core_canvas_measure_text_runs(
                                    canvas->core, nruns.data(),
                                    static_cast<std::uint32_t>(nruns.size()),
                                    block_text_width(nb, nin, rect.width),
                                    &nl) == LIBLIUI_RESULT_OK) {
                                bh = nin.top + nl.height + nin.bottom;
                            }
                        }
                        chain_h += nb.spacing_before + bh;
                    }
                    result = libliui_core_canvas_fill_rect(
                        canvas->core,
                        libliui_rect{rect.x + block.indent, box_top,
                                     document_quote_bar, chain_h},
                        line, document_quote_bar * 0.5f);
                    if (result != LIBLIUI_RESULT_OK) {
                        break;
                    }
                }
            }
            result = draw_inline_code_backgrounds(
                canvas, block, runs, text_width,
                rect.x + block.indent + inset.left, box_top + inset.top);
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
            result = libliui_core_canvas_draw_text_runs(
                canvas->core, rect.x + block.indent + inset.left,
                box_top + inset.top, runs.data(),
                static_cast<std::uint32_t>(runs.size()), text_width,
                &block_layout);
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
            y += block.spacing_before + box_height + block.spacing_after;
        }
        const libliui_result popped =
            libliui_core_canvas_pop_clip(canvas->core);
        return result != LIBLIUI_RESULT_OK ? result : popped;
    });
}

extern "C" libliui_result
libliui_ui_document_position_at(const libliui_ui_canvas *canvas,
                                const libliui_ui_document_desc *desc,
                                float max_width, float x, float y,
                                libliui_ui_document_position *out_position) {
    if (!valid_canvas(canvas) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->block_count != 0 && desc->blocks == nullptr) ||
        out_position == nullptr ||
        out_position->struct_size < sizeof(*out_position) ||
        !std::isfinite(max_width) || max_width <= 0.0f ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_position->hit = false;
    out_position->block = 0;
    out_position->byte_offset = 0;
    return guarded([&] {
        float block_y = 0.0f;
        std::vector<libliui_core_text_run> runs;
        for (std::uint32_t i = 0; i < desc->block_count; ++i) {
            const libliui_ui_document_block &block = desc->blocks[i];
            if (!valid_block(block)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const BlockStyle style = block_style(block);
            if (!is_table_block(block) && block.run_count == 0) {
                block_y += empty_block_height(block, style);
                continue;
            }
            if (is_image_block(block)) {
                libliui_ui_document_layout image_layout{};
                image_layout.struct_size = sizeof(image_layout);
                const libliui_result measured = measure_image_block(
                    canvas, block, max_width, &image_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                block_y += block.spacing_before + image_layout.height +
                           block.spacing_after;
                continue;
            }
            if (is_table_block(block)) {
                libliui_ui_document_table_layout table_layout{};
                table_layout.struct_size = sizeof(table_layout);
                const libliui_result measured = measure_table_block(
                    canvas, block, max_width, &table_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                block_y += block.spacing_before + table_layout.height +
                           block.spacing_after;
                continue;
            }
            const BlockInset inset = block_inset(style);
            const float content_top =
                block_y + block.spacing_before + inset.top;
            const float text_width =
                block_text_width(block, inset, max_width);
            if (text_width <= 0.0f) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            libliui_result result = build_runs(canvas->theme, block, runs);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            libliui_core_text_layout block_layout{};
            block_layout.struct_size = sizeof(block_layout);
            result = libliui_core_canvas_measure_text_runs(
                canvas->core, runs.data(),
                static_cast<std::uint32_t>(runs.size()),
                text_width, &block_layout);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            if (y >= content_top &&
                y < content_top + block_layout.height) {
                bool hit = false;
                std::uint32_t offset = 0;
                result = libliui_core_canvas_text_runs_position(
                    canvas->core, runs.data(),
                    static_cast<std::uint32_t>(runs.size()),
                    text_width,
                    x - block.indent - inset.left,
                    y - content_top, &hit, &offset);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
                if (hit) {
                    out_position->hit = true;
                    out_position->block = i;
                    out_position->byte_offset = offset;
                    return LIBLIUI_RESULT_OK;
                }
            }
            block_y += block.spacing_before + inset.top +
                       block_layout.height + inset.bottom +
                       block.spacing_after;
        }
        return LIBLIUI_RESULT_OK;
    });
}

namespace {

struct SelectionContext {
    libliui_core_canvas *canvas = nullptr;
    libliui_color color{};
    float dx = 0.0f;
    float dy = 0.0f;
    libliui_rect clip{};
    libliui_result result = LIBLIUI_RESULT_OK;
};

void fill_selection_rect(void *userdata, libliui_rect rect) {
    auto *context = static_cast<SelectionContext *>(userdata);
    const float left = std::max(context->clip.x, context->dx + rect.x);
    const float top = std::max(context->clip.y, context->dy + rect.y);
    const float right = std::min(context->clip.x + context->clip.width,
                                 context->dx + rect.x + rect.width);
    const float bottom = std::min(context->clip.y + context->clip.height,
                                  context->dy + rect.y + rect.height);
    if (right <= left || bottom <= top) {
        return;
    }
    context->result = libliui_core_canvas_fill_rect(
        context->canvas, libliui_rect{left, top, right - left, bottom - top},
        context->color, 0.0f);
}

} // namespace

extern "C" libliui_result
libliui_ui_document_draw_selection(
    const libliui_ui_canvas *canvas, const libliui_ui_document_desc *desc,
    libliui_rect rect, const libliui_ui_document_selection *selection) {
    if (!valid_canvas(canvas) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->block_count != 0 && desc->blocks == nullptr) ||
        !valid_rect(rect) || selection == nullptr ||
        selection->struct_size < sizeof(*selection) ||
        selection->start_block >= desc->block_count ||
        selection->end_block >= desc->block_count) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool swap =
        selection->start_block > selection->end_block ||
        (selection->start_block == selection->end_block &&
         selection->start_byte > selection->end_byte);
    const std::uint32_t start_block =
        swap ? selection->end_block : selection->start_block;
    const std::uint32_t start_byte =
        swap ? selection->end_byte : selection->start_byte;
    const std::uint32_t end_block =
        swap ? selection->start_block : selection->end_block;
    const std::uint32_t end_byte =
        swap ? selection->start_byte : selection->end_byte;
    return guarded([&] {
        std::vector<libliui_core_text_run> runs;
        float block_y = rect.y;
        for (std::uint32_t i = 0; i < desc->block_count; ++i) {
            const libliui_ui_document_block &block = desc->blocks[i];
            if (!valid_block(block)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const BlockStyle style = block_style(block);
            if (block.run_count == 0) {
                if (start_block == i || end_block == i) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (is_image_block(block)) {
                    libliui_ui_document_layout image_layout{};
                    image_layout.struct_size = sizeof(image_layout);
                    const libliui_result measured = measure_image_block(
                        canvas, block, rect.width, &image_layout);
                    if (measured != LIBLIUI_RESULT_OK) {
                        return measured;
                    }
                    block_y += block.spacing_before + image_layout.height +
                               block.spacing_after;
                } else if (is_table_block(block)) {
                    libliui_ui_document_table_layout table_layout{};
                    table_layout.struct_size = sizeof(table_layout);
                    const libliui_result measured = measure_table_block(
                        canvas, block, rect.width, &table_layout);
                    if (measured != LIBLIUI_RESULT_OK) {
                        return measured;
                    }
                    block_y += block.spacing_before + table_layout.height +
                               block.spacing_after;
                } else {
                    block_y += empty_block_height(block, style);
                }
                continue;
            }
            const BlockInset inset = block_inset(style);
            const float content_top =
                block_y + block.spacing_before + inset.top;
            const float text_width =
                block_text_width(block, inset, rect.width);
            if (text_width <= 0.0f) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            std::uint32_t length = 0;
            if (!block_length(block, length)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if ((i == start_block && start_byte > length) ||
                (i == end_block && end_byte > length)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            libliui_result result = build_runs(canvas->theme, block, runs);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            libliui_core_text_layout block_layout{};
            block_layout.struct_size = sizeof(block_layout);
            result = libliui_core_canvas_measure_text_runs(
                canvas->core, runs.data(),
                static_cast<std::uint32_t>(runs.size()),
                text_width, &block_layout);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            std::uint32_t from = 0;
            std::uint32_t to = 0;
            if (i == start_block && i == end_block) {
                from = start_byte;
                to = end_byte;
            } else if (i == start_block) {
                from = start_byte;
                to = length;
            } else if (i == end_block) {
                from = 0;
                to = end_byte;
            } else if (i > start_block && i < end_block) {
                from = 0;
                to = length;
            }
            if (from < to) {
                libliui_color color{};
                const libliui_result color_result =
                    libliui_ui_theme_color(
                        canvas->theme, LIBLIUI_UI_THEME_COLOR_ACCENT,
                        &color);
                if (color_result != LIBLIUI_RESULT_OK) {
                    return color_result;
                }
                color.a *= 0.25f;
                SelectionContext context{
                    canvas->core, color,
                    rect.x + block.indent + inset.left, content_top, rect,
                    LIBLIUI_RESULT_OK};
                result = libliui_core_canvas_text_runs_selection(
                    canvas->core, runs.data(),
                    static_cast<std::uint32_t>(runs.size()),
                    text_width, from, to,
                    fill_selection_rect, &context);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
                if (context.result != LIBLIUI_RESULT_OK) {
                    return context.result;
                }
            }
            block_y += block.spacing_before + inset.top +
                       block_layout.height + inset.bottom +
                       block.spacing_after;
        }
        return libliui_ui_document_draw(canvas, desc, rect);
    });
}

extern "C" libliui_result
libliui_ui_document_link_at(const libliui_ui_canvas *canvas,
                            const libliui_ui_document_desc *desc,
                            float max_width, float x, float y, bool *out_hit,
                            const char **out_link,
                            std::uint32_t *out_link_length) {
    if (!valid_canvas(canvas) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->block_count != 0 && desc->blocks == nullptr) ||
        out_hit == nullptr || out_link == nullptr ||
        out_link_length == nullptr || !std::isfinite(max_width) ||
        max_width <= 0.0f || !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_link = nullptr;
    *out_link_length = 0;
    return guarded([&] {
        float block_y = 0.0f;
        std::vector<libliui_core_text_run> runs;
        for (std::uint32_t i = 0; i < desc->block_count; ++i) {
            const libliui_ui_document_block &block = desc->blocks[i];
            if (!valid_block(block)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const BlockStyle style = block_style(block);
            if (is_image_block(block)) {
                libliui_ui_document_layout image_layout{};
                image_layout.struct_size = sizeof(image_layout);
                const libliui_result measured = measure_image_block(
                    canvas, block, max_width, &image_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                const float content_top = block_y + block.spacing_before;
                if (y >= content_top &&
                    y < content_top + image_layout.height) {
                    return image_link_at(canvas, block, max_width, x,
                                         y - content_top, out_hit, out_link,
                                         out_link_length);
                }
                block_y += block.spacing_before + image_layout.height +
                           block.spacing_after;
                continue;
            }
            if (!is_table_block(block) && block.run_count == 0) {
                block_y += empty_block_height(block, style);
                continue;
            }
            if (is_table_block(block)) {
                libliui_ui_document_table_layout table_layout{};
                table_layout.struct_size = sizeof(table_layout);
                const libliui_result measured = measure_table_block(
                    canvas, block, max_width, &table_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                const float content_top = block_y + block.spacing_before;
                if (y >= content_top &&
                    y < content_top + table_layout.height) {
                    const libliui_ui_document_table_desc table =
                        table_descriptor(block, max_width);
                    return libliui_ui_document_table_link_at(
                        canvas, &table, x - block.indent, y - content_top,
                        out_hit, out_link, out_link_length);
                }
                block_y += block.spacing_before + table_layout.height +
                           block.spacing_after;
                continue;
            }
            const BlockInset inset = block_inset(style);
            const float content_top =
                block_y + block.spacing_before + inset.top;
            const float text_width =
                block_text_width(block, inset, max_width);
            if (text_width <= 0.0f) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const libliui_result build =
                build_runs(canvas->theme, block, runs);
            if (build != LIBLIUI_RESULT_OK) {
                return build;
            }
            libliui_core_text_layout block_layout{};
            block_layout.struct_size = sizeof(block_layout);
            const libliui_result measured =
                libliui_core_canvas_measure_text_runs(
                    canvas->core, runs.data(),
                    static_cast<std::uint32_t>(runs.size()),
                    text_width, &block_layout);
            if (measured != LIBLIUI_RESULT_OK) {
                return measured;
            }
            if (y >= content_top &&
                y < content_top + block_layout.height) {
                bool hit = false;
                std::uint32_t tag = 0;
                const libliui_result hit_result =
                    libliui_core_canvas_hit_test_text_runs(
                        canvas->core, runs.data(),
                        static_cast<std::uint32_t>(runs.size()),
                        text_width, x - block.indent - inset.left,
                        y - content_top, &hit, &tag);
                if (hit_result != LIBLIUI_RESULT_OK) {
                    return hit_result;
                }
                if (hit && tag != 0) {
                    const std::uint32_t index = tag - 1;
                    if (index < block.run_count) {
                        const libliui_ui_document_run &run =
                            block.runs[index];
                        if (run.link_length != 0) {
                            *out_hit = true;
                            *out_link = run.link;
                            *out_link_length = run.link_length;
                            return LIBLIUI_RESULT_OK;
                        }
                    }
                }
            }
            block_y += block.spacing_before + inset.top +
                       block_layout.height + inset.bottom +
                       block.spacing_after;
        }
        return LIBLIUI_RESULT_OK;
    });
}

struct libliui_ui_document_hit_tester {
    const libliui_ui_theme *theme = nullptr;
    libliui_core_text_context *text = nullptr;
};

namespace {

bool valid_hit_tester(
    const libliui_ui_document_hit_tester *tester) noexcept {
    return tester != nullptr && tester->theme != nullptr &&
           tester->text != nullptr;
}

libliui_result measure_document_offscreen(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_desc *desc, float max_width,
    libliui_ui_document_layout *out_layout) {
    float width = 0.0f;
    float height = 0.0f;
    std::uint64_t lines = 0;
    std::vector<libliui_core_text_run> runs;
    for (std::uint32_t i = 0; i < desc->block_count; ++i) {
        const libliui_ui_document_block &block = desc->blocks[i];
        if (!valid_block(block)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BlockStyle style = block_style(block);
        if (is_image_block(block)) {
            libliui_ui_document_layout image_layout{};
            image_layout.struct_size = sizeof(image_layout);
            const libliui_result measured = measure_image_block_offscreen(
                tester, block, max_width, &image_layout);
            if (measured != LIBLIUI_RESULT_OK) {
                return measured;
            }
            width = std::max(width, block.indent + image_layout.width);
            height += block.spacing_before + image_layout.height +
                      block.spacing_after;
            lines += image_layout.line_count;
            continue;
        }
        if (is_table_block(block)) {
            libliui_ui_document_table_layout table_layout{};
            table_layout.struct_size = sizeof(table_layout);
            const libliui_result measured = measure_table_block_offscreen(
                tester, block, max_width, &table_layout);
            if (measured != LIBLIUI_RESULT_OK) {
                return measured;
            }
            width = std::max(width, block.indent + table_layout.width);
            height += block.spacing_before + table_layout.height +
                      block.spacing_after;
            lines += table_layout.line_count;
            continue;
        }
        if (block.run_count == 0) {
            height += empty_block_height(block, style);
            continue;
        }
        const BlockInset inset = block_inset(style);
        const float text_width = block_text_width(block, inset, max_width);
        if (text_width <= 0.0f) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const libliui_result build =
            build_runs(tester->theme, block, runs);
        if (build != LIBLIUI_RESULT_OK) {
            return build;
        }
        libliui_core_text_layout block_layout{};
        block_layout.struct_size = sizeof(block_layout);
        const libliui_result measured =
            libliui_core_text_context_measure(
                tester->text, runs.data(),
                static_cast<std::uint32_t>(runs.size()),
                text_width, &block_layout);
        if (measured != LIBLIUI_RESULT_OK) {
            return measured;
        }
        width = std::max(width,
                         block.indent + inset.left + block_layout.width +
                             inset.right);
        height += block.spacing_before + inset.top + block_layout.height +
                  inset.bottom + block.spacing_after;
        lines += block_layout.line_count;
    }
    if (lines > std::numeric_limits<std::uint32_t>::max() ||
        !std::isfinite(width) || !std::isfinite(height)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_layout->width = width;
    out_layout->height = height;
    out_layout->line_count = static_cast<std::uint32_t>(lines);
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" libliui_result
libliui_ui_document_hit_tester_create(
    const libliui_ui_theme *theme,
    libliui_ui_document_hit_tester **out_tester) {
    if (out_tester == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_tester = nullptr;
    if (theme == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        auto tester =
            std::make_unique<libliui_ui_document_hit_tester>();
        tester->theme = theme;
        const libliui_result created =
            libliui_core_text_context_create(&tester->text);
        if (created != LIBLIUI_RESULT_OK) {
            return created;
        }
        *out_tester = tester.release();
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" void
libliui_ui_document_hit_tester_destroy(
    libliui_ui_document_hit_tester *tester) {
    if (tester == nullptr) {
        return;
    }
    libliui_core_text_context_destroy(tester->text);
    delete tester;
}

extern "C" libliui_result
libliui_ui_document_hit_tester_measure(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_desc *desc, float max_width,
    libliui_ui_document_layout *out_layout) {
    if (!valid_hit_tester(tester) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->block_count != 0 && desc->blocks == nullptr) ||
        out_layout == nullptr ||
        out_layout->struct_size < sizeof(*out_layout) ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        return measure_document_offscreen(tester, desc, max_width,
                                          out_layout);
    });
}

extern "C" libliui_result
libliui_ui_document_hit_tester_position_at(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_desc *desc, float max_width, float x,
    float y, libliui_ui_document_position *out_position) {
    if (!valid_hit_tester(tester) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->block_count != 0 && desc->blocks == nullptr) ||
        out_position == nullptr ||
        out_position->struct_size < sizeof(*out_position) ||
        !std::isfinite(max_width) || max_width <= 0.0f ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_position->hit = false;
    out_position->block = 0;
    out_position->byte_offset = 0;
    return guarded([&] {
        float block_y = 0.0f;
        std::vector<libliui_core_text_run> runs;
        for (std::uint32_t i = 0; i < desc->block_count; ++i) {
            const libliui_ui_document_block &block = desc->blocks[i];
            if (!valid_block(block)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const BlockStyle style = block_style(block);
            if (is_image_block(block)) {
                libliui_ui_document_layout image_layout{};
                image_layout.struct_size = sizeof(image_layout);
                const libliui_result measured = measure_image_block_offscreen(
                    tester, block, max_width, &image_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                block_y += block.spacing_before + image_layout.height +
                           block.spacing_after;
                continue;
            }
            if (is_table_block(block)) {
                libliui_ui_document_table_layout table_layout{};
                table_layout.struct_size = sizeof(table_layout);
                const libliui_result measured = measure_table_block_offscreen(
                    tester, block, max_width, &table_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                block_y += block.spacing_before + table_layout.height +
                           block.spacing_after;
                continue;
            }
            if (!is_table_block(block) && block.run_count == 0) {
                block_y += empty_block_height(block, style);
                continue;
            }
            const BlockInset inset = block_inset(style);
            const float content_top =
                block_y + block.spacing_before + inset.top;
            const float text_width =
                block_text_width(block, inset, max_width);
            if (text_width <= 0.0f) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const libliui_result build =
                build_runs(tester->theme, block, runs);
            if (build != LIBLIUI_RESULT_OK) {
                return build;
            }
            libliui_core_text_layout block_layout{};
            block_layout.struct_size = sizeof(block_layout);
            const libliui_result measured =
                libliui_core_text_context_measure(
                    tester->text, runs.data(),
                    static_cast<std::uint32_t>(runs.size()),
                    text_width, &block_layout);
            if (measured != LIBLIUI_RESULT_OK) {
                return measured;
            }
            if (y >= content_top &&
                y < content_top + block_layout.height) {
                bool hit = false;
                std::uint32_t offset = 0;
                const libliui_result positioned =
                    libliui_core_text_context_text_runs_position(
                        tester->text, runs.data(),
                        static_cast<std::uint32_t>(runs.size()),
                        text_width, x - block.indent - inset.left,
                        y - content_top, &hit, &offset);
                if (positioned != LIBLIUI_RESULT_OK) {
                    return positioned;
                }
                if (hit) {
                    out_position->hit = true;
                    out_position->block = i;
                    out_position->byte_offset = offset;
                    return LIBLIUI_RESULT_OK;
                }
            }
            block_y += block.spacing_before + inset.top +
                       block_layout.height + inset.bottom +
                       block.spacing_after;
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_hit_tester_link_at(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_desc *desc, float max_width, float x, float y,
    bool *out_hit, const char **out_link, std::uint32_t *out_link_length) {
    if (!valid_hit_tester(tester) || desc == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->block_count != 0 && desc->blocks == nullptr) ||
        out_hit == nullptr || out_link == nullptr ||
        out_link_length == nullptr || !std::isfinite(max_width) ||
        max_width <= 0.0f || !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_link = nullptr;
    *out_link_length = 0;
    return guarded([&] {
        float block_y = 0.0f;
        std::vector<libliui_core_text_run> runs;
        for (std::uint32_t i = 0; i < desc->block_count; ++i) {
            const libliui_ui_document_block &block = desc->blocks[i];
            if (!valid_block(block)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const BlockStyle style = block_style(block);
            if (is_image_block(block)) {
                libliui_ui_document_layout image_layout{};
                image_layout.struct_size = sizeof(image_layout);
                const libliui_result measured = measure_image_block_offscreen(
                    tester, block, max_width, &image_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                const float content_top = block_y + block.spacing_before;
                if (y >= content_top &&
                    y < content_top + image_layout.height) {
                    return image_link_at_offscreen(
                        tester, block, max_width, x, y - content_top,
                        out_hit, out_link, out_link_length);
                }
                block_y += block.spacing_before + image_layout.height +
                           block.spacing_after;
                continue;
            }
            if (is_table_block(block)) {
                libliui_ui_document_table_layout table_layout{};
                table_layout.struct_size = sizeof(table_layout);
                const libliui_result measured = measure_table_block_offscreen(
                    tester, block, max_width, &table_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                const float content_top = block_y + block.spacing_before;
                if (y >= content_top &&
                    y < content_top + table_layout.height) {
                    const libliui_ui_document_table_desc table =
                        table_descriptor(block, max_width);
                    return libliui::ui::detail::document_table_link_at_offscreen(
                        tester, &table, x - block.indent, y - content_top,
                        out_hit, out_link, out_link_length);
                }
                block_y += block.spacing_before + table_layout.height +
                           block.spacing_after;
                continue;
            }
            if (!is_table_block(block) && block.run_count == 0) {
                block_y += empty_block_height(block, style);
                continue;
            }
            const BlockInset inset = block_inset(style);
            const float content_top =
                block_y + block.spacing_before + inset.top;
            const float text_width =
                block_text_width(block, inset, max_width);
            if (text_width <= 0.0f) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const libliui_result build =
                build_runs(tester->theme, block, runs);
            if (build != LIBLIUI_RESULT_OK) {
                return build;
            }
            libliui_core_text_layout block_layout{};
            block_layout.struct_size = sizeof(block_layout);
            const libliui_result measured =
                libliui_core_text_context_measure(
                    tester->text, runs.data(),
                    static_cast<std::uint32_t>(runs.size()),
                    text_width, &block_layout);
            if (measured != LIBLIUI_RESULT_OK) {
                return measured;
            }
            if (y >= content_top &&
                y < content_top + block_layout.height) {
                bool hit = false;
                std::uint32_t tag = 0;
                const libliui_result hit_result =
                    libliui_core_text_context_hit_test(
                        tester->text, runs.data(),
                        static_cast<std::uint32_t>(runs.size()),
                        text_width, x - block.indent - inset.left,
                        y - content_top, &hit, &tag);
                if (hit_result != LIBLIUI_RESULT_OK) {
                    return hit_result;
                }
                if (hit && tag != 0) {
                    const std::uint32_t index = tag - 1;
                    if (index < block.run_count) {
                        const libliui_ui_document_run &run =
                            block.runs[index];
                        if (run.link_length != 0) {
                            *out_hit = true;
                            *out_link = run.link;
                            *out_link_length = run.link_length;
                            return LIBLIUI_RESULT_OK;
                        }
                    }
                }
            }
            block_y += block.spacing_before + inset.top +
                       block_layout.height + inset.bottom +
                       block.spacing_after;
        }
        return LIBLIUI_RESULT_OK;
    });
}
