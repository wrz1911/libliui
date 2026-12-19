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

// True when the text contains a character that can change bidi resolution:
// an RTL letter/mark, a bidi control (LRM/RLM/ALM/embeddings/isolates) or an
// Arabic/Hebrew presentation form. Plain left-to-right text (ASCII, CJK,
// Cyrillic, Greek, ...) returns false; callers can then skip analyze_line(),
// which otherwise allocates several per-line vectors and calls FriBidi.
bool has_bidi_content(std::string_view text);

} // namespace libliui::text::bidi
