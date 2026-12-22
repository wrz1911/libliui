// Generic libliui theme layer derived from Lyren's ui/theme API;
// Lyren is Copyright (c) 2026 huxint, MIT (source commit f1760fbb8da774f95e0cb39ff081160d7a2abad6).
// Music-specific fields, TOML loading, six palettes and cover/lyrics theming were removed.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "ui/types.hpp"

namespace libliui::ui {

// "#rgb", "#rrggbb" or "#rrggbbaa".
std::optional<Color> parse_color(std::string_view s);
Color hsl(float h, float s, float l);

// The type scale, in logical pixels at the default text size; Theme::fs and
// Theme::style scale it.
namespace type {
inline constexpr float numeral = 44;
inline constexpr float display = 28;
inline constexpr float title = 20;
inline constexpr float heading = 16;
inline constexpr float lead = 15;
inline constexpr float body = 14;
inline constexpr float label = 13;
inline constexpr float caption = 12;
inline constexpr float micro = 11;
} // namespace type

// How long things take, in ms before Theme::motion scales them.
namespace pace {
inline constexpr float snap = 85;
inline constexpr float quick = 120;
inline constexpr float steady = 175;
inline constexpr float glide = 250;
inline constexpr float arrive = 340;
} // namespace pace

// Spatial rhythm, in logical pixels.
namespace space {
inline constexpr float xs = 4, s = 8, m = 12, l = 16, xl = 24, xxl = 32;
} // namespace space

// Heights of controls, so rows of them line up.
namespace control {
inline constexpr float small = 28, medium = 34, large = 40;
} // namespace control

// Keep the internal theme type out of the public C++ Theme wrapper's symbol
// names: static archives otherwise mix the two ODR-incompatible types.
struct [[gnu::abi_tag("libliui_ui_internal")]] Theme {
    Color bg, surface, elevated, border, text, text_dim, accent, danger;
    Color hover, press, shadow;
    float font_size = 14;
    float radius = 10;
    float motion = 1;
    bool dark = true;
    // Accessibility presentation flags; contrast_boost scales quiet line/faint
    // alphas, and high_contrast_theme() also strengthens key tokens.
    bool high_contrast = false;
    float contrast_boost = 1.0f;
    Color focus_ring;
    float focus_ring_width = 1.5f;
    float focus_ring_offset = 3.0f;
    // Measurement/geometry policy for text controls, kept with the theme so
    // measurement helpers and drawing use the same values.
    float field_line_ratio = 1.4f;
    float area_line_ratio = 1.55f;
    float field_pad_x = 14.0f;
    float area_pad = 10.0f;
    // Traditional five-element text colors; kept alongside semantic colors
    // so calendar/almanac controls use the public theme tokens.
    Color wood, fire, earth, metal, water;
    // Optional exact overrides for tokens that are normally derived from the
    // base palette. They are used only when with_color() targets that token.
    std::optional<Color> faint_override;
    std::optional<Color> line_override;
    std::optional<Color> surface_edge_override;
    std::optional<Color> fill_override;
    std::optional<Color> on_accent_override;
    std::map<std::string, Color> custom_colors;

    float fs(float base14) const {
        return base14 * font_size * (1.0f / 14.0f);
    }
    float radius_s() const {
        return radius * 0.6f;
    }
    float radius_sheet() const {
        return radius * 1.2f;
    }
    float radius_l() const {
        return radius * 1.6f;
    }
    // Concentric outer window radius for sheets inset by gap.
    float radius_window(float gap = 8.0f) const {
        return radius > 0.0f ? radius_sheet() + gap : 0.0f;
    }
    // The corners of a control h tall: fully round at the default radius,
    // squarer as the theme's radius shrinks.
    float round(float h) const {
        return std::min(h / 2.0f, radius * 2.0f);
    }
    TextStyle style(float size, Color color, std::uint8_t features = 0) const {
        return TextStyle{.size = fs(size), .color = color, .features = features};
    }
    // A step quieter than text_dim: timestamps, counts, placeholders.
    Color faint() const {
        if (faint_override) {
            return *faint_override;
        }
        return text.with_alpha(std::clamp(0.42f * contrast_boost, 0.0f, 1.0f));
    }
    // A quiet container on the page; k scales how much it stands out.
    Color fill(float k = 1.0f) const {
        if (fill_override) {
            return *fill_override;
        }
        return text.with_alpha((dark ? 0.06f : 0.045f) * k);
    }
    // A hairline between things.
    Color line(float k = 1.0f) const {
        if (line_override) {
            return *line_override;
        }
        return border.with_alpha(std::clamp(0.55f * k * contrast_boost, 0.0f, 1.0f));
    }
    // A quiet 1px structural edge around sheets, cards and floating consoles.
    Color surface_edge(float k = 1.0f) const {
        if (surface_edge_override) {
            return *surface_edge_override;
        }
        return text.with_alpha(std::clamp((dark ? 0.05f : 0.045f) * k * contrast_boost, 0.0f, 1.0f));
    }
    // Readable on the accent: picks whichever foreground gives higher contrast.
    Color on_accent() const {
        if (on_accent_override) {
            return *on_accent_override;
        }
        return accent.luminance() > 0.1925f ? Color{0.07f, 0.07f, 0.08f, 1.0f} : Color{1.0f, 1.0f, 1.0f, 1.0f};
    }
    // The colours k of the way to other; sizes stay.
    Theme mix(const Theme &other, float k) const;

    // The two built-in themes: Light = Paper, Dark = Obsidian.
    static Theme light();
    static Theme dark_theme();
};

// Returns a copy with stronger secondary text, borders, focus ring and state
// alphas. Idempotent once the high_contrast flag is set.
Theme high_contrast_theme(Theme theme);

} // namespace libliui::ui
