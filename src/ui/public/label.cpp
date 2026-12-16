#include "libliui/ui/label.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace {

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return (text != nullptr && length != 0) || (text == nullptr && length == 0);
}

bool valid_desc(const libliui_ui_label_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           valid_text(desc->text, desc->text_length) &&
           desc->role <= LIBLIUI_UI_TEXT_MICRO &&
           desc->color <= LIBLIUI_UI_THEME_COLOR_WATER &&
           desc->align <= LIBLIUI_UI_LABEL_ALIGN_RIGHT;
}

libliui_result label_metrics(const libliui_ui_canvas *canvas,
                             const libliui_ui_label_desc *desc,
                             libliui_core_text_metrics *out_metrics) {
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, static_cast<libliui_ui_text_role>(desc->role),
        static_cast<libliui_ui_theme_color_token>(desc->color), &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    out_metrics->struct_size = sizeof(*out_metrics);
    return libliui_core_canvas_text_metrics(canvas->core, &style,
                                            out_metrics);
}

std::uint32_t line_count(std::string_view text) noexcept {
    if (text.empty()) {
        return 0;
    }
    std::uint32_t count = 1;
    for (const char c : text) {
        if (c == '\n') {
            ++count;
        }
    }
    return count;
}

} // namespace

extern "C" libliui_result
libliui_ui_label_measure(const libliui_ui_canvas *canvas,
                         const libliui_ui_label_desc *desc,
                         float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->text_length == 0) {
        *out_width = 0.0f;
        *out_height = 0.0f;
        return LIBLIUI_RESULT_OK;
    }
    libliui_core_text_metrics metrics{};
    libliui_result result = label_metrics(canvas, desc, &metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const std::string_view text(desc->text, desc->text_length);
    float max_width = 0.0f;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::size_t length =
            end == std::string_view::npos ? text.size() - start : end - start;
        if (length != 0) {
            float line_width = 0.0f;
            result = libliui_ui_canvas_measure_text(
                canvas, text.data() + start,
                static_cast<std::uint32_t>(length),
                static_cast<libliui_ui_text_role>(desc->role),
                static_cast<libliui_ui_theme_color_token>(desc->color),
                &line_width);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            max_width = std::max(max_width, line_width);
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    *out_width = max_width;
    *out_height =
        static_cast<float>(line_count(text)) * metrics.line_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_label_draw(const libliui_ui_canvas *canvas,
                      const libliui_ui_label_desc *desc,
                      libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect) ||
        desc->text_length == 0) {
        return !valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)
                   ? LIBLIUI_RESULT_INVALID_ARGUMENT
                   : LIBLIUI_RESULT_OK;
    }
    libliui_core_text_metrics metrics{};
    libliui_result result = label_metrics(canvas, desc, &metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_core_canvas_push_clip(canvas->core, rect);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    auto finish = [&](libliui_result value) {
        const libliui_result popped =
            libliui_core_canvas_pop_clip(canvas->core);
        return value != LIBLIUI_RESULT_OK ? value : popped;
    };
    const std::string_view text(desc->text, desc->text_length);
    std::size_t start = 0;
    std::uint32_t line = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::size_t length =
            end == std::string_view::npos ? text.size() - start : end - start;
        if (length != 0) {
            float line_width = 0.0f;
            result = libliui_ui_canvas_measure_text(
                canvas, text.data() + start,
                static_cast<std::uint32_t>(length),
                static_cast<libliui_ui_text_role>(desc->role),
                static_cast<libliui_ui_theme_color_token>(desc->color),
                &line_width);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
            float x = rect.x;
            if (desc->align == LIBLIUI_UI_LABEL_ALIGN_CENTER) {
                x = rect.x + (rect.width - line_width) * 0.5f;
            } else if (desc->align == LIBLIUI_UI_LABEL_ALIGN_RIGHT) {
                x = rect.x + rect.width - line_width;
            }
            const float baseline =
                rect.y + static_cast<float>(line) * metrics.line_height +
                (metrics.line_height - metrics.ascent - metrics.descent) *
                    0.5f +
                metrics.ascent;
            result = libliui_ui_canvas_draw_text(
                canvas, x, baseline, text.data() + start,
                static_cast<std::uint32_t>(length),
                static_cast<libliui_ui_text_role>(desc->role),
                static_cast<libliui_ui_theme_color_token>(desc->color));
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        ++line;
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return finish(LIBLIUI_RESULT_OK);
}
