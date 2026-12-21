#pragma once

#include <array>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <expected>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include "libliui/ui/theme.hpp"

namespace libliui::ui {

struct ThemeFileError {
    libliui_result code = LIBLIUI_RESULT_INVALID_ARGUMENT;
    std::size_t line = 0;
    std::string message;
};

namespace theme_file_detail {

struct ColorName {
    ThemeColor token;
    std::string_view name;
};

inline constexpr std::array<ColorName, 22> color_names{{
    {ThemeColor::bg, "bg"},
    {ThemeColor::surface, "surface"},
    {ThemeColor::elevated, "elevated"},
    {ThemeColor::border, "border"},
    {ThemeColor::text, "text"},
    {ThemeColor::text_dim, "text_dim"},
    {ThemeColor::accent, "accent"},
    {ThemeColor::danger, "danger"},
    {ThemeColor::hover, "hover"},
    {ThemeColor::press, "press"},
    {ThemeColor::shadow, "shadow"},
    {ThemeColor::focus_ring, "focus_ring"},
    {ThemeColor::on_accent, "on_accent"},
    {ThemeColor::faint, "faint"},
    {ThemeColor::line, "line"},
    {ThemeColor::surface_edge, "surface_edge"},
    {ThemeColor::fill, "fill"},
    {ThemeColor::wood, "wood"},
    {ThemeColor::fire, "fire"},
    {ThemeColor::earth, "earth"},
    {ThemeColor::metal, "metal"},
    {ThemeColor::water, "water"},
}};

struct MetricName {
    ThemeMetric token;
    std::string_view name;
};

inline constexpr std::array<MetricName, 10> metric_names{{
    {ThemeMetric::font_size, "font_size"},
    {ThemeMetric::radius, "radius"},
    {ThemeMetric::motion, "motion"},
    {ThemeMetric::focus_ring_width, "focus_ring_width"},
    {ThemeMetric::focus_ring_offset, "focus_ring_offset"},
    {ThemeMetric::contrast_boost, "contrast_boost"},
    {ThemeMetric::field_line_ratio, "field_line_ratio"},
    {ThemeMetric::area_line_ratio, "area_line_ratio"},
    {ThemeMetric::field_pad_x, "field_pad_x"},
    {ThemeMetric::area_pad, "area_pad"},
}};

inline std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() &&
           (text.front() == ' ' || text.front() == '\t' ||
            text.front() == '\r')) {
        text.remove_prefix(1);
    }
    while (!text.empty() &&
           (text.back() == ' ' || text.back() == '\t' ||
            text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

inline std::optional<core::Color> parse_color(std::string_view text) {
    if (text.empty() || text.front() != '#') {
        return std::nullopt;
    }
    text.remove_prefix(1);
    if (text.size() == 3) {
        std::string expanded;
        expanded.reserve(6);
        for (char c : text) {
            expanded.push_back(c);
            expanded.push_back(c);
        }
        text = expanded;
    }
    if (text.size() != 6 && text.size() != 8) {
        return std::nullopt;
    }
    const auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
            return c - 'A' + 10;
        }
        return -1;
    };
    std::array<float, 4> channels{0.0f, 0.0f, 0.0f, 1.0f};
    const std::size_t count = text.size() / 2;
    for (std::size_t index = 0; index < count; ++index) {
        const int high = nibble(text[index * 2]);
        const int low = nibble(text[index * 2 + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        channels[index] = static_cast<float>(high * 16 + low) / 255.0f;
    }
    return core::Color{channels[0], channels[1], channels[2], channels[3]};
}

inline std::string color_text(const core::Color &color) {
    const auto channel = [](float value) {
        return std::clamp(static_cast<int>(std::lround(value * 255.0f)), 0,
                          255);
    };
    std::ostringstream out;
    out << '#';
    out << std::hex << std::setfill('0') << std::setw(2) << channel(color.r)
        << std::setw(2) << channel(color.g) << std::setw(2) << channel(color.b);
    if (channel(color.a) != 255) {
        out << std::setw(2) << channel(color.a);
    }
    return out.str();
}

} // namespace theme_file_detail

/*
 * Applies a flat line-oriented theme override:
 *   accent = #ff7a1a
 *   radius = 12
 *   custom.brand = #ff7a1a
 * Leading '#' lines are comments; inline comments and other keys are errors.
 */
inline std::expected<Theme, ThemeFileError>
apply_theme_text(const Theme &base, std::string_view text) {
    auto cloned = base.clone();
    if (!cloned) {
        return std::unexpected(
            ThemeFileError{cloned.error().code, 0,
                           std::string(cloned.error().message)});
    }
    Theme theme = std::move(*cloned);
    std::size_t line_number = 0;
    while (!text.empty()) {
        ++line_number;
        const std::size_t newline = text.find('\n');
        const std::string_view line =
            newline == std::string_view::npos ? text : text.substr(0, newline);
        text = newline == std::string_view::npos
                   ? std::string_view{}
                   : text.substr(newline + 1);
        const std::string_view trimmed = theme_file_detail::trim(line);
        if (trimmed.empty() || trimmed.front() == '#') {
            continue;
        }
        const std::size_t equals = trimmed.find('=');
        if (equals == std::string_view::npos) {
            return std::unexpected(
                ThemeFileError{LIBLIUI_RESULT_INVALID_ARGUMENT, line_number,
                               "theme line needs key=value"});
        }
        const std::string_view key =
            theme_file_detail::trim(trimmed.substr(0, equals));
        const std::string_view value =
            theme_file_detail::trim(trimmed.substr(equals + 1));
        if (key.empty() || value.empty()) {
            return std::unexpected(
                ThemeFileError{LIBLIUI_RESULT_INVALID_ARGUMENT, line_number,
                               "theme key and value must be non-empty"});
        }
        if (key.starts_with("custom.")) {
            const std::string_view name = key.substr(7);
            if (name.empty()) {
                return std::unexpected(
                    ThemeFileError{LIBLIUI_RESULT_INVALID_ARGUMENT, line_number,
                                   "custom token name is empty"});
            }
            const auto color =
                theme_file_detail::parse_color(value);
            if (!color) {
                return std::unexpected(
                    ThemeFileError{LIBLIUI_RESULT_INVALID_ARGUMENT, line_number,
                                   "invalid color for custom token"});
            }
            auto next = theme.with_custom_color(name, *color);
            if (!next) {
                return std::unexpected(
                    ThemeFileError{next.error().code, line_number,
                                   std::string(next.error().message)});
            }
            theme = std::move(*next);
            continue;
        }
        bool matched = false;
        for (const auto &entry : theme_file_detail::color_names) {
            if (entry.name != key) {
                continue;
            }
            const auto color = theme_file_detail::parse_color(value);
            if (!color) {
                return std::unexpected(
                    ThemeFileError{LIBLIUI_RESULT_INVALID_ARGUMENT, line_number,
                                   "invalid color value"});
            }
            auto next = theme.with_color(entry.token, *color);
            if (!next) {
                return std::unexpected(
                    ThemeFileError{next.error().code, line_number,
                                   std::string(next.error().message)});
            }
            theme = std::move(*next);
            matched = true;
            break;
        }
        if (matched) {
            continue;
        }
        for (const auto &entry : theme_file_detail::metric_names) {
            if (entry.name != key) {
                continue;
            }
            const std::string number(value);
            char *end = nullptr;
            errno = 0;
            const float parsed = std::strtof(number.c_str(), &end);
            if (end == number.c_str() || *end != '\0' || errno == ERANGE ||
                !std::isfinite(parsed) || parsed < 0.0f) {
                return std::unexpected(
                    ThemeFileError{LIBLIUI_RESULT_INVALID_ARGUMENT, line_number,
                                   "invalid metric value"});
            }
            auto next = theme.with_metric(entry.token, parsed);
            if (!next) {
                return std::unexpected(
                    ThemeFileError{next.error().code, line_number,
                                   std::string(next.error().message)});
            }
            theme = std::move(*next);
            matched = true;
            break;
        }
        if (!matched) {
            return std::unexpected(
                ThemeFileError{LIBLIUI_RESULT_INVALID_ARGUMENT, line_number,
                               "unknown theme key"});
        }
    }
    return theme;
}

inline std::expected<Theme, ThemeFileError>
load_theme_file(const Theme &base, std::string_view path) {
    std::ifstream input(std::string(path), std::ios::binary);
    if (!input) {
        return std::unexpected(
            ThemeFileError{LIBLIUI_RESULT_PLATFORM, 0,
                           "cannot open theme file"});
    }
    const std::string text((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
    return apply_theme_text(base, text);
}

inline std::string theme_to_text(const Theme &theme) {
    std::ostringstream out;
    out << "# libliui theme\n";
    for (const auto &entry : theme_file_detail::color_names) {
        if (const auto color = theme.color(entry.token)) {
            out << entry.name << '='
                << theme_file_detail::color_text(*color) << '\n';
        }
    }
    for (const auto &entry : theme_file_detail::metric_names) {
        if (const auto value = theme.metric(entry.token)) {
            out << entry.name << '=' << std::setprecision(9) << *value
                << '\n';
        }
    }
    for (const std::string &name : theme.custom_color_names()) {
        if (const auto color = theme.custom_color(name)) {
            out << "custom." << name << '='
                << theme_file_detail::color_text(*color) << '\n';
        }
    }
    return out.str();
}

} // namespace libliui::ui
