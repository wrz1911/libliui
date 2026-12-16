#pragma once

#include <limits>
#include <string_view>

#include "ui/painter.hpp"
#include "ui/size.hpp"
#include "ui/theme.hpp"

namespace libliui::ui {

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

// Chip content size: measured label, optional lead and trailing icon allowances.
Size chip(Painter &painter, const Theme &theme, std::string_view label, bool has_icon = false,
          bool has_lead = false, float height = control::medium);

// Square icon-button default. Width and height both follow the larger of the
// requested control height and the icon size.
Size icon_button(float icon_size = 18.0f, float height = control::large);

} // namespace measure

} // namespace libliui::ui
