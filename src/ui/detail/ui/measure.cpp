#include "ui/measure.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/utf8.hpp"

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

Size toggle(float height) {
    const float h = std::max(0.0f, height);
    return Size{std::round(h * 1.75f), h};
}

Size slider(float width, float height) {
    return Size{std::max(0.0f, width), std::max(0.0f, height)};
}

Size tabs(Painter &painter, const Theme &theme, std::span<const std::string_view> labels,
          float height) {
    const size_t n = std::min(labels.size(), size_t{16});
    if (n == 0) {
        return {};
    }
    const TextStyle style = theme.style(type::lead, theme.text, text::medium);
    float width = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        width += std::max(0.0f, painter.measure(labels[i], style));
    }
    width += 28.0f * static_cast<float>(n - 1);
    return Size{std::max(0.0f, width), std::max(0.0f, height)};
}

Size segmented(Painter &painter, const Theme &theme, std::span<const std::string_view> labels,
               float height, bool proportional) {
    if (labels.empty()) {
        return {};
    }
    const TextStyle style = theme.style(type::label, theme.text, text::medium);
    float widest = 0.0f;
    float proportional_width = 0.0f;
    for (std::string_view label : labels) {
        const float width = std::max(0.0f, painter.measure(label, style));
        widest = std::max(widest, width);
        proportional_width += std::ceil(width) + 24.0f;
    }
    const float equal_width = (std::ceil(widest) + 24.0f) * static_cast<float>(labels.size());
    return Size{proportional ? proportional_width : equal_width, std::max(0.0f, height)};
}

Size text_box(Painter &painter, const Theme &theme, std::string_view text,
              std::string_view placeholder, std::string_view icon, std::string_view shortcut,
              bool secret, float height) {
    height = std::max(0.0f, height);
    const TextStyle style = theme.style(type::label, theme.text);
    std::string masked;
    std::string_view shown = text.empty() ? placeholder : text;
    if (secret && !text.empty()) {
        const size_t count = utf8::count(text);
        masked.reserve(count * 3);
        for (size_t i = 0; i < count; ++i) {
            masked.append("\xe2\x80\xa2");
        }
        shown = masked;
    }
    const float content = shown.empty() ? 0.0f : std::max(0.0f, painter.measure(shown, style));
    float width = theme.field_pad_x + (icon.empty() ? 0.0f : 24.0f) + content;
    if (!text.empty()) {
        width += height;
    } else {
        float key_width = 0.0f;
        if (!shortcut.empty()) {
            const TextStyle key_style = theme.style(type::micro, theme.faint(), text::medium);
            key_width = std::max(18.0f, std::ceil(painter.measure(shortcut, key_style)) + 10.0f);
        }
        width += key_width > 0.0f ? key_width + theme.field_pad_x : theme.field_pad_x;
    }
    return Size{std::max(0.0f, width), height};
}

} // namespace libliui::ui::measure
