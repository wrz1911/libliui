#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "libliui/core/canvas.h"
#include "text/style.hpp"

namespace libliui::text::public_style {

inline constexpr std::uint32_t known_flags =
    LIBLIUI_TEXT_STYLE_BOLD | LIBLIUI_TEXT_STYLE_ITALIC |
    LIBLIUI_TEXT_STYLE_UNDERLINE | LIBLIUI_TEXT_STYLE_STRIKETHROUGH |
    LIBLIUI_TEXT_STYLE_OVERLINE | LIBLIUI_TEXT_STYLE_MONO |
    LIBLIUI_TEXT_STYLE_ALTERNATE;

inline constexpr std::size_t base_size =
    offsetof(libliui_text_style, weight);

inline bool has_weight(const libliui_text_style &style) noexcept {
    return style.struct_size >=
           offsetof(libliui_text_style, weight) +
               sizeof(style.weight);
}

inline bool has_family(const libliui_text_style &style) noexcept {
    return style.struct_size >=
               offsetof(libliui_text_style, family) +
                   sizeof(style.family) &&
           style.struct_size >=
               offsetof(libliui_text_style, family_length) +
                   sizeof(style.family_length);
}

inline bool has_line_height(const libliui_text_style &style) noexcept {
    return style.struct_size >=
           offsetof(libliui_text_style, line_height) +
               sizeof(style.line_height);
}

inline bool has_letter_spacing(const libliui_text_style &style) noexcept {
    return style.struct_size >=
           offsetof(libliui_text_style, letter_spacing) +
               sizeof(style.letter_spacing);
}

inline bool has_decoration_color(const libliui_text_style &style) noexcept {
    return style.struct_size >=
           offsetof(libliui_text_style, decoration_color) +
               sizeof(style.decoration_color);
}

inline bool has_decoration_thickness(
    const libliui_text_style &style) noexcept {
    return style.struct_size >=
           offsetof(libliui_text_style, decoration_thickness) +
        sizeof(style.decoration_thickness);
}

inline bool has_underline_style(const libliui_text_style &style) noexcept {
    return style.struct_size >=
           offsetof(libliui_text_style, underline_style) +
               sizeof(style.underline_style);
}

inline bool valid_color(libliui_color color) noexcept {
    return std::isfinite(color.r) && std::isfinite(color.g) &&
           std::isfinite(color.b) && std::isfinite(color.a);
}

inline bool valid(const libliui_text_style &style) noexcept {
    if (style.struct_size < base_size ||
        (style.flags & ~known_flags) != 0 ||
        !std::isfinite(style.size) || style.size <= 0.0f ||
        !valid_color(style.color)) {
        return false;
    }
    if (has_weight(style) && style.weight > 1000) {
        return false;
    }
    if (has_family(style) && style.family_length != 0 &&
        style.family == nullptr) {
        return false;
    }
    if (has_line_height(style) &&
        (!std::isfinite(style.line_height) || style.line_height < 0.0f)) {
        return false;
    }
    if (has_letter_spacing(style) &&
        (!std::isfinite(style.letter_spacing) ||
         style.letter_spacing < 0.0f)) {
        return false;
    }
    if (has_decoration_color(style) &&
        !valid_color(style.decoration_color)) {
        return false;
    }
    if (has_decoration_thickness(style) &&
        (!std::isfinite(style.decoration_thickness) ||
         style.decoration_thickness < 0.0f)) {
        return false;
    }
    if (has_underline_style(style) &&
        style.underline_style > LIBLIUI_TEXT_UNDERLINE_DASHED) {
        return false;
    }
    return true;
}

inline std::uint8_t features(const libliui_text_style &style) noexcept {
    std::uint32_t weight =
        has_weight(style) ? style.weight : 0u;
    if (weight == 0) {
        weight = (style.flags & LIBLIUI_TEXT_STYLE_BOLD) != 0 ? 700u : 400u;
    } else if ((style.flags & LIBLIUI_TEXT_STYLE_BOLD) != 0) {
        weight = std::max(weight, 700u);
    }
    std::uint8_t result = 0;
    if (weight >= 600) {
        result |= libliui::text::semibold;
    } else if (weight >= 500) {
        result |= libliui::text::medium;
    }
    if ((style.flags & LIBLIUI_TEXT_STYLE_MONO) != 0) {
        result |= libliui::text::mono;
    }
    if ((style.flags & LIBLIUI_TEXT_STYLE_ALTERNATE) != 0) {
        result |= libliui::text::alternate;
    }
    if ((style.flags & LIBLIUI_TEXT_STYLE_ITALIC) != 0) {
        result |= libliui::text::italic;
    }
    return result;
}

inline std::string family(const libliui_text_style &style) {
    if (!has_family(style) || style.family_length == 0 ||
        style.family == nullptr) {
        return {};
    }
    return std::string(style.family, style.family_length);
}

inline float line_height(const libliui_text_style &style) noexcept {
    return has_line_height(style) ? style.line_height : 0.0f;
}

inline float letter_spacing(const libliui_text_style &style) noexcept {
    return has_letter_spacing(style) ? style.letter_spacing : 0.0f;
}

inline libliui_color decoration_color(
    const libliui_text_style &style) noexcept {
    if (has_decoration_color(style) &&
        style.decoration_color.a > 0.0f) {
        return style.decoration_color;
    }
    return style.color;
}

inline float decoration_thickness(
    const libliui_text_style &style) noexcept {
    return has_decoration_thickness(style)
               ? style.decoration_thickness
               : 0.0f;
}

inline std::uint32_t underline_style(
    const libliui_text_style &style) noexcept {
    const std::uint32_t value =
        has_underline_style(style) ? style.underline_style : 0u;
    return value == 0u ? LIBLIUI_TEXT_UNDERLINE_SINGLE : value;
}

} // namespace libliui::text::public_style
