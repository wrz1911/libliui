#include "text/grapheme.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include <graphemebreak.h>

#include "core/utf8.hpp"

namespace libliui::text::grapheme {

namespace {

constexpr std::size_t max_cached_text = 64 * 1024;

struct BoundaryCache {
    std::string text;
    std::vector<std::size_t> bounds;
    bool valid = false;
};

thread_local BoundaryCache cache;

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

const std::vector<std::size_t> &boundaries(std::string_view s) {
    if (cache.valid && std::string_view(cache.text) == s) {
        return cache.bounds;
    }
    cache.bounds.clear();
    cache.bounds.push_back(0);
    if (!s.empty()) {
        const std::vector<char> brks = breaks(s);
        for (std::size_t p = 0; p < s.size();) {
            const std::size_t end = utf8::next(s, p);
            if (end == s.size() || brks[end - 1] == GRAPHEMEBREAK_BREAK) {
                cache.bounds.push_back(end);
            }
            if (end <= p) {
                break;
            }
            p = end;
        }
    }
    if (cache.bounds.back() != s.size()) {
        cache.bounds.push_back(s.size());
    }
    if (s.size() <= max_cached_text) {
        cache.text.assign(s);
        cache.valid = true;
    } else {
        cache.text.clear();
        cache.valid = false;
    }
    return cache.bounds;
}

} // namespace

std::size_t next(std::string_view s, std::size_t i) {
    if (i >= s.size()) {
        return s.size();
    }
    const std::vector<std::size_t> &b = boundaries(s);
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
    const std::vector<std::size_t> &b = boundaries(s);
    auto it = std::lower_bound(b.begin(), b.end(), i);
    if (it == b.begin()) {
        return 0;
    }
    --it;
    return *it;
}

std::size_t floor(std::string_view s, std::size_t i) {
    i = std::min(i, s.size());
    const std::vector<std::size_t> &b = boundaries(s);
    auto it = std::upper_bound(b.begin(), b.end(), i);
    if (it == b.begin()) {
        return 0;
    }
    --it;
    return *it;
}

std::size_t ceil(std::string_view s, std::size_t i) {
    i = std::min(i, s.size());
    const std::vector<std::size_t> &b = boundaries(s);
    auto it = std::lower_bound(b.begin(), b.end(), i);
    if (it == b.end()) {
        return s.size();
    }
    return *it;
}

} // namespace libliui::text::grapheme
