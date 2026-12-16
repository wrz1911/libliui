// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "core/log.hpp"

#include <array>
#include <cstdio>
#include <print>

namespace libliui::log {

    void write(Level level, std::string_view msg) {
        static constexpr std::array tags = {"debug", "info", "warn", "error"};
        std::println(stderr, "{:5} {}", tags[static_cast<int>(level)], msg);
    }

} // namespace libliui::log
