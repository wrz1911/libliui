#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace libliui::text::bidi {

enum class Direction : std::uint8_t {
    ltr,
    rtl
};

enum class BaseDirection : std::uint8_t {
    auto_detect,
    ltr,
    rtl
};

// One maximal equal-embedding-level run, as UTF-8 byte offsets in logical order.
struct Run {
    std::size_t begin = 0;
    std::size_t end = 0;
    std::uint8_t level = 0;
};

// Bidi analysis of one line/paragraph. Runs stay in logical order;
// visual_order contains run indices in visual left-to-right order.
struct VisualLine {
    Direction base = Direction::ltr;
    std::vector<Run> runs;
    std::vector<std::size_t> visual_order;
};

// Uses the Unicode Bidirectional Algorithm through FriBidi. Auto detection uses
// the first strong character and falls back to LTR. Returns nullopt when the
// text is too long for FriBidi's index type or FriBidi reports an error.
std::optional<VisualLine> analyze_line(
    std::string_view text, BaseDirection base = BaseDirection::auto_detect);

} // namespace libliui::text::bidi
