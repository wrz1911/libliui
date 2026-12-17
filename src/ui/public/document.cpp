#include "libliui/ui/document.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>
#include <vector>

#include "libliui/core/text_layout.h"

namespace {

constexpr std::uint32_t known_run_flags =
    LIBLIUI_UI_DOCUMENT_RUN_BOLD | LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE;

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
    return block.struct_size >= sizeof(block) &&
           (block.run_count == 0 || block.runs != nullptr) &&
           std::isfinite(block.spacing_before) &&
           block.spacing_before >= 0.0f &&
           std::isfinite(block.spacing_after) &&
           block.spacing_after >= 0.0f && std::isfinite(block.indent) &&
           block.indent >= 0.0f;
}

libliui_result build_runs(const libliui_ui_canvas *canvas,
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
            canvas->theme, run.role, run.color, &base);
        if (style_result != LIBLIUI_RESULT_OK) {
            return style_result;
        }
        libliui_core_text_run core_run{};
        core_run.struct_size = sizeof(core_run);
        core_run.utf8 = run.utf8;
        core_run.utf8_length = run.utf8_length;
        core_run.style = base;
        core_run.style.flags = run.flags & known_run_flags;
        core_run.tag = i + 1;
        out.push_back(core_run);
    }
    return LIBLIUI_RESULT_OK;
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
            if (block.run_count != 0) {
                if (block.indent >= max_width) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const libliui_result build =
                    build_runs(canvas, block, runs);
                if (build != LIBLIUI_RESULT_OK) {
                    return build;
                }
                libliui_core_text_layout block_layout{};
                block_layout.struct_size = sizeof(block_layout);
                const libliui_result measured =
                    libliui_core_canvas_measure_text_runs(
                        canvas->core, runs.data(),
                        static_cast<std::uint32_t>(runs.size()),
                        max_width - block.indent, &block_layout);
                if (measured != LIBLIUI_RESULT_OK) {
                    return measured;
                }
                width = std::max(width, block.indent + block_layout.width);
                height += block.spacing_before + block_layout.height +
                          block.spacing_after;
                lines += block_layout.line_count;
            } else {
                height += block.spacing_before + block.spacing_after;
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
            if (block.run_count == 0) {
                y += block.spacing_before + block.spacing_after;
                continue;
            }
            if (block.indent >= rect.width) {
                result = LIBLIUI_RESULT_INVALID_ARGUMENT;
                break;
            }
            result = build_runs(canvas, block, runs);
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
            libliui_core_text_layout block_layout{};
            block_layout.struct_size = sizeof(block_layout);
            result = libliui_core_canvas_draw_text_runs(
                canvas->core, rect.x + block.indent,
                y + block.spacing_before, runs.data(),
                static_cast<std::uint32_t>(runs.size()),
                rect.width - block.indent, &block_layout);
            if (result != LIBLIUI_RESULT_OK) {
                break;
            }
            y += block.spacing_before + block_layout.height +
                 block.spacing_after;
        }
        const libliui_result popped =
            libliui_core_canvas_pop_clip(canvas->core);
        return result != LIBLIUI_RESULT_OK ? result : popped;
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
            const float content_top = block_y + block.spacing_before;
            if (block.run_count == 0) {
                block_y += block.spacing_before + block.spacing_after;
                continue;
            }
            if (block.indent >= max_width) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const libliui_result build =
                build_runs(canvas, block, runs);
            if (build != LIBLIUI_RESULT_OK) {
                return build;
            }
            libliui_core_text_layout block_layout{};
            block_layout.struct_size = sizeof(block_layout);
            const libliui_result measured =
                libliui_core_canvas_measure_text_runs(
                    canvas->core, runs.data(),
                    static_cast<std::uint32_t>(runs.size()),
                    max_width - block.indent, &block_layout);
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
                        max_width - block.indent, x - block.indent,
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
            block_y += block.spacing_before + block_layout.height +
                       block.spacing_after;
        }
        return LIBLIUI_RESULT_OK;
    });
}
