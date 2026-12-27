// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <harfbuzz/hb.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/string_map.hpp"
#include "text/style.hpp"

namespace libliui::text {

    // Summary of an installed system font family returned by list_system_fonts().
    struct FontInfo {
        std::string family;
        std::string path; // representative regular face for live WYSIWYG previews
        int index = 0;
        bool cjk = false, mono = false, serif = false;
    };

    // Enumerates usable installed font families via Fontconfig, excluding symbol-only and colour emoji fonts.
    std::vector<FontInfo> list_system_fonts();

    // One font file mapped once; FreeType and HarfBuzz both read the mapping, so font data stays in clean,
    // shared page-cache pages instead of the heap.
    struct Coverage {
        std::vector<uint32_t> pages; // cp >> 8, sorted
        std::vector<std::array<uint32_t, 8>> bits;
        bool has(char32_t cp) const;
    };

    struct Face {
        std::string path;
        int index = 0;
        Coverage coverage;
        const uint8_t *data = nullptr;
        size_t size = 0;
        FT_Face ft = nullptr;
        hb_font_t *hb = nullptr;
        float upem = 1000;
        float ascender = 0.8f, descender = 0.2f; // in em
        uint32_t last_q = 0;                     // last FreeType quarter-pixel size set via FT_Set_Char_Size
        bool color = false;                      // colour bitmaps (emoji), which have their own atlas
        bool preview = false;                    // on-demand picker preview; closed on LRU pressure and trim()
        int style_weight = 400;                  // real face weight (CSS-like), from OS/2 when opened
        bool style_italic = false;               // real face slant, from FreeType style flags
        uint64_t last_used = 0;
    };

    class Fonts {
    public:
        // Regular, medium and semibold. A family that lacks a weight falls back to the nearest it has.
        static constexpr int weights = 3;
        static constexpr int slants = 2;
        static constexpr size_t max_open_previews = 24;

        // Resolves the family's fallback chains for each weight with fontconfig, then shuts fontconfig down.
        explicit Fonts(const FontSpec &spec = {});
        // Rebuilds faces/fallback chains in place (used for live font switching).
        // Callers must invalidate Shaper/Atlas caches after this returns.
        void reconfigure(const FontSpec &spec);
        std::uint64_t instance_id() const {
            return instance_id_;
        }
        ~Fonts();
        Fonts(const Fonts &) = delete;
        Fonts &operator=(const Fonts &) = delete;

        uint16_t face_for(char32_t cp, uint8_t features = 0, bool emoji = false) const;
        // Resolves a primary family for one (weight bucket, italic) pair through
        // Fontconfig. Missing glyphs inside that run still use the global
        // fallback chain. Returns no_face when the family matches nothing.
        uint16_t family_face(std::string_view family,
                             uint8_t features = 0);
        // Synthetic styling bits (synthetic_italic / synthetic_bold) needed
        // when the requested feature has no real face. Opens the face to read
        // its true style; does not change shaping/advance metrics.
        std::uint8_t synthetic_style(uint16_t face, uint8_t features);
        // Registers an on-demand face (e.g. for live font-picker previews), lazily opened on first draw.
        uint16_t preview_face(const std::string &path, int index);
        bool is_color(uint16_t i) const {
            return faces_[i].color;
        }
        size_t open_preview_count() const;
        Face &face(uint16_t i);
        // Closes open preview faces and drops remaining mapped font pages from RSS; they stay in the page cache.
        void trim();

    private:
        struct MappedFile {
            const uint8_t *data = nullptr;
            size_t size = 0;
            uint32_t refs = 0;
        };

        void open(Face &f);
        void close(Face &f);
        void initialize(const FontSpec &spec);
        FT_Library ft_ = nullptr;
        static std::uint64_t next_instance_id();
        StringHashMap<MappedFile> mappings_;
        std::vector<Face> faces_;                           // every face once; stable indices for shaper/atlas caches
        std::uint64_t instance_id_ = next_instance_id();
        std::array<std::vector<uint16_t>, weights * slants> chains_;
        std::array<int, weights * slants> latin_, cjk_, numeric_, mono_, lyrics_, alternate_;
        std::unordered_map<std::string,
                           std::array<uint16_t, weights * slants>>
            family_faces_;
        int color_ = -1; // the colour emoji face
        uint64_t use_clock_ = 0;
        mutable std::array<uint64_t, 1024> lookup_cache_{}; // direct-mapped (cp, weight, flags) -> face index
    };

} // namespace libliui::text
