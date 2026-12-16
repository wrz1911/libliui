#include "text/grapheme.hpp"

#include <algorithm>
#include <vector>

#include <graphemebreak.h>

#include "core/utf8.hpp"

namespace libliui::text::grapheme {

namespace {

std::vector<char> breaks(std::string_view s) {
    std::vector<char> result(s.size(), GRAPHEMEBREAK_BREAK);
    if (!s.empty()) {
        static const bool initialized = [] {
            init_graphemebreak();
            return true;
        }();
        (void)initialized;
        set_graphemebreaks_utf8(reinterpret_cast<const utf8_t *>(s.data()), s.size(), "en",
                                result.data());
    }
    return result;
}

} // namespace

std::size_t next(std::string_view s, std::size_t i) {
    if (i >= s.size()) {
        return s.size();
    }
    const std::vector<char> brks = breaks(s);
    for (std::size_t p = 0; p < s.size();) {
        const std::size_t end = utf8::next(s, p);
        const bool boundary = end == s.size() || brks[end - 1] == GRAPHEMEBREAK_BREAK;
        if (boundary && end > i) {
            return end;
        }
        if (end <= p) {
            break;
        }
        p = end;
    }
    return s.size();
}

std::size_t prev(std::string_view s, std::size_t i) {
    i = std::min(i, s.size());
    if (i == 0 || s.empty()) {
        return 0;
    }
    const std::vector<char> brks = breaks(s);
    std::size_t previous = 0;
    for (std::size_t p = 0; p < i;) {
        const std::size_t end = utf8::next(s, p);
        if (end >= i) {
            break;
        }
        const bool boundary = end == s.size() || brks[end - 1] == GRAPHEMEBREAK_BREAK;
        if (boundary) {
            previous = end;
        }
        if (end <= p) {
            break;
        }
        p = end;
    }
    return previous;
}

} // namespace libliui::text::grapheme
