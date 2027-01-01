#include "libliui/ui/toggle.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr float default_height = 28.0f;
constexpr libliui_color white{1.0f, 1.0f, 1.0f, 1.0f};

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
    return (state & ~(LIBLIUI_UI_TOGGLE_STATE_HOVERED |
                      LIBLIUI_UI_TOGGLE_STATE_PRESSED |
                      LIBLIUI_UI_TOGGLE_STATE_FOCUSED |
                      LIBLIUI_UI_TOGGLE_STATE_DISABLED)) == 0;
}

bool valid_desc(const libliui_ui_toggle_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           valid_state(desc->state) && std::isfinite(desc->height) &&
           desc->height >= 0.0f;
}

float toggle_height(const libliui_ui_toggle_desc *desc) noexcept {
    return desc->height > 0.0f ? desc->height : default_height;
}

float rounded_radius(const libliui_ui_theme *theme, float height) {
    float radius = 0.0f;
    if (libliui_ui_theme_metric(theme, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                &radius) != LIBLIUI_RESULT_OK) {
        return 0.0f;
    }
    return std::min(height * 0.5f, radius * 2.0f);
}

} // namespace

extern "C" libliui_result
libliui_ui_toggle_measure(const libliui_ui_toggle_desc *desc,
                          float *out_width,
                          float *out_height) {
    if (!valid_desc(desc) || out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float height = toggle_height(desc);
    *out_width = std::round(height * 1.75f);
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_toggle_draw(const libliui_ui_canvas *canvas,
                       const libliui_ui_toggle_desc *desc,
                       libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool disabled =
        (desc->state & LIBLIUI_UI_TOGGLE_STATE_DISABLED) != 0;
    const bool pressed =
        (desc->state & LIBLIUI_UI_TOGGLE_STATE_PRESSED) != 0;
    const bool hovered =
        (desc->state & LIBLIUI_UI_TOGGLE_STATE_HOVERED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_TOGGLE_STATE_FOCUSED) != 0;
    libliui_ui_theme_color_token track =
        desc->on ? LIBLIUI_UI_THEME_COLOR_ACCENT
                 : LIBLIUI_UI_THEME_COLOR_FILL;
    if (disabled) {
        track = LIBLIUI_UI_THEME_COLOR_FILL;
    }
    bool custom_track_drawn = false;
    libliui_result result = LIBLIUI_RESULT_OK;
    if (!desc->on && !disabled) {
        libliui_color track_custom{};
        if (libliui_ui_theme_custom_color(
                canvas->theme, "toggle_track_off",
                static_cast<std::uint32_t>(sizeof("toggle_track_off") - 1u),
                &track_custom) == LIBLIUI_RESULT_OK) {
            result = libliui_core_canvas_fill_rect(
                canvas->core, rect, track_custom,
                rounded_radius(canvas->theme, rect.height));
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            custom_track_drawn = true;
        }
    }
    if (!custom_track_drawn) {
        result = libliui_ui_canvas_fill(
            canvas, rect, rounded_radius(canvas->theme, rect.height), track);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    // off 态轨道加 1px 细边，避免与卡片底色过近时开关槽轮廓不可见。
    if (!desc->on) {
        result = libliui_ui_canvas_stroke(
            canvas, rect, rounded_radius(canvas->theme, rect.height), 1.0f,
            LIBLIUI_UI_THEME_COLOR_BORDER);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (!disabled && (pressed || hovered)) {
        if (desc->on) {
            // on 态保留主题色轨道，叠半透明暗层表达 hover/press，避免被中性色盖掉。
            const libliui_color overlay{0.0f, 0.0f, 0.0f,
                                        pressed ? 0.16f : 0.08f};
            result = libliui_core_canvas_fill_rect(
                canvas->core, rect, overlay,
                rounded_radius(canvas->theme, rect.height));
        } else {
            result = libliui_ui_canvas_fill(
                canvas, rect, rounded_radius(canvas->theme, rect.height),
                LIBLIUI_UI_THEME_COLOR_HOVER);
        }
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    libliui_color knob_color{};
    if (disabled) {
        result = libliui_ui_theme_color(
            canvas->theme, LIBLIUI_UI_THEME_COLOR_FAINT, &knob_color);
    } else if (desc->on) {
        result = libliui_ui_theme_color(
            canvas->theme, LIBLIUI_UI_THEME_COLOR_ON_ACCENT, &knob_color);
    } else {
        result = libliui_ui_theme_custom_color(
            canvas->theme, "toggle_knob_off",
            static_cast<std::uint32_t>(sizeof("toggle_knob_off") - 1u),
            &knob_color);
        if (result != LIBLIUI_RESULT_OK) {
            knob_color = white;
        }
        result = LIBLIUI_RESULT_OK;
    }
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float knob_diameter = std::max(0.0f, rect.height - 6.0f);
    const float travel = std::max(0.0f, rect.width - 6.0f - knob_diameter);
    const libliui_rect knob{
        rect.x + 3.0f + (desc->on ? travel : 0.0f),
        rect.y + 3.0f,
        knob_diameter,
        knob_diameter,
    };
    result = libliui_core_canvas_fill_rect(
        canvas->core, knob, knob_color,
        rounded_radius(canvas->theme, knob_diameter));
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    // 圆钮加 1px 细边，避免白色滑块在浅色 fill 轨道上边界发虚。
    result = libliui_ui_canvas_stroke(
        canvas, knob, rounded_radius(canvas->theme, knob_diameter), 1.0f,
        LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (focused && !disabled) {
        return libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    return LIBLIUI_RESULT_OK;
}
