#include "ui/measure.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace libliui::ui::measure {

float line_box(Painter &painter, const TextStyle &style) {
    return painter.ascent(style.size) + painter.descent(style.size);
}

Size text(Painter &painter, std::string_view text_value, const TextStyle &style) {
    if (text_value.empty()) {
        return {};
    }
    return Size{painter.measure(text_value, style), line_box(painter, style)};
}

Size wrapped_text(Painter &painter, std::string_view text_value, const TextStyle &style, float max_width,
                  float line_height) {
    if (text_value.empty()) {
        return {};
    }
    const float height = line_height > 0.0f ? line_height : line_box(painter, style);
    const float width_limit = std::isfinite(max_width) && max_width > 0.0f ? max_width : unbounded;
    std::vector<std::string_view> lines;
    painter.wrap_lines_into(lines, text_value, style, width_limit);
    if (lines.empty()) {
        return {};
    }
    float width = 0.0f;
    for (std::string_view line : lines) {
        width = std::max(width, painter.measure(line, style));
    }
    return Size{std::min(width, width_limit), height * static_cast<float>(lines.size())};
}

Size button(Painter &painter, const Theme &theme, std::string_view label, bool has_icon, float height) {
    const TextStyle style = theme.style(type::label, theme.text, text::medium);
    const float label_width = label.empty() ? 0.0f : painter.measure(label, style);
    const float width = std::round(label_width + (has_icon ? 22.0f : 0.0f) +
                                   (label.empty() ? 18.0f : has_icon ? 32.0f : 36.0f));
    return Size{std::max(0.0f, width), std::max(0.0f, height)};
}

Size chip(Painter &painter, const Theme &theme, std::string_view label, bool has_icon, bool has_lead,
          float height) {
    const TextStyle style = theme.style(type::label, theme.text);
    const float label_width = label.empty() ? 0.0f : painter.measure(label, style);
    const float width = std::ceil(label_width) + 28.0f + (has_icon ? 18.0f : 0.0f) +
                        (has_lead ? 22.0f : 0.0f);
    return Size{std::max(0.0f, width), std::max(0.0f, height)};
}

Size icon_button(float icon_size, float height) {
    const float side = std::max({0.0f, icon_size, height});
    return Size{side, side};
}

} // namespace libliui::ui::measure
