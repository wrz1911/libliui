#include "text/grapheme.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <graphemebreak.h>

#include "core/utf8.hpp"

namespace libliui::text::grapheme {

namespace {

constexpr std::size_t max_cached_text = 64 * 1024;
constexpr std::size_t max_large_boundaries = 256 * 1024;

struct BoundaryCache {
    std::string text;
    std::vector<std::size_t> bounds;
    std::array<std::uint64_t, 2> fingerprint{};
    std::size_t large_size = 0;
    bool large = false;
    bool valid = false;
};

thread_local BoundaryCache cache;

std::array<std::uint64_t, 2> fingerprint(std::string_view s) {
    std::uint64_t a = 0xcbf29ce484222325ull;
    std::uint64_t b = 0x84222325cbf29ce4ull;
    for (const unsigned char c : s) {
        a = (a ^ c) * 0x100000001b3ull;
        b = (b ^ static_cast<std::uint64_t>(c + 0xa5)) * 0x9e3779b185ebca87ull;
    }
    const auto mix = [](std::uint64_t x) {
        x += 0x9e3779b97f4a7c15ull;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        return x ^ (x >> 31);
    };
    return {mix(a), mix(b)};
}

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
    if (cache.valid) {
        if (!cache.large && std::string_view(cache.text) == s) {
            return cache.bounds;
        }
        if (cache.large && cache.large_size == s.size() && fingerprint(s) == cache.fingerprint) {
            return cache.bounds;
        }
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
        cache.large = false;
        cache.valid = true;
    } else if (cache.bounds.size() <= max_large_boundaries) {
        cache.text.clear();
        cache.fingerprint = fingerprint(s);
        cache.large_size = s.size();
        cache.large = true;
        cache.valid = true;
    } else {
        cache.text.clear();
        cache.large = false;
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
