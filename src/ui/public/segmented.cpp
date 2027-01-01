#include "libliui/ui/segmented.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>
#include <vector>

namespace {

constexpr float default_height = 34.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_state(std::uint32_t state) noexcept {
    return (state & ~(LIBLIUI_UI_SEGMENTED_STATE_FOCUSED |
                      LIBLIUI_UI_SEGMENTED_STATE_DISABLED)) == 0;
}

bool valid_desc(const libliui_ui_segmented_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->segment_count == 0 || desc->labels == nullptr ||
        desc->label_lengths == nullptr || !valid_state(desc->state) ||
        !std::isfinite(desc->height) || desc->height < 0.0f) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->segment_count; ++i) {
        if ((desc->labels[i] == nullptr && desc->label_lengths[i] != 0) ||
            (desc->labels[i] != nullptr && desc->label_lengths[i] == 0)) {
            return false;
        }
    }
    if (desc->selected < -1 ||
        (desc->selected >= 0 &&
         static_cast<std::uint32_t>(desc->selected) >=
             desc->segment_count) ||
        desc->hovered < -1 ||
        (desc->hovered >= 0 &&
         static_cast<std::uint32_t>(desc->hovered) >=
             desc->segment_count)) {
        return false;
    }
    return true;
}

float segmented_height(const libliui_ui_segmented_desc *desc) noexcept {
    return desc->height > 0.0f ? desc->height : default_height;
}

float rounded_radius(const libliui_ui_theme *theme, float height) {
    float radius = 0.0f;
    if (libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                &radius) != LIBLIUI_RESULT_OK) {
        return 0.0f;
    }
    // 外轨道 8px 微圆角（原为 radius*2 药丸轨道）。
    return std::min(height * 0.5f, std::max(0.0f, radius));
}

} // namespace

extern "C" libliui_result
libliui_ui_segmented_measure(const libliui_ui_canvas *canvas,
                             const libliui_ui_segmented_desc *desc,
                             float *out_width,
                             float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        float widest = 0.0f;
        float proportional_width = 0.0f;
        for (std::uint32_t i = 0; i < desc->segment_count; ++i) {
            float width = 0.0f;
            if (desc->label_lengths[i] != 0) {
                const libliui_result result =
                    libliui_ui_canvas_measure_text(
                        canvas, desc->labels[i], desc->label_lengths[i],
                        LIBLIUI_UI_TEXT_LABEL,
                        LIBLIUI_UI_THEME_COLOR_TEXT, &width);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
            }
            width = std::max(0.0f, width);
            widest = std::max(widest, width);
            proportional_width += std::ceil(width) + 24.0f;
        }
        const float count = static_cast<float>(desc->segment_count);
        *out_width = desc->proportional
                         ? proportional_width
                         : (std::ceil(widest) + 24.0f) * count;
        *out_height = segmented_height(desc);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_segmented_draw(const libliui_ui_canvas *canvas,
                          const libliui_ui_segmented_desc *desc,
                          libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_SEGMENTED_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_SEGMENTED_STATE_FOCUSED) != 0;
    try {
        const std::uint32_t count = desc->segment_count;
        std::vector<float> widths(count, 0.0f);
        for (std::uint32_t i = 0; i < count; ++i) {
            if (desc->label_lengths[i] == 0) {
                continue;
            }
            const libliui_result result = libliui_ui_canvas_measure_text(
                canvas, desc->labels[i], desc->label_lengths[i],
                LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT,
                &widths[i]);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            widths[i] = std::max(0.0f, widths[i]);
        }
        float background_radius = rounded_radius(canvas->theme, rect.height);
        libliui_result result = libliui_ui_canvas_fill(
            canvas, rect, background_radius, LIBLIUI_UI_THEME_COLOR_FILL);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const float cell_width = rect.width / static_cast<float>(count);
        std::vector<float> offsets(count, 0.0f);
        if (desc->proportional) {
            float sum = 0.0f;
            for (std::uint32_t i = 0; i < count; ++i) {
                widths[i] = std::ceil(widths[i]) + 24.0f;
                sum += widths[i];
            }
            const float scale = sum > 0.0f ? rect.width / sum : 1.0f;
            float offset = 0.0f;
            for (std::uint32_t i = 0; i < count; ++i) {
                offsets[i] = offset;
                widths[i] = i + 1 == count
                                ? std::max(0.0f, rect.width - offset)
                                : widths[i] * scale;
                offset += widths[i];
            }
        } else {
            std::fill(widths.begin(), widths.end(), cell_width);
            for (std::uint32_t i = 0; i < count; ++i) {
                offsets[i] = cell_width * static_cast<float>(i);
            }
            widths.back() =
                std::max(0.0f, rect.width - offsets.back());
        }
        float selected_x = rect.x;
        float selected_width = 0.0f;
        if (desc->selected >= 0) {
            selected_x =
                rect.x + offsets[static_cast<std::size_t>(desc->selected)];
            selected_width =
                widths[static_cast<std::size_t>(desc->selected)];
            const float thumb_height = std::max(0.0f, rect.height - 6.0f);
            if (selected_width > 6.0f && thumb_height > 0.0f) {
                const libliui_rect thumb{selected_x + 3.0f, rect.y + 3.0f,
                                         selected_width - 6.0f,
                                         thumb_height};
                // 同心圆角规则（hds#1470 / DSH radius standard）：内滑块圆角 = 外轨道圆角 - inset(3px)，
                // 原内滑块也取 rounded_radius（thumb_height）导致外 16px 内 13px 两颗胶囊叠放。
                const float thumb_radius = std::max(
                    0.0f, std::min(thumb_height * 0.5f, background_radius - 3.0f));
                result = libliui_ui_canvas_fill(
                    canvas, thumb, thumb_radius,
                    LIBLIUI_UI_THEME_COLOR_ELEVATED);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
            }
        }
        libliui_text_style style{};
        result = libliui_ui_canvas_text_style(
            canvas->theme, LIBLIUI_UI_TEXT_LABEL,
            LIBLIUI_UI_THEME_COLOR_TEXT, &style);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        libliui_core_text_metrics metrics{};
        metrics.struct_size = sizeof(metrics);
        result = libliui_core_canvas_text_metrics(canvas->core, &style,
                                                  &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const float baseline =
            std::round(rect.y + (rect.height - metrics.line_height) * 0.5f +
                       metrics.ascent);
        result = libliui_core_canvas_push_clip(canvas->core, rect);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        // Measure each label once more for centered placement; proportional
        // layout has already replaced `widths` with cell widths.
        for (std::uint32_t i = 0; i < count; ++i) {
            const bool is_selected = static_cast<int>(i) == desc->selected;
            const bool is_hovered = static_cast<int>(i) == desc->hovered;
            if (desc->label_lengths[i] != 0) {
                float label_width = 0.0f;
                result = libliui_ui_canvas_measure_text(
                    canvas, desc->labels[i], desc->label_lengths[i],
                    LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT,
                    &label_width);
                if (result != LIBLIUI_RESULT_OK) {
                    (void)libliui_core_canvas_pop_clip(canvas->core);
                    return result;
                }
                const float cell_x = rect.x + offsets[i];
                const float text_x =
                    cell_x + (widths[i] - label_width) * 0.5f;
                const libliui_ui_theme_color_token color =
                    disabled ? LIBLIUI_UI_THEME_COLOR_FAINT
                    : (is_selected || is_hovered)
                        ? LIBLIUI_UI_THEME_COLOR_TEXT
                        : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
                result = libliui_ui_canvas_draw_text(
                    canvas, text_x, baseline, desc->labels[i],
                    desc->label_lengths[i], LIBLIUI_UI_TEXT_LABEL, color);
                if (result != LIBLIUI_RESULT_OK) {
                    (void)libliui_core_canvas_pop_clip(canvas->core);
                    return result;
                }
            }
        }
        const libliui_result pop_result =
            libliui_core_canvas_pop_clip(canvas->core);
        if (pop_result != LIBLIUI_RESULT_OK) {
            return pop_result;
        }
        if (focused && !disabled && desc->selected >= 0 &&
            selected_width > 0.0f) {
            return libliui_ui_canvas_draw_focus_ring(
                canvas, libliui_rect{selected_x, rect.y, selected_width,
                                     rect.height});
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
