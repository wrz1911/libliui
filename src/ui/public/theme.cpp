#include "libliui/ui/theme.h"

#include <cmath>
#include <cstdint>
#include <new>
#include <utility>

#include "ui/theme.hpp"

struct libliui_ui_theme {
    libliui::ui::Theme theme;
};

namespace {

libliui::ui::Theme make_theme(libliui_ui_theme_kind kind) {
    return kind == LIBLIUI_UI_THEME_DARK
               ? libliui::ui::Theme::dark_theme()
               : libliui::ui::Theme::light();
}

bool valid_color_token(std::uint32_t token) noexcept {
    return token <= LIBLIUI_UI_THEME_COLOR_WATER;
}

bool valid_public_color(libliui_color color) noexcept {
    const auto valid = [](float value) {
        return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
    };
    return valid(color.r) && valid(color.g) && valid(color.b) &&
           valid(color.a);
}

bool valid_metric_token(std::uint32_t token) noexcept {
    return token <= LIBLIUI_UI_THEME_METRIC_AREA_PAD;
}

libliui_color public_color(const libliui::ui::Color &color) noexcept {
    return libliui_color{color.r, color.g, color.b, color.a};
}

bool make_handle(libliui::ui::Theme theme, libliui_ui_theme **out) noexcept {
    auto *handle = new (std::nothrow) libliui_ui_theme{std::move(theme)};
    if (handle == nullptr) {
        return false;
    }
    *out = handle;
    return true;
}

bool assign_base_color(libliui::ui::Theme &theme, std::uint32_t token,
                       const libliui::ui::Color &color) noexcept {
    switch (static_cast<libliui_ui_theme_color_token>(token)) {
        case LIBLIUI_UI_THEME_COLOR_BG:
            theme.bg = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_SURFACE:
            theme.surface = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_ELEVATED:
            theme.elevated = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_BORDER:
            theme.border = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_TEXT:
            theme.text = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_TEXT_DIM:
            theme.text_dim = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_ACCENT:
            theme.accent = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_DANGER:
            theme.danger = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_HOVER:
            theme.hover = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_PRESS:
            theme.press = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_SHADOW:
            theme.shadow = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_FOCUS_RING:
            theme.focus_ring = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_WOOD:
            theme.wood = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_FIRE:
            theme.fire = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_EARTH:
            theme.earth = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_METAL:
            theme.metal = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_WATER:
            theme.water = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_ON_ACCENT:
            theme.on_accent_override = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_FAINT:
            theme.faint_override = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_LINE:
            theme.line_override = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE:
            theme.surface_edge_override = color;
            return true;
        case LIBLIUI_UI_THEME_COLOR_FILL:
            theme.fill_override = color;
            return true;
    }
    return false;
}

bool assign_metric(libliui::ui::Theme &theme, std::uint32_t token,
                   float value) noexcept {
    switch (static_cast<libliui_ui_theme_metric_token>(token)) {
        case LIBLIUI_UI_THEME_METRIC_FONT_SIZE:
            theme.font_size = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_RADIUS:
            theme.radius = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_MOTION:
            theme.motion = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_FOCUS_RING_WIDTH:
            theme.focus_ring_width = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_FOCUS_RING_OFFSET:
            theme.focus_ring_offset = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_CONTRAST_BOOST:
            theme.contrast_boost = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_FIELD_LINE_RATIO:
            theme.field_line_ratio = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_AREA_LINE_RATIO:
            theme.area_line_ratio = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_FIELD_PAD_X:
            theme.field_pad_x = value;
            return true;
        case LIBLIUI_UI_THEME_METRIC_AREA_PAD:
            theme.area_pad = value;
            return true;
    }
    return false;
}

} // namespace

extern "C" libliui_result
libliui_ui_theme_create(std::uint32_t kind,
                        libliui_ui_theme **out_theme) {
    if (out_theme == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_theme = nullptr;
    if (kind > LIBLIUI_UI_THEME_DARK) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!make_handle(
            make_theme(static_cast<libliui_ui_theme_kind>(kind)),
            out_theme)) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_theme_high_contrast(const libliui_ui_theme *theme,
                               libliui_ui_theme **out_theme) {
    if (out_theme == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_theme = nullptr;
    if (theme == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!make_handle(libliui::ui::high_contrast_theme(theme->theme),
                     out_theme)) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_theme_with_color(const libliui_ui_theme *theme,
                            std::uint32_t token, libliui_color color,
                            libliui_ui_theme **out_theme) {
    if (out_theme == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_theme = nullptr;
    if (theme == nullptr || !valid_color_token(token) ||
        !valid_public_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::ui::Theme copy = theme->theme;
    const libliui::ui::Color value{color.r, color.g, color.b, color.a};
    if (!assign_base_color(copy, token, value)) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (!make_handle(std::move(copy), out_theme)) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_theme_with_metric(const libliui_ui_theme *theme,
                             std::uint32_t token, float value,
                             libliui_ui_theme **out_theme) {
    if (out_theme == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_theme = nullptr;
    if (theme == nullptr || !valid_metric_token(token) ||
        !std::isfinite(value) || value < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::ui::Theme copy = theme->theme;
    if (!assign_metric(copy, token, value)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!make_handle(std::move(copy), out_theme)) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" void libliui_ui_theme_destroy(libliui_ui_theme *theme) {
    delete theme;
}

extern "C" bool
libliui_ui_theme_is_dark(const libliui_ui_theme *theme) {
    return theme != nullptr && theme->theme.dark;
}

extern "C" bool
libliui_ui_theme_is_high_contrast(const libliui_ui_theme *theme) {
    return theme != nullptr && theme->theme.high_contrast;
}

extern "C" libliui_result
libliui_ui_theme_color(const libliui_ui_theme *theme,
                       std::uint32_t token,
                       libliui_color *out_color) {
    if (theme == nullptr || out_color == nullptr ||
        !valid_color_token(token)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui::ui::Theme &value = theme->theme;
    switch (static_cast<libliui_ui_theme_color_token>(token)) {
        case LIBLIUI_UI_THEME_COLOR_BG:
            *out_color = public_color(value.bg);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_SURFACE:
            *out_color = public_color(value.surface);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_ELEVATED:
            *out_color = public_color(value.elevated);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_BORDER:
            *out_color = public_color(value.border);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_TEXT:
            *out_color = public_color(value.text);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_TEXT_DIM:
            *out_color = public_color(value.text_dim);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_ACCENT:
            *out_color = public_color(value.accent);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_DANGER:
            *out_color = public_color(value.danger);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_HOVER:
            *out_color = public_color(value.hover);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_PRESS:
            *out_color = public_color(value.press);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_SHADOW:
            *out_color = public_color(value.shadow);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_FOCUS_RING:
            *out_color = public_color(value.focus_ring);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_ON_ACCENT:
            *out_color = public_color(value.on_accent());
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_FAINT:
            *out_color = public_color(value.faint());
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_LINE:
            *out_color = public_color(value.line());
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE:
            *out_color = public_color(value.surface_edge());
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_FILL:
            *out_color = public_color(value.fill());
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_WOOD:
            *out_color = public_color(value.wood);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_FIRE:
            *out_color = public_color(value.fire);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_EARTH:
            *out_color = public_color(value.earth);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_METAL:
            *out_color = public_color(value.metal);
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_COLOR_WATER:
            *out_color = public_color(value.water);
            return LIBLIUI_RESULT_OK;
    }
    return LIBLIUI_RESULT_INVALID_ARGUMENT;
}

extern "C" libliui_result
libliui_ui_theme_metric(const libliui_ui_theme *theme,
                        std::uint32_t token,
                        float *out_value) {
    if (theme == nullptr || out_value == nullptr ||
        !valid_metric_token(token)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui::ui::Theme &value = theme->theme;
    switch (static_cast<libliui_ui_theme_metric_token>(token)) {
        case LIBLIUI_UI_THEME_METRIC_FONT_SIZE:
            *out_value = value.font_size;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_RADIUS:
            *out_value = value.radius;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_MOTION:
            *out_value = value.motion;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_FOCUS_RING_WIDTH:
            *out_value = value.focus_ring_width;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_FOCUS_RING_OFFSET:
            *out_value = value.focus_ring_offset;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_CONTRAST_BOOST:
            *out_value = value.contrast_boost;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_FIELD_LINE_RATIO:
            *out_value = value.field_line_ratio;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_AREA_LINE_RATIO:
            *out_value = value.area_line_ratio;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_FIELD_PAD_X:
            *out_value = value.field_pad_x;
            return LIBLIUI_RESULT_OK;
        case LIBLIUI_UI_THEME_METRIC_AREA_PAD:
            *out_value = value.area_pad;
            return LIBLIUI_RESULT_OK;
    }
    return LIBLIUI_RESULT_INVALID_ARGUMENT;
}
