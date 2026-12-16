#pragma once

#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

#include "text/shaper.hpp"

namespace libliui::ui::text_caret {

// Visual pen position (em) of the caret at a UTF-8 byte boundary. At a bidi
// run boundary the caret takes the start of the run containing the next
// character; at the end of the text it takes the end of the last run.
float x_at(const text::Shaped &shaped, std::string_view text, std::size_t byte);

// Nearest logical grapheme boundary to a visual x (em).
std::size_t offset_at(const text::Shaped &shaped, std::string_view text, float x);

// Visual x ranges (em, sorted left-to-right) covering [from, to) logical bytes.
// A selection crossing mixed-direction runs yields multiple ranges.
std::vector<std::pair<float, float>> selection_ranges(const text::Shaped &shaped,
                                                      std::string_view text,
                                                      std::size_t from,
                                                      std::size_t to);

} // namespace libliui::ui::text_caret
