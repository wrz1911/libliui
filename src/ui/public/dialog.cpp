#include "libliui/ui/dialog.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "libliui/ui/button.h"

namespace {

constexpr float dialog_width = 400.0f;
constexpr float pad_x = 28.0f;
constexpr float pad_y = 24.0f;
constexpr float title_gap = 8.0f;
constexpr float detail_button_gap = 16.0f;
constexpr float button_height = 40.0f;
constexpr float button_gap = 8.0f;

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

bool valid_desc(const libliui_ui_dialog_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->title != nullptr && desc->title_length != 0 &&
           valid_text(desc->detail, desc->detail_length) &&
           valid_text(desc->action, desc->action_length) &&
           valid_text(desc->cancel, desc->cancel_length);
}

float theme_radius(const libliui_ui_theme *theme) {
    float radius = 0.0f;
    if (libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                &radius) != LIBLIUI_RESULT_OK) {
        return 0.0f;
    }
    return std::max(0.0f, radius);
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

libliui_result button_width(const libliui_ui_canvas *canvas,
                            const char *label, std::uint32_t length,
                            std::uint32_t kind, float *out_width) {
    if (length == 0) {
        *out_width = 0.0f;
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_button_desc button{};
    button.struct_size = sizeof(button);
    button.label = label;
    button.label_length = length;
    button.kind = kind;
    button.height = button_height;
    float height = 0.0f;
    return libliui_ui_button_measure(canvas, &button, out_width, &height);
}

} // namespace

extern "C" libliui_result
libliui_ui_dialog_measure(const libliui_ui_canvas *canvas,
                          const libliui_ui_dialog_desc *desc,
                          float *out_width,
                          float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_text_style title_style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_TITLE, LIBLIUI_UI_THEME_COLOR_TEXT,
        &title_style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_text_style detail_style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &detail_style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics title_metrics{};
    title_metrics.struct_size = sizeof(title_metrics);
    result = libliui_core_canvas_text_metrics(canvas->core, &title_style,
                                              &title_metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics detail_metrics{};
    detail_metrics.struct_size = sizeof(detail_metrics);
    result = libliui_core_canvas_text_metrics(canvas->core, &detail_style,
                                              &detail_metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float action_width = 0.0f;
    float cancel_width = 0.0f;
    result = button_width(canvas, desc->action, desc->action_length,
                          LIBLIUI_UI_BUTTON_PRIMARY, &action_width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = button_width(canvas, desc->cancel, desc->cancel_length,
                          LIBLIUI_UI_BUTTON_GHOST, &cancel_width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const std::uint32_t lines = line_count(
        desc->detail_length != 0
            ? std::string_view(desc->detail, desc->detail_length)
            : std::string_view{});
    float height = pad_y * 2.0f + title_metrics.line_height;
    if (lines != 0) {
        height += title_gap +
                  static_cast<float>(lines) * detail_metrics.line_height;
    }
    const float button_widths = action_width + cancel_width +
                                ((action_width > 0.0f && cancel_width > 0.0f)
                                     ? button_gap
                                     : 0.0f);
    if (button_widths > 0.0f) {
        height += detail_button_gap + button_height;
    }
    *out_width = dialog_width;
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_dialog_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_dialog_desc *desc,
                       libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float radius = std::min(rect.height * 0.5f,
                                  theme_radius(canvas->theme) + 4.0f);
    libliui_result result = libliui_ui_canvas_draw_shadow(
        canvas, libliui_rect{rect.x, rect.y + 12.0f, rect.width, rect.height},
        radius, 56.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_draw_shadow(
        canvas, libliui_rect{rect.x, rect.y + 2.0f, rect.width, rect.height},
        radius, 4.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_fill(canvas, rect, radius,
                                    LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(canvas, rect, radius, 1.0f,
                                      LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_text_style title_style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_TITLE, LIBLIUI_UI_THEME_COLOR_TEXT,
        &title_style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_text_style detail_style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &detail_style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics title_metrics{};
    title_metrics.struct_size = sizeof(title_metrics);
    result = libliui_core_canvas_text_metrics(canvas->core, &title_style,
                                              &title_metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics detail_metrics{};
    detail_metrics.struct_size = sizeof(detail_metrics);
    result = libliui_core_canvas_text_metrics(canvas->core, &detail_style,
                                              &detail_metrics);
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
    const float content_x = rect.x + pad_x;
    const float title_top = rect.y + pad_y;
    const float title_baseline =
        title_top + (title_metrics.line_height - title_metrics.ascent -
                     title_metrics.descent) * 0.5f + title_metrics.ascent;
    result = libliui_ui_canvas_draw_text(
        canvas, content_x, title_baseline, desc->title, desc->title_length,
        LIBLIUI_UI_TEXT_TITLE, LIBLIUI_UI_THEME_COLOR_TEXT);
    if (result != LIBLIUI_RESULT_OK) {
        return finish(result);
    }
    float detail_top = title_top + title_metrics.line_height + title_gap;
    if (desc->detail_length != 0) {
        const std::string_view detail(desc->detail, desc->detail_length);
        std::size_t start = 0;
        std::uint32_t line = 0;
        while (start <= detail.size()) {
            const std::size_t end = detail.find('\n', start);
            const std::size_t length =
                end == std::string_view::npos ? detail.size() - start
                                              : end - start;
            if (length != 0) {
                const float baseline =
                    detail_top +
                    static_cast<float>(line) * detail_metrics.line_height +
                    (detail_metrics.line_height - detail_metrics.ascent -
                     detail_metrics.descent) * 0.5f +
                    detail_metrics.ascent;
                result = libliui_ui_canvas_draw_text(
                    canvas, content_x, baseline, detail.data() + start,
                    static_cast<std::uint32_t>(length),
                    LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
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
    }
    float action_width = 0.0f;
    float cancel_width = 0.0f;
    result = button_width(canvas, desc->action, desc->action_length,
                          LIBLIUI_UI_BUTTON_PRIMARY, &action_width);
    if (result != LIBLIUI_RESULT_OK) {
        return finish(result);
    }
    result = button_width(canvas, desc->cancel, desc->cancel_length,
                          LIBLIUI_UI_BUTTON_GHOST, &cancel_width);
    if (result != LIBLIUI_RESULT_OK) {
        return finish(result);
    }
    const float button_y = rect.y + rect.height - pad_y - button_height;
    float button_x = rect.x + rect.width - pad_x -
                     (action_width + cancel_width +
                      (action_width > 0.0f && cancel_width > 0.0f
                           ? button_gap
                           : 0.0f));
    if (cancel_width > 0.0f) {
        libliui_ui_button_desc cancel{};
        cancel.struct_size = sizeof(cancel);
        cancel.label = desc->cancel;
        cancel.label_length = desc->cancel_length;
        cancel.kind = LIBLIUI_UI_BUTTON_GHOST;
        cancel.height = button_height;
        result = libliui_ui_button_draw(
            canvas, &cancel,
            libliui_rect{button_x, button_y, cancel_width, button_height});
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        button_x += cancel_width + button_gap;
    }
    if (action_width > 0.0f) {
        libliui_ui_button_desc action{};
        action.struct_size = sizeof(action);
        action.label = desc->action;
        action.label_length = desc->action_length;
        action.kind = LIBLIUI_UI_BUTTON_PRIMARY;
        action.height = button_height;
        result = libliui_ui_button_draw(
            canvas, &action,
            libliui_rect{button_x, button_y, action_width, button_height});
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
    }
    return finish(LIBLIUI_RESULT_OK);
}
