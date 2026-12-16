#include "libliui/ui/timeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "libliui/ui/label.h"

namespace {

constexpr float outer_padding = 8.0f;
constexpr float dot_size = 10.0f;
constexpr float time_gap = 10.0f;
constexpr float content_gap = 12.0f;
constexpr float body_gap = 4.0f;
constexpr float item_gap = 12.0f;
constexpr float default_width = 360.0f;
constexpr float min_time_width = 48.0f;
constexpr float max_time_width = 120.0f;
constexpr float title_dot_cap = 20.0f;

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
        LIBLIUI_UI_TIMELINE_ITEM_ACTIVE |
        LIBLIUI_UI_TIMELINE_ITEM_DISABLED;
    return (flags & ~known) == 0;
}

bool valid_desc(const libliui_ui_timeline_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->item_count == 0 || desc->times == nullptr ||
        desc->time_lengths == nullptr || desc->titles == nullptr ||
        desc->title_lengths == nullptr || desc->bodies == nullptr ||
        desc->body_lengths == nullptr || desc->flags == nullptr ||
        !std::isfinite(desc->width) || desc->width < 0.0f) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if (!valid_text(desc->times[i], desc->time_lengths[i]) ||
            !valid_text(desc->titles[i], desc->title_lengths[i]) ||
            desc->title_lengths[i] == 0 ||
            !valid_text(desc->bodies[i], desc->body_lengths[i]) ||
            !valid_flags(desc->flags[i])) {
            return false;
        }
    }
    return true;
}

libliui_result measure_label(const libliui_ui_canvas *canvas,
                             const char *text, std::uint32_t length,
                             std::uint32_t role, std::uint32_t color,
                             float *out_width, float *out_height) {
    if (length == 0) {
        *out_width = 0.0f;
        *out_height = 0.0f;
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = text;
    label.text_length = length;
    label.role = role;
    label.color = color;
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    return libliui_ui_label_measure(canvas, &label, out_width, out_height);
}

libliui_result measure_time_column(const libliui_ui_canvas *canvas,
                                   const libliui_ui_timeline_desc *desc,
                                   float *out_width) {
    float widest = 0.0f;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        float width = 0.0f;
        float height = 0.0f;
        const libliui_result result = measure_label(
            canvas, desc->times[i], desc->time_lengths[i],
            LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &width, &height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        widest = std::max(widest, width);
    }
    *out_width = std::clamp(widest, min_time_width, max_time_width);
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" libliui_result
libliui_ui_timeline_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_timeline_desc *desc,
                            float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float time_column = 0.0f;
    libliui_result result =
        measure_time_column(canvas, desc, &time_column);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float height = outer_padding * 2.0f;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        float width = 0.0f;
        float title_height = 0.0f;
        result = measure_label(canvas, desc->titles[i],
                               desc->title_lengths[i], LIBLIUI_UI_TEXT_LABEL,
                               LIBLIUI_UI_THEME_COLOR_TEXT, &width,
                               &title_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        float body_width = 0.0f;
        float body_height = 0.0f;
        result = measure_label(canvas, desc->bodies[i],
                               desc->body_lengths[i], LIBLIUI_UI_TEXT_BODY,
                               LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &body_width,
                               &body_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        height += title_height;
        if (body_height > 0.0f) {
            height += body_gap + body_height;
        }
        if (i + 1 < desc->item_count) {
            height += item_gap;
        }
    }
    *out_width = desc->width > 0.0f ? desc->width : default_width;
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_timeline_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_timeline_desc *desc,
                         libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float time_column = 0.0f;
    libliui_result result =
        measure_time_column(canvas, desc, &time_column);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float dot_center_x =
        rect.x + outer_padding + time_column + time_gap + dot_size * 0.5f;
    const float content_x =
        dot_center_x + dot_size * 0.5f + content_gap;
    const float content_width =
        std::max(0.0f, rect.x + rect.width - outer_padding - content_x);
    if (content_width <= 0.0f) {
        return LIBLIUI_RESULT_OK;
    }
    std::vector<float> title_heights(desc->item_count, 0.0f);
    std::vector<float> body_heights(desc->item_count, 0.0f);
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        float width = 0.0f;
        result = measure_label(canvas, desc->titles[i],
                               desc->title_lengths[i], LIBLIUI_UI_TEXT_LABEL,
                               LIBLIUI_UI_THEME_COLOR_TEXT, &width,
                               &title_heights[i]);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = measure_label(canvas, desc->bodies[i],
                               desc->body_lengths[i], LIBLIUI_UI_TEXT_BODY,
                               LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &width,
                               &body_heights[i]);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    std::vector<float> dots(desc->item_count, 0.0f);
    float y = rect.y + outer_padding;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        dots[i] = y + std::min(title_heights[i], title_dot_cap) * 0.5f;
        y += title_heights[i];
        if (body_heights[i] > 0.0f) {
            y += body_gap + body_heights[i];
        }
        if (i + 1 < desc->item_count) {
            y += item_gap;
        }
    }
    if (desc->item_count > 1) {
        result = libliui_ui_canvas_fill(
            canvas,
            libliui_rect{dot_center_x - 1.0f, dots.front(), 2.0f,
                         std::max(0.0f, dots.back() - dots.front())},
            1.0f, LIBLIUI_UI_THEME_COLOR_LINE);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    y = rect.y + outer_padding;
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        const std::uint32_t flags = desc->flags[i];
        const bool active =
            (flags & LIBLIUI_UI_TIMELINE_ITEM_ACTIVE) != 0;
        const bool disabled =
            (flags & LIBLIUI_UI_TIMELINE_ITEM_DISABLED) != 0;
        result = libliui_ui_canvas_fill(
            canvas,
            libliui_rect{dot_center_x - dot_size * 0.5f,
                         dots[i] - dot_size * 0.5f, dot_size, dot_size},
            dot_size * 0.5f,
            active ? LIBLIUI_UI_THEME_COLOR_ACCENT
            : disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                       : LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        libliui_ui_label_desc label{};
        label.struct_size = sizeof(label);
        label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
        if (desc->time_lengths[i] != 0) {
            label.text = desc->times[i];
            label.text_length = desc->time_lengths[i];
            label.role = LIBLIUI_UI_TEXT_CAPTION;
            label.color = disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                                   : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
            float time_width = 0.0f;
            float time_height = 0.0f;
            result = measure_label(canvas, desc->times[i],
                                   desc->time_lengths[i],
                                   LIBLIUI_UI_TEXT_CAPTION,
                                   LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
                                   &time_width, &time_height);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            result = libliui_ui_label_draw(
                canvas, &label,
                libliui_rect{rect.x + outer_padding, y, time_column,
                             time_height});
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        label.text = desc->titles[i];
        label.text_length = desc->title_lengths[i];
        label.role = LIBLIUI_UI_TEXT_LABEL;
        label.color = disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                               : LIBLIUI_UI_THEME_COLOR_TEXT;
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{content_x, y, content_width, title_heights[i]});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (desc->body_lengths[i] != 0) {
            label.text = desc->bodies[i];
            label.text_length = desc->body_lengths[i];
            label.role = LIBLIUI_UI_TEXT_BODY;
            label.color = disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                                   : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
            result = libliui_ui_label_draw(
                canvas, &label,
                libliui_rect{content_x, y + title_heights[i] + body_gap,
                             content_width, body_heights[i]});
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        y += title_heights[i];
        if (body_heights[i] > 0.0f) {
            y += body_gap + body_heights[i];
        }
        if (i + 1 < desc->item_count) {
            y += item_gap;
        }
    }
    return LIBLIUI_RESULT_OK;
}
