#pragma once

#include <limits>
#include <string_view>

#include "ui/painter.hpp"
#include "ui/theme.hpp"

namespace libliui::ui {

// Logical-pixel UI size. Measurement produces it; layout::Item consumes it.
struct Size {
    float width = 0;
    float height = 0;
};

namespace measure {

inline constexpr float unbounded = std::numeric_limits<float>::infinity();

// Font ascent + descent for one line.
float line_box(Painter &painter, const TextStyle &style);

// Single-line content size. Empty text has zero size.
Size text(Painter &painter, std::string_view text, const TextStyle &style);

// Wrapped content size within max_width. width <= 0 means unbounded; an
// explicit line_height <= 0 uses measure::line_box.
Size wrapped_text(Painter &painter, std::string_view text, const TextStyle &style, float max_width,
                  float line_height = 0);

// Standard button content size: measured label, icon allowance and theme
// label padding. height is the caller/theme-chosen control height.
Size button(Painter &painter, const Theme &theme, std::string_view label, bool has_icon = false,
            float height = control::large);

} // namespace measure

} // namespace libliui::ui
