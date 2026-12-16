// libliui-specific adaptation of Lyren's Color/TextStyle API; Lyren is Copyright (c) 2026 huxint, MIT.
// See NOTICE.md and licenses/lyren-MIT.txt.

#pragma once

#include <cstdint>

#include "text/style.hpp"

namespace libliui::ui {

// Straight-alpha sRGB colour. The public theme layer will own the full token
// model; the painter/text prototype only needs the basic value type.
struct Color {
    float r = 0, g = 0, b = 0, a = 0;

    constexpr Color with_alpha(float alpha) const {
        return {r, g, b, a * alpha};
    }

    bool operator==(const Color &) const = default;
};

struct TextStyle {
    float size = 14;
    Color color;
    std::uint8_t features = 0;
    bool silhouette = false;
    std::uint16_t face = text::no_face;
};

} // namespace libliui::ui
