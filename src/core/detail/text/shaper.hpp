// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "core/string_map.hpp"
#include "text/fonts.hpp"

namespace libliui::text {

    // 16 bytes: OpenType glyph ids are 16-bit, so a whole run packs four glyphs to a cache line.
    struct Glyph {
        float x;          // pen position in em from the start of the text
        float y;          // vertical offset in em (up)
        uint32_t cluster; // byte offset of the source text
        uint16_t gid;
        uint16_t face;
    };
    static_assert(sizeof(Glyph) == 16);

    struct Shaped {
        std::vector<Glyph> glyphs;
        float width = 0; // em
    };

    // Shapes in font units so one result serves every size. Results are cached by text.
    class Shaper {
    public:
        enum class Surface : uint8_t {
            window,
            overlay,
            popup,
        };

        explicit Shaper(Fonts &fonts);
        ~Shaper();

        const Shaped &shape(std::string_view text, uint8_t features = 0, uint16_t override_face = no_face,
                            float letter_spacing = 0.0f);
        // Shapes one already-itemized segment with a forced paragraph direction.
        // Used by styled text layout after bidi/style itemization; not cached.
        Shaped shape_directed(std::string_view text, uint8_t features,
                              uint16_t override_face, bool rtl,
                              float letter_spacing = 0.0f);
        void begin_frame(Surface surface);
        void release_surface(Surface surface);
        // Drops all shaped-text results after a Fonts::reconfigure().
        void clear_cache();

    private:
        struct Entry {
            Shaped shaped;
            std::array<uint32_t, 3> used{};
        };
        Fonts &fonts_;
        hb_buffer_t *buf_;
        CacheMap<Entry> cache_;
        static constexpr size_t glyph_budget = 60'000;
        size_t glyphs_ = 0, next_sweep_ = glyph_budget;
        std::array<uint32_t, 3> frame_{};
        size_t surface_ = 0;
    };

} // namespace libliui::text
