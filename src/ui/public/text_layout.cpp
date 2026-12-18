#include "libliui/ui/text_layout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <string_view>

#include "libliui/ui/canvas.h"

struct libliui_ui_text_layout {
    const libliui_ui_theme *theme = nullptr;
    libliui_core_text_context *text = nullptr;
};

namespace {

struct EditView {
    std::string_view text;
    std::string_view preedit;
    std::size_t anchor = 0;
    std::size_t cursor = 0;
    std::int32_t preedit_cursor = -1;
};

struct Composed {
    std::string storage;
    std::string_view shown;
    std::size_t pre_begin = 0;
    std::size_t pre_end = 0;
    std::size_t caret = 0;
};

bool valid_layout(const libliui_ui_text_layout *layout) noexcept {
    return layout != nullptr && layout->theme != nullptr &&
           layout->text != nullptr;
}

bool read_edit_view(const libliui_ui_text_edit *edit, EditView &view) {
    if (edit == nullptr) {
        return false;
    }
    const char *text = nullptr;
    std::uint32_t text_length = 0;
    if (libliui_ui_text_edit_get_text(edit, &text, &text_length) !=
        LIBLIUI_RESULT_OK) {
        return false;
    }
    view.text = text == nullptr ? std::string_view{}
                                : std::string_view(text, text_length);
    const char *preedit = nullptr;
    std::uint32_t preedit_length = 0;
    std::int32_t preedit_cursor = -1;
    if (libliui_ui_text_edit_get_preedit(edit, &preedit, &preedit_length,
                                         &preedit_cursor) !=
        LIBLIUI_RESULT_OK) {
        return false;
    }
    view.preedit =
        preedit == nullptr ? std::string_view{}
                           : std::string_view(preedit, preedit_length);
    view.preedit_cursor = preedit_cursor;
    std::uint32_t anchor = 0;
    std::uint32_t cursor = 0;
    if (libliui_ui_text_edit_get_selection(edit, &anchor, &cursor) !=
        LIBLIUI_RESULT_OK) {
        return false;
    }
    view.anchor = std::min<std::size_t>(anchor, view.text.size());
    view.cursor = std::min<std::size_t>(cursor, view.text.size());
    return true;
}

Composed compose(const EditView &view) {
    Composed result;
    result.pre_begin = view.cursor;
    result.pre_end = view.cursor;
    result.caret = view.cursor;
    if (view.preedit.empty()) {
        result.shown = view.text;
        return result;
    }
    result.storage.reserve(view.text.size() + view.preedit.size());
    result.storage.append(view.text.substr(0, view.cursor));
    result.storage.append(view.preedit);
    result.storage.append(view.text.substr(view.cursor));
    result.shown = result.storage;
    result.pre_end = view.cursor + view.preedit.size();
    if (view.preedit_cursor >= 0) {
        const std::size_t offset = static_cast<std::size_t>(
            view.preedit_cursor);
        result.caret =
            result.pre_begin + std::min(offset, view.preedit.size());
    } else {
        result.caret = result.pre_begin;
    }
    return result;
}

std::size_t shown_to_base(const Composed &composed, std::size_t offset) {
    if (composed.pre_end <= composed.pre_begin) {
        return offset;
    }
    if (offset <= composed.pre_begin) {
        return offset;
    }
    if (offset < composed.pre_end) {
        return composed.pre_begin;
    }
    return offset - (composed.pre_end - composed.pre_begin);
}

libliui_result resolve_style(const libliui_ui_text_layout *layout,
                             std::uint32_t role,
                             libliui_text_style &style) {
    if (!valid_layout(layout)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_ui_canvas_text_style(
        layout->theme, role, LIBLIUI_UI_THEME_COLOR_TEXT, &style);
}

libliui_core_text_run make_run(const Composed &composed,
                               const libliui_text_style &style) {
    libliui_core_text_run run{};
    run.struct_size = sizeof(run);
    run.utf8 = composed.shown.empty()
                   ? nullptr
                   : composed.shown.data();
    run.utf8_length =
        static_cast<std::uint32_t>(composed.shown.size());
    run.style = style;
    return run;
}

struct RectForwarder {
    libliui_ui_text_layout_rect_fn callback = nullptr;
    void *userdata = nullptr;
};

void LIBLIUI_CALL forward_rect(void *userdata, libliui_rect rect) {
    auto *forwarder = static_cast<RectForwarder *>(userdata);
    forwarder->callback(forwarder->userdata, rect);
}

} // namespace

extern "C" libliui_result
libliui_ui_text_layout_create(const libliui_ui_theme *theme,
                              libliui_ui_text_layout **out_layout) {
    if (theme == nullptr || out_layout == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_layout = nullptr;
    try {
        auto layout = std::make_unique<libliui_ui_text_layout>();
        layout->theme = theme;
        const libliui_result created =
            libliui_core_text_context_create(&layout->text);
        if (created != LIBLIUI_RESULT_OK) {
            return created;
        }
        *out_layout = layout.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_ui_text_layout_destroy(libliui_ui_text_layout *layout) {
    if (layout == nullptr) {
        return;
    }
    libliui_core_text_context_destroy(layout->text);
    delete layout;
}

extern "C" libliui_result
libliui_ui_text_layout_measure(
    const libliui_ui_text_layout *layout,
    const libliui_ui_text_edit *edit, std::uint32_t role, float max_width,
    libliui_ui_text_layout_metrics *out_metrics) {
    if (!valid_layout(layout) || edit == nullptr ||
        out_metrics == nullptr ||
        out_metrics->struct_size < sizeof(*out_metrics) ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        EditView view;
        if (!read_edit_view(edit, view)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        libliui_text_style style{};
        const libliui_result styled =
            resolve_style(layout, role, style);
        if (styled != LIBLIUI_RESULT_OK) {
            return styled;
        }
        const Composed composed = compose(view);
        const libliui_core_text_run run = make_run(composed, style);
        libliui_core_text_layout measured{};
        measured.struct_size = sizeof(measured);
        const libliui_result result = libliui_core_text_context_measure(
            layout->text, &run, 1, max_width, &measured);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        out_metrics->width = measured.width;
        out_metrics->height = measured.height;
        out_metrics->line_count = measured.line_count;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_layout_caret(const libliui_ui_text_layout *layout,
                             const libliui_ui_text_edit *edit,
                             std::uint32_t role, float max_width,
                             std::uint32_t affinity,
                             libliui_rect *out_rect) {
    if (!valid_layout(layout) || edit == nullptr || out_rect == nullptr ||
        !std::isfinite(max_width) || max_width <= 0.0f ||
        (affinity != LIBLIUI_CORE_TEXT_AFFINITY_NEXT &&
         affinity != LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        EditView view;
        if (!read_edit_view(edit, view)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        libliui_text_style style{};
        const libliui_result styled =
            resolve_style(layout, role, style);
        if (styled != LIBLIUI_RESULT_OK) {
            return styled;
        }
        const Composed composed = compose(view);
        const libliui_core_text_run run = make_run(composed, style);
        libliui_core_text_caret_info caret{};
        caret.struct_size = sizeof(caret);
        const libliui_result result =
            libliui_core_text_context_text_runs_caret(
                layout->text, &run, 1, max_width,
                static_cast<std::uint32_t>(composed.caret), affinity,
                &caret);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        *out_rect = caret.rect;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_layout_selection(
    const libliui_ui_text_layout *layout,
    const libliui_ui_text_edit *edit, std::uint32_t role, float max_width,
    libliui_ui_text_layout_rect_fn on_rect, void *userdata) {
    if (!valid_layout(layout) || edit == nullptr || on_rect == nullptr ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        EditView view;
        if (!read_edit_view(edit, view)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (view.anchor == view.cursor) {
            return LIBLIUI_RESULT_OK;
        }
        libliui_text_style style{};
        const libliui_result styled =
            resolve_style(layout, role, style);
        if (styled != LIBLIUI_RESULT_OK) {
            return styled;
        }
        const Composed composed = compose(view);
        const libliui_core_text_run run = make_run(composed, style);
        std::size_t start = std::min(view.anchor, view.cursor);
        std::size_t end = std::max(view.anchor, view.cursor);
        if (composed.pre_end > composed.pre_begin &&
            view.cursor == start) {
            const std::size_t preedit =
                composed.pre_end - composed.pre_begin;
            start += preedit;
            end += preedit;
        }
        RectForwarder forwarder{on_rect, userdata};
        return libliui_core_text_context_text_runs_selection(
            layout->text, &run, 1, max_width,
            static_cast<std::uint32_t>(start),
            static_cast<std::uint32_t>(end), &forward_rect, &forwarder);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_layout_position_at(
    const libliui_ui_text_layout *layout,
    const libliui_ui_text_edit *edit, std::uint32_t role, float max_width,
    float x, float y, bool *out_hit, std::uint32_t *out_byte_offset,
    std::uint32_t *out_affinity) {
    if (!valid_layout(layout) || edit == nullptr || out_hit == nullptr ||
        out_byte_offset == nullptr || out_affinity == nullptr ||
        !std::isfinite(max_width) || max_width <= 0.0f ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_byte_offset = 0;
    *out_affinity = LIBLIUI_CORE_TEXT_AFFINITY_NEXT;
    try {
        EditView view;
        if (!read_edit_view(edit, view)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        libliui_text_style style{};
        const libliui_result styled =
            resolve_style(layout, role, style);
        if (styled != LIBLIUI_RESULT_OK) {
            return styled;
        }
        const Composed composed = compose(view);
        const libliui_core_text_run run = make_run(composed, style);
        bool hit = false;
        std::uint32_t shown_offset = 0;
        const libliui_result result =
            libliui_core_text_context_text_runs_position(
                layout->text, &run, 1, max_width, x, y, &hit,
                &shown_offset);
        if (result != LIBLIUI_RESULT_OK || !hit) {
            return result;
        }
        *out_hit = true;
        *out_byte_offset = static_cast<std::uint32_t>(
            shown_to_base(composed, shown_offset));
        libliui_core_text_caret_info next_caret{};
        libliui_core_text_caret_info previous_caret{};
        next_caret.struct_size = sizeof(next_caret);
        previous_caret.struct_size = sizeof(previous_caret);
        const libliui_result next_result =
            libliui_core_text_context_text_runs_caret(
                layout->text, &run, 1, max_width, shown_offset,
                LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &next_caret);
        const libliui_result previous_result =
            libliui_core_text_context_text_runs_caret(
                layout->text, &run, 1, max_width, shown_offset,
                LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS, &previous_caret);
        if (next_result == LIBLIUI_RESULT_OK &&
            previous_result == LIBLIUI_RESULT_OK) {
            const float next_distance = std::abs(next_caret.rect.x - x);
            const float previous_distance =
                std::abs(previous_caret.rect.x - x);
            *out_affinity = previous_distance < next_distance
                                ? LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS
                                : LIBLIUI_CORE_TEXT_AFFINITY_NEXT;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
