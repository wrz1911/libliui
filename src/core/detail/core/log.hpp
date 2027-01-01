// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <atomic>
#include <cstdint>
#include <format>
#include <string_view>

namespace libliui::log {

    enum class Level : uint8_t {
        debug,
        info,
        warn,
        error
    };
    inline std::atomic<Level> min_level{Level::info};

    void write(Level level, std::string_view msg);

    template <class... A>
    void debug(std::format_string<A...> f, A &&...a) {
        if (min_level.load(std::memory_order_relaxed) <= Level::debug) {
            write(Level::debug, std::format(f, std::forward<A>(a)...));
        }
    }
    template <class... A>
    void info(std::format_string<A...> f, A &&...a) {
        if (min_level.load(std::memory_order_relaxed) <= Level::info) {
            write(Level::info, std::format(f, std::forward<A>(a)...));
        }
    }
    template <class... A>
    void warn(std::format_string<A...> f, A &&...a) {
        if (min_level.load(std::memory_order_relaxed) <= Level::warn) {
            write(Level::warn, std::format(f, std::forward<A>(a)...));
        }
    }
    template <class... A>
    void error(std::format_string<A...> f, A &&...a) {
        if (min_level.load(std::memory_order_relaxed) <= Level::error) {
            write(Level::error, std::format(f, std::forward<A>(a)...));
        }
    }

} // namespace libliui::log
