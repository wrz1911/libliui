// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/string_map.hpp"
#include "gfx/renderer.hpp"
#include "text/fonts.hpp"

namespace libliui::text {

    // Where a rasterized glyph or icon lives in the atlas, and its offset from the pen position (buffer px).
    struct AtlasEntry {
        uint16_t x = 0, y = 0, w = 0, h = 0;
        int16_t left = 0, top = 0;
        bool color = false; // in the colour sheet
    };

    // Glyphs and icons, shelf-packed: coverage in an R8 sheet, colour emoji in a premultiplied BGRA sheet made when the
    // first one is drawn. When a sheet is full it grows once (R8 1024² → 2048², BGRA 512² → 1024²), after that that
    // sheet is replaced; the old texture is retired at the end of the draw so glyph prims already recorded in the
    // frame remain valid. reset() still tells the frame builder a sheet was replaced. Sampled linearly: entries drawn at
    // their own size land on texel centres and stay exact, scaled ones (Painter::set_zoom) are filtered.
    class Atlas {
    public:
        Atlas(gfx::Renderer &renderer, Fonts &fonts);
        ~Atlas();

        static uint32_t quantize_size(float size) noexcept {
            return size > 0.f ? static_cast<uint32_t>(size * 4.f + 0.5f) : 0u;
        }

        // size in buffer pixels; subpixel is a quarter-pixel horizontal offset
        // at the raster size (0..15, normally 0..3; supersampling uses more steps).
        const AtlasEntry &glyph(uint16_t face, uint32_t gid, float size,
                                int subpixel, std::uint8_t synthetic = 0) {
            return glyph_q(face, gid, quantize_size(size), subpixel, synthetic);
        }
        const AtlasEntry &glyph_q(uint16_t face, uint32_t gid, uint32_t q,
                                  int subpixel, std::uint8_t synthetic = 0) {
            const bool color = fonts_.is_color(face);
            if (color) {
                subpixel = 0; // bitmaps do not shift by a fraction of a pixel
                synthetic = 0; // colour fonts keep their real design
            }
            const uint64_t key = static_cast<uint64_t>(face) << 50 |
                                 static_cast<uint64_t>(gid) << 24 |
                                 static_cast<uint64_t>(synthetic & 3u) << 40 |
                                 static_cast<uint64_t>(q) << 4 |
                                 static_cast<uint64_t>(subpixel & 0xf);
            const Sheet &sheet = color ? color_ : mono_;
            if (const AtlasEntry *hit = sheet.glyphs.find(key)) {
                return *hit;
            }
            return rasterize_glyph(face, gid, q, subpixel, color, synthetic,
                                   key);
        }
        const AtlasEntry &icon(std::string_view name, int size);

        // Pre-blurred glyph coverage for text shadows. blur is in buffer pixels;
        // the entry includes symmetric padding so the caller only offsets it.
        const AtlasEntry &glyph_shadow(uint16_t face, uint32_t gid,
                                       uint32_t q, int subpixel,
                                       float blur,
                                       std::uint8_t synthetic = 0);

        gfx::TextureId shadow_texture() const {
            return shadow_.texture;
        }
        float shadow_inv_size() const {
            return shadow_.inv_size;
        }

        gfx::TextureId texture() const {
            return mono_.texture;
        }
        uint32_t size() const {
            return mono_.size;
        }
        float inv_size() const {
            return mono_.inv_size;
        }
        gfx::TextureId color_texture() const {
            return color_.texture;
        }
        uint32_t color_size() const {
            return color_.size;
        }
        float color_inv_size() const {
            return color_.inv_size;
        }
        void begin_frame() {
            reset_ = false;
        }
        // Recreate all GPU sheet textures after Renderer::recover_device().
        // Cached glyph rectangles are discarded; later frames rasterize again.
        void reset_after_device_loss();
        bool reset() const {
            return reset_;
        }

    private:
        // Open-addressed power-of-2 flat glyph cache: avoids libstdc++ prime modulo (divq) and heap node chasing.
        struct GlyphTable {
            struct Slot {
                uint64_t key = 0; // 0 = empty; occupied stores raw_key + 1
                AtlasEntry entry{};
            };
            std::vector<Slot> slots;
            size_t count = 0;
            size_t mask = 0;

            static size_t hash(uint64_t k) noexcept {
                k ^= k >> 30;
                k *= 0xbf58476d1ce4e5b9ull;
                k ^= k >> 27;
                return static_cast<size_t>(k);
            }
            const AtlasEntry *find(uint64_t key) const noexcept {
                if (slots.empty()) {
                    return nullptr;
                }
                const uint64_t stored = key + 1;
                size_t idx = hash(stored) & mask;
                for (;;) {
                    const Slot &s = slots[idx];
                    if (s.key == stored) {
                        return &s.entry;
                    }
                    if (s.key == 0) {
                        return nullptr;
                    }
                    idx = (idx + 1) & mask;
                }
            }
            const AtlasEntry &insert(uint64_t key, const AtlasEntry &entry);
            void clear() noexcept {
                std::ranges::fill(slots, Slot{});
                count = 0;
            }
        };
        struct Shelf {
            uint16_t y, h, x;
        };
        struct Sheet {
            VkFormat format;
            uint32_t size, max; // size is 0 until the sheet is made
            float inv_size = 0.f;
            gfx::TextureId texture = 0;
            std::vector<Shelf> shelves;
            GlyphTable glyphs;
            uint16_t next_y = 0;
            bool place(int w, int h, uint16_t &x, uint16_t &y);
        };
        [[gnu::noinline, gnu::cold]]
        const AtlasEntry &rasterize_glyph(uint16_t face, uint32_t gid,
                                          uint32_t q, int subpixel, bool color,
                                          std::uint8_t synthetic, uint64_t key);
        AtlasEntry add(Sheet &sheet, int w, int h, int left, int top, const uint8_t *pixels, int pitch);
        AtlasEntry color_glyph(Face &f, uint32_t gid, float size);
        void clear(Sheet &full);

        gfx::Renderer &renderer_;
        Fonts &fonts_;
        Sheet mono_{VK_FORMAT_R8_UNORM, 1024, 2048, 1.f / 1024.f}, color_{VK_FORMAT_B8G8R8A8_UNORM, 0, 1024, 0.f};
        bool reset_ = false;
        CacheMap<AtlasEntry> icons_;
        std::uint64_t icon_revision_ = 0;
        CacheMap<AtlasEntry> shadow_glyphs_;
        std::vector<uint8_t> scratch_;
        Sheet shadow_{VK_FORMAT_R8_UNORM, 0, 2048, 0.f};
    };

} // namespace libliui::text
