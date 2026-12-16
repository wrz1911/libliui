#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.h"
#include "libliui/ui/error.hpp"
#include "libliui/ui/theme.hpp"

namespace libliui::ui {

enum class TextRole : std::uint32_t {
    numeral = LIBLIUI_UI_TEXT_NUMERAL,
    display = LIBLIUI_UI_TEXT_DISPLAY,
    title = LIBLIUI_UI_TEXT_TITLE,
    heading = LIBLIUI_UI_TEXT_HEADING,
    lead = LIBLIUI_UI_TEXT_LEAD,
    body = LIBLIUI_UI_TEXT_BODY,
    label = LIBLIUI_UI_TEXT_LABEL,
    caption = LIBLIUI_UI_TEXT_CAPTION,
    micro = LIBLIUI_UI_TEXT_MICRO,
};

inline std::expected<core::TextStyle, Error>
text_style(const Theme &theme, TextRole role, ThemeColor color) {
    libliui_text_style style{};
    const libliui_result result = libliui_ui_canvas_text_style(
        theme.native_handle(), static_cast<libliui_ui_text_role>(role),
        static_cast<libliui_ui_theme_color_token>(color), &style);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return core::TextStyle{
        .size = style.size,
        .color = core::Color{style.color.r, style.color.g, style.color.b,
                             style.color.a},
    };
}

/*
 * Theme-aware drawing view over a public core Canvas. Non-owning; create it
 * inside a frame callback and use base() for primitives not wrapped here.
 */
class Canvas {
public:
    Canvas(core::Canvas &base, const Theme &theme) noexcept
        : base_(&base), theme_(&theme) {
        libliui_ui_canvas_init(&view_, base.native_handle(),
                               theme.native_handle());
    }

    [[nodiscard]] core::Canvas &base() noexcept { return *base_; }
    [[nodiscard]] const core::Canvas &base() const noexcept { return *base_; }

    [[nodiscard]] std::expected<core::TextStyle, Error>
    text_style(TextRole role, ThemeColor color) const {
        return libliui::ui::text_style(*theme_, role, color);
    }

    [[nodiscard]] std::expected<void, Error>
    draw_text(float x, float baseline, std::string_view text, TextRole role,
              ThemeColor color) const {
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_canvas_draw_text(
            &view_, x, baseline, text.empty() ? "" : text.data(),
            static_cast<std::uint32_t>(text.size()),
            static_cast<libliui_ui_text_role>(role),
            static_cast<libliui_ui_theme_color_token>(color)));
    }

    [[nodiscard]] std::expected<float, Error>
    measure_text(std::string_view text, TextRole role, ThemeColor color) const {
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        float width = 0.0f;
        const libliui_result result = libliui_ui_canvas_measure_text(
            &view_, text.empty() ? "" : text.data(),
            static_cast<std::uint32_t>(text.size()),
            static_cast<libliui_ui_text_role>(role),
            static_cast<libliui_ui_theme_color_token>(color), &width);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return width;
    }

    [[nodiscard]] std::expected<void, Error>
    fill(core::Rect rect, float radius, ThemeColor color) const {
        return to_expected(libliui_ui_canvas_fill(
            &view_, to_rect(rect), radius,
            static_cast<libliui_ui_theme_color_token>(color)));
    }

    [[nodiscard]] std::expected<void, Error>
    stroke(core::Rect rect, float radius, float width, ThemeColor color) const {
        return to_expected(libliui_ui_canvas_stroke(
            &view_, to_rect(rect), radius, width,
            static_cast<libliui_ui_theme_color_token>(color)));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_shadow(core::Rect rect, float radius, float blur,
                ThemeColor color) const {
        return to_expected(libliui_ui_canvas_draw_shadow(
            &view_, to_rect(rect), radius, blur,
            static_cast<libliui_ui_theme_color_token>(color)));
    }

    [[nodiscard]] std::expected<void, Error>
    fill_gradient(core::Rect rect, float radius, ThemeColor top,
                  ThemeColor bottom) const {
        return to_expected(libliui_ui_canvas_fill_gradient(
            &view_, to_rect(rect), radius,
            static_cast<libliui_ui_theme_color_token>(top),
            static_cast<libliui_ui_theme_color_token>(bottom)));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_arc(core::Rect rect, float thickness, float start_angle,
             float sweep_angle, ThemeColor color) const {
        return to_expected(libliui_ui_canvas_draw_arc(
            &view_, to_rect(rect), thickness, start_angle, sweep_angle,
            static_cast<libliui_ui_theme_color_token>(color)));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_focus_ring(core::Rect rect) const {
        return to_expected(
            libliui_ui_canvas_draw_focus_ring(&view_, to_rect(rect)));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_separator(core::Rect rect) const {
        return to_expected(
            libliui_ui_canvas_draw_separator(&view_, to_rect(rect)));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_icon(std::string_view name, core::Rect rect, ThemeColor color) const {
        if (name.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_canvas_draw_icon(
            &view_, name.empty() ? "" : name.data(),
            static_cast<std::uint32_t>(name.size()), to_rect(rect),
            static_cast<libliui_ui_theme_color_token>(color)));
    }

    [[nodiscard]] const libliui_ui_canvas *native_handle() const noexcept {
        return &view_;
    }

private:
    static libliui_rect to_rect(core::Rect rect) noexcept {
        return libliui_rect{rect.x, rect.y, rect.width, rect.height};
    }

    core::Canvas *base_ = nullptr;
    const Theme *theme_ = nullptr;
    libliui_ui_canvas view_{};
};

} // namespace libliui::ui
