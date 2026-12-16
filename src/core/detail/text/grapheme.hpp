#pragma once

#include <cstddef>
#include <string_view>

namespace libliui::text::grapheme {

// Extended grapheme cluster boundaries (UAX #29), as UTF-8 byte offsets.
// i may be any byte offset; next/prev return the following/preceding cluster
// boundary and never leave [0, s.size()].
std::size_t next(std::string_view s, std::size_t i);
std::size_t prev(std::string_view s, std::size_t i);
// Snap i to the start/end of the grapheme cluster containing it.
std::size_t floor(std::string_view s, std::size_t i);
std::size_t ceil(std::string_view s, std::size_t i);

} // namespace libliui::text::grapheme
