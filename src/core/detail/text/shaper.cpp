// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "text/shaper.hpp"

#include <algorithm>
#include <optional>
#include <array>
#include <bit>
#include <inplace_vector>

#include "core/utf8.hpp"
#include "text/bidi.hpp"

namespace libliui::text {

    Shaper::Shaper(Fonts &fonts)
    : fonts_(fonts),
      buf_(hb_buffer_create()) {}
    Shaper::~Shaper() {
        hb_buffer_destroy(buf_);
    }

    void Shaper::clear_cache() {
        cache_.clear();
        glyphs_ = 0;
        next_sweep_ = glyph_budget;
        frame_ = {};
        surface_ = 0;
    }

    // Characters that should stay in the surrounding run whatever font covers them: spaces, joiners, variation
    // selectors, combining marks, the keycap and emoji tags.
    static bool joins_run(char32_t cp) {
        return cp == ' ' || cp == '\t' || cp == 0x200d || cp == 0x20e3 || (cp >= 0xfe00 && cp <= 0xfe0f) || (cp >= 0x300 && cp <= 0x36f) || (cp >= 0xe0020 && cp <= 0xe007f);
    }

    namespace {
        void apply_letter_spacing(Shaped &out, float spacing) {
            if (spacing == 0.0f || out.glyphs.empty()) {
                return;
            }
            std::size_t index = 0;
            std::uint32_t previous = out.glyphs.front().cluster;
            for (std::size_t i = 1; i < out.glyphs.size(); ++i) {
                if (out.glyphs[i].cluster != previous) {
                    ++index;
                    previous = out.glyphs[i].cluster;
                }
                if (index != 0) {
                    out.glyphs[i].x += spacing * static_cast<float>(index);
                }
            }
            out.width += spacing * static_cast<float>(index);
        }
    } // namespace

    const Shaped &Shaper::shape(std::string_view text, uint8_t features, uint16_t override_face,
                                float letter_spacing) {
        const uint32_t variant = static_cast<uint32_t>(features) | (override_face == no_face ? 0u : (static_cast<uint32_t>(override_face) + 1u) << 8);
        const uint32_t spacing_bits =
            std::bit_cast<uint32_t>(letter_spacing);
        const CacheKey::View key{text, variant, spacing_bits};
        const uint32_t cur_frame = std::max<uint32_t>(frame_[surface_], 1);
        if (auto it = cache_.find(key); it != cache_.end()) {
            it->second.used[surface_] = cur_frame;
            return it->second.shaped;
        }
        auto &entry = cache_.emplace(CacheKey(key), Entry{}).first->second;
        entry.used[surface_] = cur_frame;
        Shaped &out = entry.shaped;

        const bool numeric_run = (features & (tabular_nums | mono)) != 0;
        auto is_digit_colon = [&](size_t c) {
            auto is_digit = [](char ch) {
                return ch >= '0' && ch <= '9';
            };
            return c < text.size() && text[c] == ':' &&
                   ((c > 0 && is_digit(text[c - 1]) && (c + 1 == text.size() || text[c + 1] != ' ')) || (c + 1 < text.size() && is_digit(text[c + 1])));
        };

        // Split by UAX #9 embedding level, then by the face covering each
        // character; shape each fragment with its run direction and assemble
        // the fragments in visual order.
        bidi::VisualLine fallback;
        std::optional<bidi::VisualLine> analyzed;
        if (bidi::has_bidi_content(text)) {
            analyzed = bidi::analyze_line(text);
        }
        if (!analyzed) {
            fallback.runs.push_back({0, text.size(), 0});
            fallback.visual_order.push_back(0);
        }
        const bidi::VisualLine &line = analyzed ? *analyzed : fallback;

        struct Fragment {
            std::vector<Glyph> glyphs;
            float width = 0.0f;
        };
        std::vector<Fragment> fragments;
        std::vector<std::vector<std::size_t>> fragments_by_run(line.runs.size());

        hb_font_t *override_hb = override_face == no_face ? nullptr : fonts_.face(override_face).hb;
        for (std::size_t run_index = 0; run_index < line.runs.size(); ++run_index) {
            const bidi::Run &run = line.runs[run_index];
            const bool rtl = (run.level & 1) != 0;
            size_t i = run.begin;
            while (i < run.end) {
                size_t start = i, j = i;
                uint16_t face = 0;
                bool chosen = false;
                while (j < run.end) {
                    size_t k = j;
                    char32_t cp = utf8::decode(text, k);
                    if (!joins_run(cp)) {
                        // Shown as an emoji: anything from the emoji blocks of plane 1, or a character followed by VS16 (UTF-8: EF B8 8F).
                        const bool vs16 = k + 2 < text.size() && static_cast<unsigned char>(text[k]) == 0xef && static_cast<unsigned char>(text[k + 1]) == 0xb8 &&
                                          static_cast<unsigned char>(text[k + 2]) == 0x8f;
                        bool emoji = (cp >= 0x1f000 && cp < 0x20000) || vs16;
                        hb_codepoint_t gid = 0;
                        const uint16_t f = !emoji && override_hb && hb_font_get_nominal_glyph(override_hb, cp, &gid) ? override_face : fonts_.face_for(cp, features, emoji);
                        if (chosen && f != face) {
                            break;
                        }
                        face = f, chosen = true;
                    }
                    j = k;
                }
                if (!chosen) {
                    face = override_face != no_face ? override_face : fonts_.face_for(' ', features, false);
                }
                Face &fc = fonts_.face(face);
                hb_buffer_clear_contents(buf_);
                hb_buffer_add_utf8(buf_, text.data(), static_cast<int>(text.size()), static_cast<unsigned>(start), static_cast<int>(j - start));
                hb_buffer_guess_segment_properties(buf_);
                hb_buffer_set_direction(buf_, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
                std::inplace_vector<hb_feature_t, 16> hb_feats;
                if ((features & tabular_nums) != 0) {
                    hb_feats.push_back({HB_TAG('t', 'n', 'u', 'm'), 1, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END});
                }
                bool has_digit_colon = false;
                if (numeric_run) {
                    for (size_t c = start; c < j; ++c) {
                        if (is_digit_colon(c)) {
                            has_digit_colon = true;
                            if (hb_feats.size() < hb_feats.capacity()) {
                                hb_feats.push_back({HB_TAG('c', 'a', 's', 'e'), 1, static_cast<unsigned>(c), static_cast<unsigned>(c + 1)});
                            }
                        }
                    }
                }
                hb_shape(fc.hb, buf_, hb_feats.empty() ? nullptr : hb_feats.data(), static_cast<unsigned>(hb_feats.size()));
                unsigned n;
                hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf_, &n);
                hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf_, &n);
                float digit_mid = 0.f;
                bool have_digit_mid = false;
                if (has_digit_colon) {
                    hb_codepoint_t d_gid = 0;
                    hb_glyph_extents_t d_ext{};
                    if (hb_font_get_nominal_glyph(fc.hb, '0', &d_gid) && hb_font_get_glyph_extents(fc.hb, d_gid, &d_ext) && d_ext.height != 0) {
                        digit_mid = static_cast<float>(d_ext.y_bearing) + 0.5f * static_cast<float>(d_ext.height);
                        have_digit_mid = true;
                    }
                }
                const float inv_upem = 1.f / fc.upem;
                std::vector<Glyph> glyphs;
                glyphs.reserve(n);
                float width = 0.0f;
                for (unsigned g = 0; g < n; ++g) {
                    float y = static_cast<float>(pos[g].y_offset) * inv_upem;
                    if (has_digit_colon && pos[g].y_offset == 0 && is_digit_colon(info[g].cluster)) {
                        hb_glyph_extents_t c_ext{};
                        if (have_digit_mid && hb_font_get_glyph_extents(fc.hb, info[g].codepoint, &c_ext) && c_ext.height != 0) {
                            const float c_mid = static_cast<float>(c_ext.y_bearing) + 0.5f * static_cast<float>(c_ext.height);
                            y += std::clamp((digit_mid - c_mid) * inv_upem, 0.f, 0.2f);
                        } else {
                            y += 0.07f;
                        }
                    }
                    glyphs.push_back({width + static_cast<float>(pos[g].x_offset) * inv_upem, y, info[g].cluster, static_cast<uint16_t>(info[g].codepoint), face});
                    width += static_cast<float>(pos[g].x_advance) * inv_upem;
                }
                fragments_by_run[run_index].push_back(fragments.size());
                fragments.push_back(Fragment{std::move(glyphs), width});
                i = j;
            }
        }

        std::size_t total_glyphs = 0;
        for (const Fragment &fragment : fragments) {
            total_glyphs += fragment.glyphs.size();
        }
        out.glyphs.reserve(total_glyphs);
        float pen = 0.0f;
        auto append_fragment = [&](std::size_t index) {
            const Fragment &fragment = fragments[index];
            for (Glyph glyph : fragment.glyphs) {
                glyph.x += pen;
                out.glyphs.push_back(glyph);
            }
            pen += fragment.width;
        };
        for (const std::size_t run_index : line.visual_order) {
            if (run_index >= line.runs.size()) {
                continue;
            }
            const std::vector<std::size_t> &indices = fragments_by_run[run_index];
            if ((line.runs[run_index].level & 1) != 0) {
                for (auto it = indices.rbegin(); it != indices.rend(); ++it) {
                    append_fragment(*it);
                }
            } else {
                for (const std::size_t index : indices) {
                    append_fragment(index);
                }
            }
        }
        out.width = pen;
        apply_letter_spacing(out, letter_spacing);
        glyphs_ += out.glyphs.capacity();
        return out;
    }

    Shaped Shaper::shape_directed(std::string_view text, uint8_t features,
                                  uint16_t override_face, bool rtl,
                                  float letter_spacing) {
        Shaped out;
        hb_font_t *override_hb =
            override_face == no_face ? nullptr : fonts_.face(override_face).hb;
        struct Chunk {
            std::vector<Glyph> glyphs;
            float width = 0.0f;
        };
        std::vector<Chunk> chunks;
        size_t i = 0;
        while (i < text.size()) {
            const size_t start = i;
            size_t j = i;
            uint16_t face = 0;
            bool chosen = false;
            while (j < text.size()) {
                size_t k = j;
                char32_t cp = utf8::decode(text, k);
                if (!joins_run(cp)) {
                    const bool vs16 =
                        k + 2 < text.size() &&
                        static_cast<unsigned char>(text[k]) == 0xef &&
                        static_cast<unsigned char>(text[k + 1]) == 0xb8 &&
                        static_cast<unsigned char>(text[k + 2]) == 0x8f;
                    const bool emoji = (cp >= 0x1f000 && cp < 0x20000) || vs16;
                    hb_codepoint_t gid = 0;
                    const uint16_t f =
                        !emoji && override_hb &&
                                hb_font_get_nominal_glyph(override_hb, cp, &gid)
                            ? override_face
                            : fonts_.face_for(cp, features, emoji);
                    if (chosen && f != face) {
                        break;
                    }
                    face = f;
                    chosen = true;
                }
                j = k;
            }
            if (!chosen) {
                face = override_face != no_face
                           ? override_face
                           : fonts_.face_for(' ', features, false);
            }
            Face &fc = fonts_.face(face);
            hb_buffer_clear_contents(buf_);
            hb_buffer_add_utf8(buf_, text.data(),
                               static_cast<int>(text.size()),
                               static_cast<unsigned>(start),
                               static_cast<int>(j - start));
            hb_buffer_guess_segment_properties(buf_);
            hb_buffer_set_direction(buf_,
                                    rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
            hb_shape(fc.hb, buf_, nullptr, 0);
            unsigned n = 0;
            hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf_, &n);
            hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf_, &n);
            const float inv_upem = 1.0f / fc.upem;
            Chunk chunk;
            chunk.glyphs.reserve(n);
            for (unsigned g = 0; g < n; ++g) {
                chunk.glyphs.push_back(
                    {chunk.width + static_cast<float>(pos[g].x_offset) * inv_upem,
                     static_cast<float>(pos[g].y_offset) * inv_upem,
                     info[g].cluster, static_cast<uint16_t>(info[g].codepoint),
                     face});
                chunk.width += static_cast<float>(pos[g].x_advance) * inv_upem;
            }
            chunks.push_back(std::move(chunk));
            i = j;
        }
        if (rtl) {
            std::reverse(chunks.begin(), chunks.end());
        }
        float width = 0.0f;
        for (const auto &chunk : chunks) {
            for (Glyph glyph : chunk.glyphs) {
                glyph.x += width;
                out.glyphs.push_back(glyph);
            }
            width += chunk.width;
        }
        out.width = width;
        apply_letter_spacing(out, letter_spacing);
        return out;
    }

    void Shaper::begin_frame(Surface surface) {
        surface_ = static_cast<size_t>(surface);
        if (glyphs_ >= next_sweep_) {
            // Keep only what each surface shaped on its most recent completed frame; evict all older strings.
            std::erase_if(cache_, [this](auto &kv) {
                for (size_t s = 0; s < frame_.size(); ++s) {
                    if (frame_[s] != 0 && kv.second.used[s] == frame_[s]) {
                        return false;
                    }
                }
                glyphs_ -= kv.second.shaped.glyphs.capacity();
                return true;
            });
            next_sweep_ = std::max(glyph_budget, glyphs_ + glyph_budget / 4);
        }
        if (++frame_[surface_] == 0) {
            frame_[surface_] = 1;
            for (auto &[_, entry] : cache_) {
                entry.used[surface_] = 0;
            }
        }
    }

    void Shaper::release_surface(Surface surface) {
        const auto index = static_cast<size_t>(surface);
        frame_[index] = 0;
        for (auto it = cache_.begin(); it != cache_.end();) {
            it->second.used[index] = 0;
            if (std::ranges::any_of(it->second.used, [](uint32_t g) {
                    return g != 0;
                })) {
                ++it;
            } else {
                glyphs_ -= it->second.shaped.glyphs.capacity();
                it = cache_.erase(it);
            }
        }
        next_sweep_ = glyph_budget;
    }

} // namespace libliui::text
