#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "text/shaper.hpp"
#include "ui/caret_affinity.hpp"

namespace libliui::ui::text_caret {

// Visual pen position (em) of the caret at a UTF-8 byte boundary. At a bidi
// run boundary affinity selects the previous or next logical character's run;
// missing sides fall back to the available side.
float x_at(const text::Shaped &shaped, std::string_view text, std::size_t byte,
           CaretAffinity affinity = CaretAffinity::next);

// Nearest logical grapheme boundary to a visual x (em).
std::size_t offset_at(const text::Shaped &shaped, std::string_view text, float x,
                      CaretAffinity *affinity = nullptr);

struct VisualStep {
    std::size_t byte = 0;
    CaretAffinity affinity = CaretAffinity::next;
};

// Advances one visual grapheme, crossing a bidi run boundary in visual rather
// than logical order. Returns nullopt at the visual edge of the text.
std::optional<VisualStep> step_visual(std::string_view text, std::size_t byte,
                                      CaretAffinity affinity, CaretMove move);

// Caret at the visual left/right edge of a line; empty text returns {0, next}.
VisualStep visual_edge(std::string_view text, CaretMove side);

// Visual x ranges (em, sorted left-to-right) covering [from, to) logical bytes.
// A selection crossing mixed-direction runs yields multiple ranges.
std::vector<std::pair<float, float>> selection_ranges(const text::Shaped &shaped,
                                                      std::string_view text,
                                                      std::size_t from,
                                                      std::size_t to);

} // namespace libliui::ui::text_caret
