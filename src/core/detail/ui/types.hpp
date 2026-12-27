// libliui canvas colour/text-style types split from Lyren's ui/theme API (MIT, Copyright (c) 2026 huxint).

#pragma once

#include <cstdint>
#include <string>

#include "text/style.hpp"

namespace libliui::ui {

// Straight-alpha sRGB colour.
struct Color {
    float r = 0, g = 0, b = 0, a = 0;

    constexpr Color with_alpha(float alpha) const {
        return {r, g, b, a * alpha};
    }
    constexpr Color mix(Color other, float t) const {
        return {r + (other.r - r) * t, g + (other.g - g) * t, b + (other.b - b) * t, a + (other.a - a) * t};
    }
    Color mix_oklab(Color other, float t) const;
    // WCAG relative luminance (linearized sRGB).
    float luminance() const;
    bool operator==(const Color &) const = default;
};

// Matches libliui_text_underline_style; stored internally so draw-only
// decoration styles do not need the public header in every painter TU.
enum class TextUnderlineStyle : std::uint8_t {
    single = 1,
    double_line = 2,
    curly = 3,
    dotted = 4,
    dashed = 5,
};

struct TextStyle {
    float size = 14;
    Color color;
    std::uint8_t features = 0;
    bool silhouette = false;            // colour glyphs take the colour as a solid shape
    std::string family;                 // run-level primary family; empty uses configured slots
    std::uint16_t face = text::no_face; // optional direct face override
    float line_height = 0.0f;           // 0 = font metrics; minimum line box (logical px)
    float letter_spacing = 0.0f;        // extra logical px between grapheme clusters
    Color decoration_color{0, 0, 0, 0}; // alpha 0 uses the text colour
    float decoration_thickness = 0.0f;  // 0 = font metrics (logical px)
    TextUnderlineStyle underline_style = TextUnderlineStyle::single;
    Color shadow_color{0, 0, 0, 0};     // alpha 0 disables
    float shadow_offset_x = 0;
    float shadow_offset_y = 0;
    float shadow_blur = 0;

    bool has_shadow() const {
        return shadow_color.a > 0.0f;
    }
};

// Logical-pixel rectangle shared by layout, measurement, and painting.
struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const {
        return x + w;
    }
    float bottom() const {
        return y + h;
    }
    bool contains(float px, float py) const {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
    Rect inset(float d) const {
        return {x + d, y + d, w - 2 * d, h - 2 * d};
    }
    Rect inset(float dx, float dy) const {
        return {x + dx, y + dy, w - 2 * dx, h - 2 * dy};
    }
};

} // namespace libliui::ui
