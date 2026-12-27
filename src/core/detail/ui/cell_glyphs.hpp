// Procedural geometry for fixed-grid terminal cells: light/heavy box drawing
// and block elements. Double lines, dashes, arcs and diagonals intentionally
// fall back to font shaping.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "ui/painter.hpp"

namespace libliui::ui::cell_glyphs {

struct BoxEntry {
    char32_t codepoint;
    std::uint8_t packed; // up | down << 2 | left << 4 | right << 6
};

inline constexpr BoxEntry box_table[] = {
    {0x2500, 0x50}, // LIGHT HORIZONTAL
    {0x2501, 0xA0}, // HEAVY HORIZONTAL
    {0x2502, 0x05}, // LIGHT VERTICAL
    {0x2503, 0x0A}, // HEAVY VERTICAL
    {0x250C, 0x44}, // LIGHT DOWN AND RIGHT
    {0x250D, 0x84}, // DOWN LIGHT AND RIGHT HEAVY
    {0x250E, 0x48}, // DOWN HEAVY AND RIGHT LIGHT
    {0x250F, 0x88}, // HEAVY DOWN AND RIGHT
    {0x2510, 0x14}, // LIGHT DOWN AND LEFT
    {0x2511, 0x24}, // DOWN LIGHT AND LEFT HEAVY
    {0x2512, 0x18}, // DOWN HEAVY AND LEFT LIGHT
    {0x2513, 0x28}, // HEAVY DOWN AND LEFT
    {0x2514, 0x41}, // LIGHT UP AND RIGHT
    {0x2515, 0x81}, // UP LIGHT AND RIGHT HEAVY
    {0x2516, 0x42}, // UP HEAVY AND RIGHT LIGHT
    {0x2517, 0x82}, // HEAVY UP AND RIGHT
    {0x2518, 0x11}, // LIGHT UP AND LEFT
    {0x2519, 0x21}, // UP LIGHT AND LEFT HEAVY
    {0x251A, 0x12}, // UP HEAVY AND LEFT LIGHT
    {0x251B, 0x22}, // HEAVY UP AND LEFT
    {0x251C, 0x45}, // LIGHT VERTICAL AND RIGHT
    {0x251D, 0x85}, // VERTICAL LIGHT AND RIGHT HEAVY
    {0x251E, 0x46}, // UP HEAVY AND RIGHT DOWN LIGHT
    {0x251F, 0x49}, // DOWN HEAVY AND RIGHT UP LIGHT
    {0x2520, 0x4A}, // VERTICAL HEAVY AND RIGHT LIGHT
    {0x2521, 0x86}, // DOWN LIGHT AND RIGHT UP HEAVY
    {0x2522, 0x89}, // UP LIGHT AND RIGHT DOWN HEAVY
    {0x2523, 0x8A}, // HEAVY VERTICAL AND RIGHT
    {0x2524, 0x15}, // LIGHT VERTICAL AND LEFT
    {0x2525, 0x25}, // VERTICAL LIGHT AND LEFT HEAVY
    {0x2526, 0x16}, // UP HEAVY AND LEFT DOWN LIGHT
    {0x2527, 0x19}, // DOWN HEAVY AND LEFT UP LIGHT
    {0x2528, 0x1A}, // VERTICAL HEAVY AND LEFT LIGHT
    {0x2529, 0x26}, // DOWN LIGHT AND LEFT UP HEAVY
    {0x252A, 0x29}, // UP LIGHT AND LEFT DOWN HEAVY
    {0x252B, 0x2A}, // HEAVY VERTICAL AND LEFT
    {0x252C, 0x54}, // LIGHT DOWN AND HORIZONTAL
    {0x252D, 0x64}, // LEFT HEAVY AND RIGHT DOWN LIGHT
    {0x252E, 0x94}, // RIGHT HEAVY AND LEFT DOWN LIGHT
    {0x252F, 0xA4}, // DOWN LIGHT AND HORIZONTAL HEAVY
    {0x2530, 0x58}, // DOWN HEAVY AND HORIZONTAL LIGHT
    {0x2531, 0x68}, // RIGHT LIGHT AND LEFT DOWN HEAVY
    {0x2532, 0x98}, // LEFT LIGHT AND RIGHT DOWN HEAVY
    {0x2533, 0xA8}, // HEAVY DOWN AND HORIZONTAL
    {0x2534, 0x51}, // LIGHT UP AND HORIZONTAL
    {0x2535, 0x61}, // LEFT HEAVY AND RIGHT UP LIGHT
    {0x2536, 0x91}, // RIGHT HEAVY AND LEFT UP LIGHT
    {0x2537, 0xA1}, // UP LIGHT AND HORIZONTAL HEAVY
    {0x2538, 0x52}, // UP HEAVY AND HORIZONTAL LIGHT
    {0x2539, 0x62}, // RIGHT LIGHT AND LEFT UP HEAVY
    {0x253A, 0x92}, // LEFT LIGHT AND RIGHT UP HEAVY
    {0x253B, 0xA2}, // HEAVY UP AND HORIZONTAL
    {0x253C, 0x55}, // LIGHT VERTICAL AND HORIZONTAL
    {0x253D, 0x65}, // LEFT HEAVY AND RIGHT VERTICAL LIGHT
    {0x253E, 0x95}, // RIGHT HEAVY AND LEFT VERTICAL LIGHT
    {0x253F, 0xA5}, // VERTICAL LIGHT AND HORIZONTAL HEAVY
    {0x2540, 0x56}, // UP HEAVY AND DOWN HORIZONTAL LIGHT
    {0x2541, 0x59}, // DOWN HEAVY AND UP HORIZONTAL LIGHT
    {0x2542, 0x5A}, // VERTICAL HEAVY AND HORIZONTAL LIGHT
    {0x2543, 0x66}, // LEFT UP HEAVY AND RIGHT DOWN LIGHT
    {0x2544, 0x96}, // RIGHT UP HEAVY AND LEFT DOWN LIGHT
    {0x2545, 0x69}, // LEFT DOWN HEAVY AND RIGHT UP LIGHT
    {0x2546, 0x99}, // RIGHT DOWN HEAVY AND LEFT UP LIGHT
    {0x2547, 0xA6}, // DOWN LIGHT AND UP HORIZONTAL HEAVY
    {0x2548, 0xA9}, // UP LIGHT AND DOWN HORIZONTAL HEAVY
    {0x2549, 0x6A}, // RIGHT LIGHT AND LEFT VERTICAL HEAVY
    {0x254A, 0x9A}, // LEFT LIGHT AND RIGHT VERTICAL HEAVY
    {0x254B, 0xAA}, // HEAVY VERTICAL AND HORIZONTAL
    {0x2574, 0x10}, // LIGHT LEFT
    {0x2575, 0x01}, // LIGHT UP
    {0x2576, 0x40}, // LIGHT RIGHT
    {0x2577, 0x04}, // LIGHT DOWN
    {0x2578, 0x20}, // HEAVY LEFT
    {0x2579, 0x02}, // HEAVY UP
    {0x257A, 0x80}, // HEAVY RIGHT
    {0x257B, 0x08}, // HEAVY DOWN
    {0x257C, 0x90}, // LIGHT LEFT AND HEAVY RIGHT
    {0x257D, 0x09}, // LIGHT UP AND HEAVY DOWN
    {0x257E, 0x60}, // HEAVY LEFT AND LIGHT RIGHT
    {0x257F, 0x06}, // HEAVY UP AND LIGHT DOWN
};

inline bool decode_one(std::string_view text, char32_t &out) {
    if (text.empty()) {
        return false;
    }
    const auto lead = static_cast<unsigned char>(text[0]);
    std::size_t length = 0;
    char32_t codepoint = 0;
    if (lead < 0x80) {
        length = 1;
        codepoint = lead;
    } else if ((lead & 0xE0) == 0xC0) {
        length = 2;
        codepoint = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
        codepoint = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
        codepoint = lead & 0x07;
    } else {
        return false;
    }
    if (text.size() != length) {
        return false;
    }
    for (std::size_t i = 1; i < length; ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xC0) != 0x80) {
            return false;
        }
        codepoint = (codepoint << 6) | (byte & 0x3F);
    }
    if ((length == 2 && codepoint < 0x80) ||
        (length == 3 && codepoint < 0x800) ||
        (length == 4 && codepoint < 0x10000) ||
        codepoint > 0x10FFFF ||
        (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
        return false;
    }
    out = codepoint;
    return true;
}

inline void fill(Painter &painter, float x, float y, float w, float h,
                 Color color) {
    if (w > 0.0f && h > 0.0f) {
        painter.rect(Rect{x, y, w, h}, color);
    }
}

inline void draw_box(Painter &painter, std::uint8_t packed, Rect box,
                     Color color) {
    const auto arm = [&](int shift) {
        return static_cast<std::uint8_t>((packed >> shift) & 3u);
    };
    const float device_scale = std::max(1.0f, painter.scale());
    const float light = std::max(
        1.0f, std::round(box.h * 0.08f * device_scale) / device_scale);
    const float heavy = light * 2.0f;
    const auto thickness = [&](std::uint8_t weight) {
        return weight == 2 ? heavy : weight == 1 ? light : 0.0f;
    };
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float right = box.x + box.w;
    const float bottom = box.y + box.h;

    int arm_count = 0;
    float max_thickness = 0.0f;
    const auto add_arm = [&](std::uint8_t weight) {
        if (weight == 0) {
            return;
        }
        ++arm_count;
        max_thickness = std::max(max_thickness, thickness(weight));
    };
    const std::uint8_t up = arm(0);
    const std::uint8_t down = arm(2);
    const std::uint8_t left = arm(4);
    const std::uint8_t right_arm = arm(6);
    add_arm(up);
    add_arm(down);
    add_arm(left);
    add_arm(right_arm);

    if (up != 0) {
        const float t = thickness(up);
        fill(painter, cx - t * 0.5f, box.y, t, cy - box.y, color);
    }
    if (down != 0) {
        const float t = thickness(down);
        fill(painter, cx - t * 0.5f, cy, t, bottom - cy, color);
    }
    if (left != 0) {
        const float t = thickness(left);
        fill(painter, box.x, cy - t * 0.5f, cx - box.x, t, color);
    }
    if (right_arm != 0) {
        const float t = thickness(right_arm);
        fill(painter, cx, cy - t * 0.5f, right - cx, t, color);
    }
    if (arm_count >= 2 && max_thickness > 0.0f) {
        fill(painter, cx - max_thickness * 0.5f,
             cy - max_thickness * 0.5f, max_thickness, max_thickness, color);
    }
}

inline void fill_quadrant(Painter &painter, Rect box, int quadrant,
                          Color color) {
    const float half_w = box.w * 0.5f;
    const float half_h = box.h * 0.5f;
    const float x = box.x + ((quadrant & 1) != 0 ? half_w : 0.0f);
    const float y = box.y + ((quadrant & 2) != 0 ? 0.0f : half_h);
    fill(painter, x, y, half_w, half_h, color);
}

inline bool draw_block(Painter &painter, char32_t cp, Rect box, Color color) {
    if (cp == 0x2580) {
        fill(painter, box.x, box.y, box.w, box.h * 0.5f, color);
        return true;
    }
    if (cp >= 0x2581 && cp <= 0x2588) {
        const float fraction = (cp - 0x2580) / 8.0f;
        const float h = box.h * fraction;
        fill(painter, box.x, box.y + box.h - h, box.w, h, color);
        return true;
    }
    if (cp >= 0x2589 && cp <= 0x258F) {
        const float fraction = (0x2590 - cp) / 8.0f;
        fill(painter, box.x, box.y, box.w * fraction, box.h, color);
        return true;
    }
    if (cp == 0x2590) {
        fill(painter, box.x + box.w * 0.5f, box.y, box.w * 0.5f, box.h,
             color);
        return true;
    }
    if (cp >= 0x2591 && cp <= 0x2593) {
        Color shade = color;
        shade.a *= cp == 0x2591 ? 0.25f : cp == 0x2592 ? 0.5f : 0.75f;
        fill(painter, box.x, box.y, box.w, box.h, shade);
        return true;
    }
    if (cp == 0x2594) {
        fill(painter, box.x, box.y, box.w, box.h * 0.125f, color);
        return true;
    }
    if (cp == 0x2595) {
        fill(painter, box.x + box.w * 0.875f, box.y, box.w * 0.125f,
             box.h, color);
        return true;
    }
    if (cp >= 0x2596 && cp <= 0x259F) {
        static constexpr unsigned char quadrant_masks[] = {
            1, 2, 4, 7, 6, 13, 14, 8, 9, 11,
        };
        const unsigned mask = quadrant_masks[cp - 0x2596];
        for (int quadrant = 0; quadrant < 4; ++quadrant) {
            if ((mask & (1u << quadrant)) != 0) {
                fill_quadrant(painter, box, quadrant, color);
            }
        }
        return true;
    }
    return false;
}

inline bool draw(Painter &painter, std::string_view text, Rect box,
                 Color color) {
    char32_t cp = 0;
    if (!decode_one(text, cp)) {
        return false;
    }
    if (cp >= 0x2500 && cp <= 0x257F) {
        for (const BoxEntry &entry : box_table) {
            if (entry.codepoint == cp) {
                draw_box(painter, entry.packed, box, color);
                return true;
            }
        }
        return false;
    }
    if (cp >= 0x2580 && cp <= 0x259F) {
        return draw_block(painter, cp, box, color);
    }
    return false;
}

} // namespace libliui::ui::cell_glyphs
