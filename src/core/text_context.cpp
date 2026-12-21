#include "libliui/core/text_layout.h"

#include <cstdint>
#include <memory>
#include <new>

#include "internal.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"

struct libliui_core_text_context {
    libliui::text::Fonts fonts;
    libliui::text::Shaper shaper;
    libliui::ui::Painter painter;
    libliui_core_canvas canvas;

    explicit libliui_core_text_context(
        const libliui::text::FontSpec &spec = {})
    : fonts(spec), shaper(fonts), painter(shaper, fonts) {
        canvas.painter = &painter;
        canvas.width = 1.0f;
        canvas.height = 1.0f;
        canvas.scale = 1.0f;
        canvas.active = true;
    }
};

extern "C" libliui_result
libliui_core_text_context_create(
    libliui_core_text_context **out_context) {
    if (out_context == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_context = nullptr;
    try {
        auto context = std::make_unique<libliui_core_text_context>();
        *out_context = context.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_text_context_create_with_fonts(
    const libliui_core_font_desc *fonts,
    libliui_core_text_context **out_context) {
    if (out_context == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_context = nullptr;
    libliui::text::FontSpec spec;
    if (!font_spec_from_desc(fonts, spec)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        auto context =
            std::make_unique<libliui_core_text_context>(spec);
        *out_context = context.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_core_text_context_destroy(libliui_core_text_context *context) {
    delete context;
}

extern "C" libliui_core_canvas *
libliui_core_text_context_canvas(libliui_core_text_context *context) {
    return context != nullptr ? &context->canvas : nullptr;
}

extern "C" libliui_result
libliui_core_text_context_measure(libliui_core_text_context *context,
                                  const libliui_core_text_run *runs,
                                  std::uint32_t run_count, float max_width,
                                  libliui_core_text_layout *out_layout) {
    if (context == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_core_canvas_measure_text_runs(
        &context->canvas, runs, run_count, max_width, out_layout);
}

extern "C" libliui_result
libliui_core_text_context_text_runs_lines(
    libliui_core_text_context *context, const libliui_core_text_run *runs,
    std::uint32_t run_count, float max_width,
    libliui_core_text_line_fn on_line, void *userdata) {
    if (context == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_core_canvas_text_runs_lines(
        &context->canvas, runs, run_count, max_width, on_line, userdata);
}

extern "C" libliui_result
libliui_core_text_context_hit_test(libliui_core_text_context *context,
                                   const libliui_core_text_run *runs,
                                   std::uint32_t run_count, float max_width,
                                   float x, float y, bool *out_hit,
                                   std::uint32_t *out_tag) {
    if (context == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_core_canvas_hit_test_text_runs(
        &context->canvas, runs, run_count, max_width, x, y, out_hit,
        out_tag);
}

extern "C" libliui_result
libliui_core_text_context_text_runs_position(
    libliui_core_text_context *context, const libliui_core_text_run *runs,
    std::uint32_t run_count, float max_width, float x, float y,
    bool *out_hit, std::uint32_t *out_byte_offset) {
    if (context == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_core_canvas_text_runs_position(
        &context->canvas, runs, run_count, max_width, x, y, out_hit,
        out_byte_offset);
}

extern "C" libliui_result
libliui_core_text_context_text_runs_selection(
    libliui_core_text_context *context, const libliui_core_text_run *runs,
    std::uint32_t run_count, float max_width, std::uint32_t start_byte,
    std::uint32_t end_byte, libliui_core_text_rect_fn on_rect,
    void *userdata) {
    if (context == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_core_canvas_text_runs_selection(
        &context->canvas, runs, run_count, max_width, start_byte, end_byte,
        on_rect, userdata);
}

extern "C" libliui_result
libliui_core_text_context_text_runs_caret(
    libliui_core_text_context *context, const libliui_core_text_run *runs,
    std::uint32_t run_count, float max_width, std::uint32_t byte_offset,
    std::uint32_t affinity, libliui_core_text_caret_info *out_caret) {
    if (context == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_core_canvas_text_runs_caret(
        &context->canvas, runs, run_count, max_width, byte_offset, affinity,
        out_caret);
}
