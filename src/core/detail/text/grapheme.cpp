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

std::vector<std::size_t> boundaries(std::string_view s) {
    std::vector<std::size_t> result{0};
    if (s.empty()) {
        return result;
    }
    const std::vector<char> brks = breaks(s);
    for (std::size_t p = 0; p < s.size();) {
        const std::size_t end = utf8::next(s, p);
        if (end == s.size() || brks[end - 1] == GRAPHEMEBREAK_BREAK) {
            result.push_back(end);
        }
        if (end <= p) {
            break;
        }
        p = end;
    }
    if (result.back() != s.size()) {
        result.push_back(s.size());
    }
    return result;
}

} // namespace

std::size_t next(std::string_view s, std::size_t i) {
    if (i >= s.size()) {
        return s.size();
    }
    const std::vector<std::size_t> b = boundaries(s);
    auto it = std::upper_bound(b.begin(), b.end(), i);
    if (it == b.end()) {
        return s.size();
    }
    return *it;
}

std::size_t prev(std::string_view s, std::size_t i) {
    i = std::min(i, s.size());
    if (i == 0 || s.empty()) {
        return 0;
    }
    const std::vector<std::size_t> b = boundaries(s);
    auto it = std::lower_bound(b.begin(), b.end(), i);
    if (it == b.begin()) {
        return 0;
    }
    --it;
    return *it;
}

std::size_t floor(std::string_view s, std::size_t i) {
    i = std::min(i, s.size());
    const std::vector<std::size_t> b = boundaries(s);
    auto it = std::upper_bound(b.begin(), b.end(), i);
    if (it == b.begin()) {
        return 0;
    }
    --it;
    return *it;
}

std::size_t ceil(std::string_view s, std::size_t i) {
    i = std::min(i, s.size());
    const std::vector<std::size_t> b = boundaries(s);
    auto it = std::lower_bound(b.begin(), b.end(), i);
    if (it == b.end()) {
        return s.size();
    }
    return *it;
}

} // namespace libliui::text::grapheme
