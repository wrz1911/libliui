#include "libliui/core/text.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "text/grapheme.hpp"
#include "text_outline_internal.hpp"
#include "text/public_style.hpp"

namespace {

struct StoredRun {
    std::string text;
    std::string family;
    libliui_text_style style{};
    std::uint32_t tag = 0;
};

bool valid_style(const libliui_text_style &style) noexcept {
    return libliui::text::public_style::valid(style);
}

bool valid_runs(const libliui_core_text_run *runs,
                std::uint32_t run_count) noexcept {
    if (runs == nullptr || run_count == 0) {
        return false;
    }
    for (std::uint32_t i = 0; i < run_count; ++i) {
        const libliui_core_text_run &run = runs[i];
        if (run.struct_size < sizeof(run) || !valid_style(run.style) ||
            (run.utf8_length != 0 && run.utf8 == nullptr)) {
            return false;
        }
    }
    return true;
}

std::vector<libliui_core_text_run>
make_views(const std::vector<StoredRun> &runs) {
    std::vector<libliui_core_text_run> views;
    views.reserve(runs.size());
    for (const StoredRun &run : runs) {
        libliui_core_text_run view{};
        view.struct_size = sizeof(view);
        view.utf8 = run.text.empty() ? nullptr : run.text.data();
        view.utf8_length = static_cast<std::uint32_t>(run.text.size());
        view.style = run.style;
        view.style.family =
            run.family.empty() ? nullptr : run.family.data();
        view.style.family_length =
            static_cast<std::uint32_t>(run.family.size());
        view.tag = run.tag;
        views.push_back(view);
    }
    return views;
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

struct libliui_core_text {
    std::vector<StoredRun> runs;
    std::string utf8;
    float max_width = 0.0f;
};

extern "C" libliui_result
libliui_core_text_create(const libliui_core_text_run *runs,
                         std::uint32_t run_count, float max_width,
                         libliui_core_text **out_text) {
    if (out_text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_text = nullptr;
    if (!valid_runs(runs, run_count) || !std::isfinite(max_width) ||
        max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        auto text = std::make_unique<libliui_core_text>();
        text->runs.reserve(run_count);
        text->max_width = max_width;
        for (std::uint32_t i = 0; i < run_count; ++i) {
            const libliui_core_text_run &source = runs[i];
            StoredRun stored;
            if (source.utf8_length != 0) {
                stored.text.assign(source.utf8, source.utf8_length);
            }
            stored.style = source.style;
            stored.family =
                libliui::text::public_style::family(source.style);
            stored.tag = source.tag;
            text->runs.push_back(std::move(stored));
        }
        for (const StoredRun &stored : text->runs) {
            text->utf8 += stored.text;
        }
        *out_text = text.release();
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" void libliui_core_text_destroy(libliui_core_text *text) {
    delete text;
}

extern "C" libliui_result
libliui_core_text_get_max_width(const libliui_core_text *text,
                                float *out_max_width) {
    if (text == nullptr || out_max_width == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_max_width = text->max_width;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_text_get_utf8(const libliui_core_text *text,
                           const char **out_utf8, uint32_t *out_length) {
    if (text == nullptr || out_utf8 == nullptr || out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_utf8 = text->utf8.c_str();
    *out_length = static_cast<uint32_t>(text->utf8.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_text_measure(const libliui_core_text *text,
                          libliui_core_canvas *canvas,
                          libliui_core_text_layout *out_layout) {
    if (text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const auto views = make_views(text->runs);
        return libliui_core_canvas_measure_text_runs(
            canvas, views.data(), static_cast<std::uint32_t>(views.size()),
            text->max_width, out_layout);
    });
}

extern "C" libliui_result
libliui_core_text_draw(const libliui_core_text *text,
                       libliui_core_canvas *canvas, float x, float y,
                       libliui_core_text_layout *out_layout) {
    if (text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const auto views = make_views(text->runs);
        return libliui_core_canvas_draw_text_runs(
            canvas, x, y, views.data(), static_cast<std::uint32_t>(views.size()),
            text->max_width, out_layout);
    });
}

extern "C" libliui_result
libliui_core_text_hit_test(const libliui_core_text *text,
                           libliui_core_canvas *canvas, float x, float y,
                           bool *out_hit, std::uint32_t *out_tag) {
    if (text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const auto views = make_views(text->runs);
        return libliui_core_canvas_hit_test_text_runs(
            canvas, views.data(), static_cast<std::uint32_t>(views.size()),
            text->max_width, x, y, out_hit, out_tag);
    });
}

extern "C" libliui_result
libliui_core_text_position(const libliui_core_text *text,
                           libliui_core_canvas *canvas, float x, float y,
                           bool *out_hit, std::uint32_t *out_byte_offset) {
    if (text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const auto views = make_views(text->runs);
        return libliui_core_canvas_text_runs_position(
            canvas, views.data(), static_cast<std::uint32_t>(views.size()),
            text->max_width, x, y, out_hit, out_byte_offset);
    });
}

extern "C" libliui_result
libliui_core_text_selection(const libliui_core_text *text,
                            libliui_core_canvas *canvas,
                            std::uint32_t start_byte,
                            std::uint32_t end_byte,
                            libliui_core_text_rect_fn on_rect,
                            void *userdata) {
    if (text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const auto views = make_views(text->runs);
        return libliui_core_canvas_text_runs_selection(
            canvas, views.data(), static_cast<std::uint32_t>(views.size()),
            text->max_width, start_byte, end_byte, on_rect, userdata);
    });
}

extern "C" libliui_result
libliui_core_text_caret(const libliui_core_text *text,
                        libliui_core_canvas *canvas, std::uint32_t byte_offset,
                        std::uint32_t affinity,
                        libliui_core_text_caret_info *out_caret) {
    if (text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const auto views = make_views(text->runs);
        return libliui_core_canvas_text_runs_caret(
            canvas, views.data(), static_cast<std::uint32_t>(views.size()),
            text->max_width, byte_offset, affinity, out_caret);
    });
}

extern "C" libliui_result
libliui_core_text_outline(const libliui_core_text *text,
                          libliui_core_canvas *canvas, float x, float y,
                          libliui_core_path *out_path) {
    if (text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const auto views = make_views(text->runs);
        return libliui::core::detail::outline_text_runs(
            canvas, x, y, views.data(),
            static_cast<std::uint32_t>(views.size()), text->max_width,
            out_path);
    });
}

extern "C" libliui_result
libliui_core_text_outline_supported(const libliui_core_text *text,
                                    libliui_core_canvas *canvas,
                                    bool *out_supported) {
    if (text == nullptr || out_supported == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const auto views = make_views(text->runs);
        return libliui::core::detail::outline_text_runs_supported(
            canvas, views.data(),
            static_cast<std::uint32_t>(views.size()), text->max_width,
            out_supported);
    });
}

extern "C" libliui_result
libliui_core_text_grapheme_next(const char *utf8, std::uint32_t length,
                                std::uint32_t offset,
                                std::uint32_t *out_offset) {
    if (out_offset == nullptr ||
        (length != 0 && utf8 == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string_view text =
        utf8 == nullptr ? std::string_view{} : std::string_view(utf8, length);
    *out_offset = static_cast<std::uint32_t>(
        libliui::text::grapheme::next(text, offset));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_text_grapheme_prev(const char *utf8, std::uint32_t length,
                                std::uint32_t offset,
                                std::uint32_t *out_offset) {
    if (out_offset == nullptr ||
        (length != 0 && utf8 == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string_view text =
        utf8 == nullptr ? std::string_view{} : std::string_view(utf8, length);
    *out_offset = static_cast<std::uint32_t>(
        libliui::text::grapheme::prev(text, offset));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_text_grapheme_floor(const char *utf8, std::uint32_t length,
                                 std::uint32_t offset,
                                 std::uint32_t *out_offset) {
    if (out_offset == nullptr ||
        (length != 0 && utf8 == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string_view text =
        utf8 == nullptr ? std::string_view{} : std::string_view(utf8, length);
    *out_offset = static_cast<std::uint32_t>(
        libliui::text::grapheme::floor(text, offset));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_text_grapheme_ceil(const char *utf8, std::uint32_t length,
                                std::uint32_t offset,
                                std::uint32_t *out_offset) {
    if (out_offset == nullptr ||
        (length != 0 && utf8 == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string_view text =
        utf8 == nullptr ? std::string_view{} : std::string_view(utf8, length);
    *out_offset = static_cast<std::uint32_t>(
        libliui::text::grapheme::ceil(text, offset));
    return LIBLIUI_RESULT_OK;
}
