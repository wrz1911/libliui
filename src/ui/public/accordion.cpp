#include "libliui/ui/accordion.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "libliui/ui/label.h"

namespace {

constexpr float outer_padding = 8.0f;
constexpr float header_height = 36.0f;
constexpr float body_padding = 12.0f;
constexpr float body_gap_top = 4.0f;
constexpr float body_gap_bottom = 8.0f;
constexpr float icon_size = 16.0f;
constexpr float default_width = 360.0f;
constexpr float min_width = 160.0f;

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
    return (text != nullptr && length != 0) ||
           (text == nullptr && length == 0);
}

bool valid_flags(std::uint32_t flags) noexcept {
    constexpr std::uint32_t known =
        LIBLIUI_UI_ACCORDION_SECTION_EXPANDED |
        LIBLIUI_UI_ACCORDION_SECTION_DISABLED;
    return (flags & ~known) == 0;
}

bool valid_desc(const libliui_ui_accordion_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->section_count == 0 || desc->labels == nullptr ||
        desc->label_lengths == nullptr || desc->bodies == nullptr ||
        desc->body_lengths == nullptr || desc->flags == nullptr ||
        !std::isfinite(desc->width) || desc->width < 0.0f) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->section_count; ++i) {
        if (!valid_text(desc->labels[i], desc->label_lengths[i]) ||
            desc->label_lengths[i] == 0 ||
            !valid_text(desc->bodies[i], desc->body_lengths[i]) ||
            !valid_flags(desc->flags[i])) {
            return false;
        }
    }
    return desc->hovered >= -1 && desc->focused >= -1 &&
           (desc->hovered < 0 ||
            static_cast<std::uint32_t>(desc->hovered) <
                desc->section_count) &&
           (desc->focused < 0 ||
            static_cast<std::uint32_t>(desc->focused) <
                desc->section_count);
}

float accordion_width(const libliui_ui_accordion_desc *desc) noexcept {
    return desc->width > 0.0f
               ? std::max(min_width, desc->width)
               : default_width;
}

libliui_result body_metrics(const libliui_ui_canvas *canvas,
                            const char *body, std::uint32_t length,
                            libliui_core_text_metrics *out_metrics) {
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_BODY,
        LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    out_metrics->struct_size = sizeof(*out_metrics);
    if (length == 0) {
        out_metrics->ascent = 0.0f;
        out_metrics->descent = 0.0f;
        out_metrics->line_height = 0.0f;
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = body;
    label.text_length = length;
    label.role = LIBLIUI_UI_TEXT_BODY;
    label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    float width = 0.0f;
    return libliui_ui_label_measure(canvas, &label, &width,
                                    &out_metrics->line_height);
}

} // namespace

extern "C" libliui_result
libliui_ui_accordion_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_accordion_desc *desc,
                             float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float height = outer_padding * 2.0f;
    for (std::uint32_t i = 0; i < desc->section_count; ++i) {
        height += header_height;
        if ((desc->flags[i] &
             LIBLIUI_UI_ACCORDION_SECTION_EXPANDED) == 0) {
            continue;
        }
        if (desc->body_lengths[i] == 0) {
            continue;
        }
        libliui_core_text_metrics metrics{};
        const libliui_result result = body_metrics(
            canvas, desc->bodies[i], desc->body_lengths[i], &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        height += body_gap_top + metrics.line_height + body_gap_bottom;
    }
    *out_width = accordion_width(desc);
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_accordion_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_accordion_desc *desc,
                          libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_result result = LIBLIUI_RESULT_OK;
    const float radius = std::min(rect.height * 0.5f, 12.0f);
    result = libliui_ui_canvas_draw_shadow(
        canvas,
        libliui_rect{rect.x, rect.y + 4.0f, rect.width, rect.height},
        radius, 16.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, radius, 1.0f,
        LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_text_style label_style{};
    result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT, &label_style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics label_metrics{};
    label_metrics.struct_size = sizeof(label_metrics);
    result = libliui_core_canvas_text_metrics(canvas->core, &label_style,
                                              &label_metrics);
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
    float y = rect.y + outer_padding;
    const float x = rect.x + outer_padding;
    const float content_width =
        std::max(0.0f, rect.width - outer_padding * 2.0f);
    for (std::uint32_t i = 0; i < desc->section_count; ++i) {
        const std::uint32_t flags = desc->flags[i];
        const bool expanded =
            (flags & LIBLIUI_UI_ACCORDION_SECTION_EXPANDED) != 0;
        const bool disabled =
            (flags & LIBLIUI_UI_ACCORDION_SECTION_DISABLED) != 0;
        const bool hovered = static_cast<int>(i) == desc->hovered;
        const bool focused = static_cast<int>(i) == desc->focused;
        const libliui_rect header{x, y, content_width, header_height};
        if ((hovered || focused) && !disabled) {
            result = libliui_ui_canvas_fill(
                canvas, header, 8.0f, LIBLIUI_UI_THEME_COLOR_HOVER);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        const libliui_ui_theme_color_token text_color =
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                     : LIBLIUI_UI_THEME_COLOR_TEXT;
        const float baseline =
            y + (header_height - label_metrics.line_height) * 0.5f +
            (label_metrics.line_height - label_metrics.ascent -
             label_metrics.descent) *
                0.5f +
            label_metrics.ascent;
        result = libliui_ui_canvas_draw_text(
            canvas, x + body_padding, baseline, desc->labels[i],
            desc->label_lengths[i], LIBLIUI_UI_TEXT_LABEL, text_color);
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        const std::string_view chevron =
            expanded ? std::string_view("chevron-down")
                     : std::string_view("chevron-right");
        result = libliui_ui_canvas_draw_icon(
            canvas, chevron.data(),
            static_cast<std::uint32_t>(chevron.size()),
            libliui_rect{x + content_width - body_padding - icon_size,
                         y + (header_height - icon_size) * 0.5f,
                         icon_size, icon_size},
            disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                     : LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        result = libliui_ui_canvas_draw_separator(
            canvas,
            libliui_rect{x + body_padding, y + header_height - 1.0f,
                         std::max(0.0f, content_width - body_padding * 2.0f),
                         1.0f});
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        if (focused && !disabled) {
            result = libliui_ui_canvas_draw_focus_ring(canvas, header);
            if (result != LIBLIUI_RESULT_OK) {
                return finish(result);
            }
        }
        y += header_height;
        if (!expanded || desc->body_lengths[i] == 0) {
            continue;
        }
        libliui_core_text_metrics metrics{};
        result = body_metrics(canvas, desc->bodies[i],
                              desc->body_lengths[i], &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        y += body_gap_top;
        libliui_ui_label_desc body{};
        body.struct_size = sizeof(body);
        body.text = desc->bodies[i];
        body.text_length = desc->body_lengths[i];
        body.role = LIBLIUI_UI_TEXT_BODY;
        body.color = disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                              : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        body.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
        result = libliui_ui_label_draw(
            canvas, &body,
            libliui_rect{x + body_padding, y,
                         std::max(0.0f, content_width -
                                            body_padding * 2.0f),
                         metrics.line_height});
        if (result != LIBLIUI_RESULT_OK) {
            return finish(result);
        }
        y += metrics.line_height + body_gap_bottom;
    }
    return finish(LIBLIUI_RESULT_OK);
}
