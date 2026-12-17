// Shared subset of the caret geometry used by styled text layout. Kept free
// of font-specific ligature caret data; UI editing keeps its richer caret
// implementation in src/ui/detail/ui/text_caret.

#pragma once

#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

#include "text/shaper.hpp"

namespace libliui::text::selection {

std::size_t offset_at(const Shaped &shaped, std::string_view text, float x);

std::vector<std::pair<float, float>> ranges(const Shaped &shaped,
                                            std::string_view text,
                                            std::size_t from,
                                            std::size_t to);

} // namespace libliui::text::selection
