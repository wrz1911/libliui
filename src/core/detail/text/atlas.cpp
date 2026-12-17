// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "text/atlas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

#include "gfx/image.hpp"
#include "text/icons.hpp"

namespace libliui::text {

    Atlas::Atlas(gfx::Renderer &renderer, Fonts &fonts)
    : renderer_(renderer),
      fonts_(fonts) {
        mono_.texture = renderer.create_texture(mono_.size, mono_.size, mono_.format, true);
    }

    Atlas::~Atlas() {
        for (const Sheet *s : {&mono_, &color_, &shadow_}) {
            if (s->size) {
                renderer_.destroy_texture(s->texture);
            }
        }
    }

    bool Atlas::Sheet::place(int w, int h, uint16_t &x, uint16_t &y) {
        Shelf *best = nullptr;
        for (auto &s : shelves) {
            if (h <= s.h && s.h <= h + h / 4 + 2 && s.x + w <= static_cast<int>(size) && (!best || s.h < best->h)) {
                best = &s;
            }
        }
        if (!best) {
            int sh = (h + 3) & ~3;
            if (next_y + sh > static_cast<int>(size)) {
                return false;
            }
            shelves.push_back({next_y, static_cast<uint16_t>(sh), 0});
            next_y += sh;
            best = &shelves.back();
        }
        x = best->x, y = best->y;
        best->x += w;
        return true;
    }

    const AtlasEntry &Atlas::GlyphTable::insert(uint64_t key, const AtlasEntry &entry) {
        if ((count + 1) * 10 >= slots.size() * 7) {
            const size_t cap = slots.empty() ? 512 : slots.size() * 2;
            std::vector<Slot> next(cap);
            const size_t next_mask = cap - 1;
            for (const Slot &s : slots) {
                if (s.key != 0) {
                    size_t idx = hash(s.key) & next_mask;
                    while (next[idx].key != 0) {
                        idx = (idx + 1) & next_mask;
                    }
                    next[idx] = s;
                }
            }
            slots = std::move(next);
            mask = next_mask;
        }
        const uint64_t stored = key + 1;
        size_t idx = hash(stored) & mask;
        while (slots[idx].key != 0 && slots[idx].key != stored) {
            idx = (idx + 1) & mask;
        }
        if (slots[idx].key == 0) {
            ++count;
        }
        slots[idx] = {stored, entry};
        return slots[idx].entry;
    }

    void Atlas::clear(Sheet &full) {
        if (full.size < full.max) {
            renderer_.destroy_texture(full.texture);
            full.size = full.max;
            full.inv_size = 1.f / static_cast<float>(full.size);
            full.texture = renderer_.create_texture(full.size, full.size, full.format, true);
        } else {
            renderer_.discard_uploads(full.texture);
        }
        full.shelves.clear();
        full.next_y = 0;
        full.glyphs.clear();
        if (&full != &color_) {
            icons_.clear();
        }
        if (&full == &shadow_) {
            shadow_glyphs_.clear();
        }
        reset_ = true;
    }

    AtlasEntry Atlas::add(Sheet &sheet, int w, int h, int left, int top, const uint8_t *pixels, int pitch) {
        if (w == 0 || h == 0) {
            return {.left = static_cast<int16_t>(left), .top = static_cast<int16_t>(top)};
        }
        // One pixel of empty border keeps neighbours from bleeding in.
        const size_t texel = sheet.format == VK_FORMAT_R8_UNORM ? 1 : 4;
        int pw = w + 2, ph = h + 2;
        uint16_t x = 0, y = 0;
        if (!sheet.place(pw, ph, x, y)) {
            clear(sheet);
            if (!sheet.place(pw, ph, x, y)) {
                return {};
            }
        }
        scratch_.assign(static_cast<size_t>(pw) * ph * texel, 0);
        for (int r = 0; r < h; ++r) {
            std::memcpy(&scratch_[(static_cast<size_t>(r + 1) * pw + 1) * texel], pixels + static_cast<ptrdiff_t>(r) * pitch, static_cast<size_t>(w) * texel);
        }
        renderer_.upload(sheet.texture, x, y, static_cast<uint32_t>(pw), static_cast<uint32_t>(ph), scratch_.data(), static_cast<uint32_t>(pw * texel));
        return {static_cast<uint16_t>(x + 1), static_cast<uint16_t>(y + 1), static_cast<uint16_t>(w), static_cast<uint16_t>(h),
                static_cast<int16_t>(left),   static_cast<int16_t>(top),    &sheet == &color_};
    }

    // Emoji come as bitmap strikes: the smallest one at least size (or the largest there is), shrunk to size.
    AtlasEntry Atlas::color_glyph(Face &f, uint32_t gid, float size) {
        if (!f.ft || f.ft->num_fixed_sizes == 0) {
            return {};
        }
        auto ppem = [&](int i) {
            return static_cast<float>(f.ft->available_sizes[i].y_ppem) / 64;
        };
        int strike = 0;
        for (int i = 1; i < f.ft->num_fixed_sizes; ++i) {
            const bool fits = ppem(i) >= size, best_fits = ppem(strike) >= size;
            if (fits ? !best_fits || ppem(i) < ppem(strike) : !best_fits && ppem(i) > ppem(strike)) {
                strike = i;
            }
        }
        if (FT_Select_Size(f.ft, strike) || FT_Load_Glyph(f.ft, gid, FT_LOAD_COLOR) || f.ft->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_BGRA) {
            return {};
        }
        if (!color_.size) {
            color_.size = 512;
            color_.inv_size = 1.f / 512.f;
            color_.texture = renderer_.create_texture(color_.size, color_.size, color_.format, true);
        }
        const FT_GlyphSlot slot = f.ft->glyph;
        const FT_Bitmap &b = slot->bitmap;
        const float scale = std::min(1.f, size / ppem(strike));
        const int w = std::max(1, static_cast<int>(std::lround(b.width * scale))), h = std::max(1, static_cast<int>(std::lround(b.rows * scale)));
        const int left = static_cast<int>(std::lround(slot->bitmap_left * scale));
        const int top = static_cast<int>(std::lround(slot->bitmap_top * scale));
        if (w == static_cast<int>(b.width) && h == static_cast<int>(b.rows)) {
            return add(color_, w, h, left, top, b.buffer, b.pitch);
        }
        gfx::Image src{b.width, b.rows, std::vector<uint8_t>(static_cast<size_t>(b.width) * b.rows * 4)};
        for (uint32_t y = 0; y < b.rows; ++y) {
            std::memcpy(src.px.data() + static_cast<size_t>(y) * b.width * 4, b.buffer + static_cast<ptrdiff_t>(y) * b.pitch, static_cast<size_t>(b.width) * 4);
        }
        const gfx::Image dst = gfx::downscale(src, static_cast<uint32_t>(w), static_cast<uint32_t>(h));
        return add(color_, w, h, left, top, dst.px.data(), w * 4);
    }

    const AtlasEntry &Atlas::rasterize_glyph(uint16_t face, uint32_t gid, uint32_t q, int subpixel, bool color, uint64_t key) {
        Face &f = fonts_.face(face);
        AtlasEntry e;
        if (color) {
            e = color_glyph(f, gid, static_cast<float>(q) * 0.25f);
        } else if (f.ft) {
            if (f.last_q != q) {
                FT_Set_Char_Size(f.ft, 0, FT_F26Dot6(q * 16), 0, 0);
                f.last_q = q;
            }
            if (!FT_Load_Glyph(f.ft, gid, FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP)) {
                FT_GlyphSlot slot = f.ft->glyph;
                if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
                    FT_Outline_Translate(&slot->outline, subpixel * 16, 0);
                }
                if (!FT_Render_Glyph(slot, FT_RENDER_MODE_LIGHT)) {
                    e = add(mono_, static_cast<int>(slot->bitmap.width), static_cast<int>(slot->bitmap.rows), slot->bitmap_left, slot->bitmap_top, slot->bitmap.buffer,
                            slot->bitmap.pitch);
                }
            }
        }
        return (color ? color_ : mono_).glyphs.insert(key, e);
    }

    const AtlasEntry &Atlas::icon(std::string_view name, int size) {
        CacheKey::View key{name, static_cast<uint32_t>(size)};
        if (auto it = icons_.find(key); it != icons_.end()) {
            return it->second;
        }
        std::vector<uint8_t> coverage;
        AtlasEntry entry;
        if (rasterize_icon(name, size, coverage)) {
            entry = add(mono_, size, size, 0, size, coverage.data(), size);
        }
        return icons_.emplace(CacheKey(key), entry).first->second;
    }

    const AtlasEntry &Atlas::glyph_shadow(uint16_t face, uint32_t gid,
                                          uint32_t q, int subpixel,
                                          float blur) {
        const std::array<std::uint32_t, 5> key{
            face, gid, q, static_cast<std::uint32_t>(subpixel),
            static_cast<std::uint32_t>(
                std::lround(std::max(blur, 0.0f) * 4.0f))};
        const CacheKey::View view{
            std::string_view(reinterpret_cast<const char *>(key.data()),
                             sizeof(key)),
            0u};
        if (const auto hit = shadow_glyphs_.find(view);
            hit != shadow_glyphs_.end()) {
            return hit->second;
        }
        Face &f = fonts_.face(face);
        AtlasEntry entry;
        if (f.ft) {
            if (f.last_q != q) {
                FT_Set_Char_Size(f.ft, 0, FT_F26Dot6(q * 16), 0, 0);
                f.last_q = q;
            }
            if (!FT_Load_Glyph(f.ft, gid,
                               FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP)) {
                FT_GlyphSlot slot = f.ft->glyph;
                if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
                    FT_Outline_Translate(&slot->outline, subpixel * 16, 0);
                }
                if (!FT_Render_Glyph(slot, FT_RENDER_MODE_LIGHT)) {
                    const FT_Bitmap &bitmap = slot->bitmap;
                    if (bitmap.width != 0 && bitmap.rows != 0 &&
                        bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
                        if (!shadow_.size) {
                            shadow_.size = 2048;
                            shadow_.inv_size = 1.0f / 2048.0f;
                            shadow_.texture = renderer_.create_texture(
                                shadow_.size, shadow_.size,
                                shadow_.format, true);
                        }
                        const int radius =
                            std::max(1, static_cast<int>(std::ceil(blur)));
                        const int pad = radius + 2;
                        const int width =
                            static_cast<int>(bitmap.width) + pad * 2;
                        const int height =
                            static_cast<int>(bitmap.rows) + pad * 2;
                        std::vector<std::uint8_t> source(
                            static_cast<std::size_t>(width) *
                                static_cast<std::size_t>(height),
                            0);
                        for (int row = 0; row < static_cast<int>(bitmap.rows);
                             ++row) {
                            std::memcpy(
                                &source[(static_cast<std::size_t>(row + pad) *
                                             width) +
                                        pad],
                                bitmap.buffer +
                                    static_cast<std::ptrdiff_t>(row) *
                                        bitmap.pitch,
                                static_cast<std::size_t>(bitmap.width));
                        }
                        const float sigma = std::max(blur * 0.5f, 0.5f);
                        std::vector<float> kernel(
                            static_cast<std::size_t>(radius * 2 + 1));
                        float total = 0.0f;
                        for (int i = -radius; i <= radius; ++i) {
                            const float value =
                                std::exp(-0.5f * static_cast<float>(i * i) /
                                         (sigma * sigma));
                            kernel[static_cast<std::size_t>(i + radius)] =
                                value;
                            total += value;
                        }
                        for (float &value : kernel) {
                            value /= total;
                        }
                        std::vector<float> horizontal(
                            static_cast<std::size_t>(width) *
                                static_cast<std::size_t>(height),
                            0.0f);
                        for (int y = 0; y < height; ++y) {
                            for (int x = 0; x < width; ++x) {
                                float value = 0.0f;
                                for (int i = -radius; i <= radius; ++i) {
                                    const int sx = x + i;
                                    if (sx < 0 || sx >= width) {
                                        continue;
                                    }
                                    value +=
                                        static_cast<float>(
                                            source[static_cast<std::size_t>(y) *
                                                       width +
                                                   static_cast<std::size_t>(sx)]) *
                                        kernel[static_cast<std::size_t>(
                                            i + radius)];
                                }
                                horizontal[static_cast<std::size_t>(y) *
                                               width +
                                           static_cast<std::size_t>(x)] =
                                    value;
                            }
                        }
                        std::vector<std::uint8_t> output(
                            static_cast<std::size_t>(width) *
                                static_cast<std::size_t>(height),
                            0);
                        for (int y = 0; y < height; ++y) {
                            for (int x = 0; x < width; ++x) {
                                float value = 0.0f;
                                for (int i = -radius; i <= radius; ++i) {
                                    const int sy = y + i;
                                    if (sy < 0 || sy >= height) {
                                        continue;
                                    }
                                    value +=
                                        horizontal[static_cast<std::size_t>(sy) *
                                                       width +
                                                   static_cast<std::size_t>(x)] *
                                        kernel[static_cast<std::size_t>(
                                            i + radius)];
                                }
                                output[static_cast<std::size_t>(y) *
                                           width +
                                       static_cast<std::size_t>(x)] =
                                    static_cast<std::uint8_t>(
                                        std::clamp(
                                            std::lround(value), 0L, 255L));
                            }
                        }
                        entry = add(
                            shadow_, width, height,
                            static_cast<int>(slot->bitmap_left) - pad,
                            static_cast<int>(slot->bitmap_top) + pad,
                            output.data(), width);
                    }
                }
            }
        }
        return shadow_glyphs_.emplace(CacheKey(view), entry).first->second;
    }

} // namespace libliui::text
