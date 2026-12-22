// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <cstdint>
#include <string>

namespace libliui::text {

    struct FontSpec {
        std::string latin, cjk, numeric, lyrics, alternate;
        bool operator==(const FontSpec &) const = default;
    };

    inline constexpr uint16_t no_face = 0xffff;

    enum Feature : uint8_t {
        tabular_nums = 1, // OpenType tnum and the configured numeric face for digits
        medium = 2,
        semibold = 4,
        mono = 8, // dedicated face for clocks and countdowns
        lyrics = 16,
        alternate = 32,
        italic = 64
    };

} // namespace libliui::text
