#pragma once

#include <limits>
#include <span>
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

// Standard toggle track. The height is the hit/visual height; the track is
// 1.75x that height so the knob has room to travel.
Size toggle(float height = control::small);

// Horizontal slider default. Callers normally stretch width with layout grow.
Size slider(float width = control::large * 4.0f, float height = control::small);

// Preferred width for all shown tab labels and the preferred gap; height is
// the caller's control height (default matches a large control).
Size tabs(Painter &painter, const Theme &theme, std::span<const std::string_view> labels,
          float height = control::large);

// Preferred width for all segment labels plus 24 px per segment, or
// proportional label widths when requested.
Size segmented(Painter &painter, const Theme &theme, std::span<const std::string_view> labels,
               float height = control::medium, bool proportional = false);

// Preferred single-line field size. Includes the icon allowance, clear-button
// area when text is present, or shortcut badge area when the field is empty.
// Secret text is measured as one bullet per code point.
Size text_box(Painter &painter, const Theme &theme, std::string_view text,
              std::string_view placeholder, std::string_view icon, std::string_view shortcut,
              bool secret = false, float height = control::large);

} // namespace measure

} // namespace libliui::ui
