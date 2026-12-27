// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "ui/painter.hpp"

#include <algorithm>
#include <cmath>
#include <inplace_vector>
#include <ranges>

#include <linebreak.h>
#include <harfbuzz/hb-ot.h>

#include "core/utf8.hpp"

namespace libliui::ui {

    namespace {

        void encode_blend_mode(std::uint32_t &flags, std::uint32_t mode) {
            flags |= (mode & 7u) << gfx::flag_blend_shift;
            if ((mode & 8u) != 0u) {
                flags |= gfx::flag_blend_high;
            }
        }

        std::vector<char> line_break_opportunities(std::string_view s) {
            std::vector<char> result(s.size(), LINEBREAK_NOBREAK);
            if (!s.empty()) {
                static const bool initialized = [] {
                    init_linebreak();
                    return true;
                }();
                (void)initialized;
                set_linebreaks_utf8(reinterpret_cast<const utf8_t *>(s.data()), s.size(), "en",
                                    result.data());
            }
            return result;
        }

        bool allowed_break_after(const std::vector<char> &brks, std::size_t next_byte) {
            return next_byte > 0 && next_byte < brks.size() &&
                   (brks[next_byte - 1] == LINEBREAK_ALLOWBREAK ||
                    brks[next_byte - 1] == LINEBREAK_MUSTBREAK);
        }

    } // namespace

    void Painter::premul(std::array<float, 4> &out, Color c) const {
        float a = c.a * alpha_;
        out = {c.r * a, c.g * a, c.b * a, a};
    }

    gfx::Readback Painter::render_offscreen(gfx::Renderer &renderer, uint32_t width, uint32_t height, float scale, std::function_ref<void(Painter &)> paint) {
        if (!atlas_) {
            return {};
        }
        for (int pass = 0; pass < 3; ++pass) {
            atlas_->begin_frame();
            begin(scale, 0, 0);
            paint(*this);
            if (!atlas_->reset()) {
                return renderer.render_offscreen(width, height, prims_);
            }
        }
        return {};
    }

    void Painter::capture(std::vector<gfx::Prim> &dest, float scale, std::function_ref<void(Painter &)> paint) {
        Painter sub(shaper_, fonts_);
        sub.atlas_ = atlas_;
        sub.prims_ = std::move(dest);
        sub.begin(scale, 0, 0);
        paint(sub);
        dest = std::move(sub.prims_);
    }

    std::unique_ptr<Painter> Painter::make_capture(float scale,
                                                    float origin_x,
                                                    float origin_y) const {
        auto sub = std::make_unique<Painter>(shaper_, fonts_);
        sub->atlas_ = atlas_;
        sub->begin(scale, origin_x, origin_y);
        return sub;
    }

    void Painter::begin(float scale, float origin_x, float origin_y) {
        prims_.clear();
        deferred_.clear();
        deferring_ = false;
        clips_.clear();
        clip_ = {0, 0, 1e9f, 1e9f};
        scale_ = scale, ox_ = origin_x, oy_ = origin_y, alpha_ = 1;
        zoom_ = 1;
        wipe_.reset();
        lifts_ = {};
        runs_.clear();
    }

    float Painter::snap(float v) const {
        return std::round(v * scale_);
    }

    bool Painter::clipped_out(float x0, float y0, float x1, float y1, float pad) const {
        const auto &c = clip_;
        return x1 + pad <= c[0] || y1 + pad <= c[1] || x0 - pad >= c[2] || y0 - pad >= c[3];
    }

    bool Painter::clipped_out_rotated(float x0, float y0, float x1, float y1, float angle, float pad) const {
        if (angle == 0.f) {
            return clipped_out(x0, y0, x1, y1, pad);
        }
        const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
        const float hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
        const float ca = std::abs(std::cos(angle)), sa = std::abs(std::sin(angle));
        const float rx = ca * hx + sa * hy, ry = sa * hx + ca * hy;
        return clipped_out(cx - rx, cy - ry, cx + rx, cy + ry, pad);
    }

    gfx::Prim &Painter::emit(gfx::Kind kind, float x0, float y0, float x1, float y1) {
        gfx::Prim &p = (deferring_ ? deferred_ : prims_).emplace_back();
        p.rect[0] = x0, p.rect[1] = y0, p.rect[2] = x1 - x0, p.rect[3] = y1 - y0;
        p.clip = clip_;
        p.info[0] = static_cast<uint32_t>(kind);
        if (draw_observer_ && scale_ != 0.0f) {
            draw_observer_(
                static_cast<std::uint32_t>(kind),
                Rect{x0 / scale_ - ox_, y0 / scale_ - oy_,
                     (x1 - x0) / scale_, (y1 - y0) / scale_});
        }
        return p;
    }

    void Painter::emit_gradient(Rect r, Color a, Color b, float radius, uint32_t flag, float angle) {
        if (r.w <= 0 || r.h <= 0 || std::max(a.a, b.a) * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float x0 = (r.x + ox_) * scale_, y0 = (r.y + oy_) * scale_, x1 = (r.right() + ox_) * scale_, y1 = (r.bottom() + oy_) * scale_;
        if (clipped_out_rotated(x0, y0, x1, y1, angle)) {
            return;
        }
        auto &p = emit(gfx::Kind::rect, x0, y0, x1, y1);
        premul(p.color, a);
        premul(p.color2, b);
        p.radii.fill(radius * scale_);
        p.params[3] = angle;
        p.info[2] = flag;
    }

    gfx::Prim &Painter::emit_zoomed(gfx::Kind kind, float x0, float y0, float w, float h) {
        if (zoom_ == 1) {
            return emit(kind, x0, y0, x0 + w, y0 + h);
        }
        x0 = zx_ + (x0 - zx_) * zoom_, y0 = zy_ + (y0 - zy_) * zoom_;
        return emit(kind, x0, y0, x0 + w * zoom_, y0 + h * zoom_);
    }

    void Painter::rect(Rect r, Color fill, float radius) {
        rect(r, fill, radius, {}, 0);
    }

    void Painter::rect(Rect r, Color fill, float radius, Color border, float border_width, float angle) {
        if (r.w <= 0 || r.h <= 0 || (fill.a * alpha_ <= 1.f / 512.f && (border_width <= 0 || border.a * alpha_ <= 1.f / 512.f))) {
            return;
        }
        float x0 = (r.x + ox_) * scale_, y0 = (r.y + oy_) * scale_;
        float x1 = (r.right() + ox_) * scale_, y1 = (r.bottom() + oy_) * scale_;
        // Keep 1px hairlines crisp on physical pixel rows/columns while letting surfaces and controls glide smoothly.
        if (radius == 0 && border_width == 0 && angle == 0) {
            if (r.h <= 1.f && r.w > 2.f) {
                y0 = snap(r.y + oy_);
                y1 = y0 + std::max(1.f, std::round(r.h * scale_));
            } else if (r.w <= 1.f && r.h > 2.f) {
                x0 = snap(r.x + ox_);
                x1 = x0 + std::max(1.f, std::round(r.w * scale_));
            }
        }
        if (clipped_out_rotated(x0, y0, x1, y1, angle)) {
            return;
        }
        auto &p = emit(gfx::Kind::rect, x0, y0, x1, y1);
        premul(p.color, fill);
        premul(p.color2, border);
        p.radii.fill(radius * scale_);
        p.params[0] = border_width > 0 ? std::max(1.f, border_width * scale_) : 0;
        p.params[3] = angle;
    }

    void Painter::rect(Rect r, Color fill, const std::array<float, 4> &radii) {
        if (r.w <= 0 || r.h <= 0 || fill.a * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float x0 = (r.x + ox_) * scale_, y0 = (r.y + oy_) * scale_, x1 = (r.right() + ox_) * scale_, y1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(x0, y0, x1, y1)) {
            return;
        }
        auto &p = emit(gfx::Kind::rect, x0, y0, x1, y1);
        premul(p.color, fill);
        std::ranges::transform(radii, p.radii.begin(), [this](float radius) {
            return radius * scale_;
        });
    }

    void Painter::gradient(Rect r, Color top, Color bottom, float radius, float angle) {
        emit_gradient(r, top, bottom, radius, gfx::flag_gradient, angle);
    }

    void Painter::hairline(Rect r, Color color) {
        if (r.w <= 0.0f || r.h <= 0.0f) {
            return;
        }
        const float thickness = 1.0f / std::max(1.0f, scale_);
        if (r.w >= r.h) {
            rect({r.x, r.y + (r.h - thickness) * 0.5f, r.w, thickness}, color, 0);
        } else {
            rect({r.x + (r.w - thickness) * 0.5f, r.y, thickness, r.h}, color, 0);
        }
    }

    void Painter::hgradient(Rect r, Color left, Color right, float radius) {
        emit_gradient(r, left, right, radius, gfx::flag_hgradient);
    }

    void Painter::shimmer(Rect r, Color base, Color highlight, float radius, Shimmer band) {
        if (r.w <= 0 || r.h <= 0 || std::max(base.a, highlight.a) * alpha_ <= 1.f / 512.f || band.half_width <= 0.f) {
            return;
        }
        const float x0 = (r.x + ox_) * scale_, y0 = (r.y + oy_) * scale_, x1 = (r.right() + ox_) * scale_, y1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(x0, y0, x1, y1)) {
            return;
        }
        auto &p = emit(gfx::Kind::rect, x0, y0, x1, y1);
        premul(p.color, base);
        premul(p.color2, highlight);
        p.radii.fill(radius * scale_);
        const float inv = 1.f / (band.half_width * scale_);
        p.params = {band.dx * inv, band.dy * inv, (band.at + ox_ * band.dx + oy_ * band.dy) / band.half_width, 0};
        p.info[2] = gfx::flag_shimmer;
    }

    void Painter::shadow(Rect r, float radius, float blur, Color color, bool cutout, std::optional<Rect> hole, float angle) {
        if (r.w <= 0 || r.h <= 0 || color.a * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float sigma = std::max(0.5f, blur * 0.5f * scale_);
        const float pad = 3.f * sigma;
        const float x0 = (r.x + ox_) * scale_, y0 = (r.y + oy_) * scale_, x1 = (r.right() + ox_) * scale_, y1 = (r.bottom() + oy_) * scale_;
        if (clipped_out_rotated(x0, y0, x1, y1, angle, pad)) {
            return;
        }
        const float rad = radius * scale_;
        auto emit_strip = [&](const std::array<float, 4> &clip) {
            if (clip[2] <= clip[0] || clip[3] <= clip[1]) {
                return;
            }
            if (angle == 0.f && (x1 + pad <= clip[0] || y1 + pad <= clip[1] || x0 - pad >= clip[2] || y0 - pad >= clip[3])) {
                return;
            }
            auto &p = emit(gfx::Kind::shadow, x0, y0, x1, y1);
            p.clip = clip;
            premul(p.color, color);
            p.radii.fill(rad);
            p.params[1] = sigma;
            p.params[3] = angle;
            if (cutout) {
                p.info[2] = gfx::flag_cutout;
            }
        };
        auto split_around = [&](float ix0, float iy0, float ix1, float iy1) {
            if (ix1 <= ix0 || iy1 <= iy0) {
                return false;
            }
            const auto &c = clip_;
            const float mid_y0 = std::max(c[1], iy0), mid_y1 = std::min(c[3], iy1);
            emit_strip({c[0], c[1], c[2], std::min(c[3], iy0)});
            emit_strip({c[0], std::max(c[1], iy1), c[2], c[3]});
            emit_strip({c[0], mid_y0, std::min(c[2], ix0), mid_y1});
            emit_strip({std::max(c[0], ix1), mid_y0, c[2], mid_y1});
            return true;
        };
        if (angle == 0.f && cutout) {
            // Skip rasterizing the opaque interior masked out by FLAG_CUTOUT by splitting into 4 disjoint strips.
            if (split_around(std::ceil(x0 + rad + 1.f), std::ceil(y0 + rad + 1.f), std::floor(x1 - rad - 1.f), std::floor(y1 - rad - 1.f))) {
                return;
            }
        } else if (angle == 0.f && hole && hole->w > 0 && hole->h > 0) {
            if (split_around(std::ceil((hole->x + ox_) * scale_), std::ceil((hole->y + oy_) * scale_), std::floor((hole->right() + ox_) * scale_),
                             std::floor((hole->bottom() + oy_) * scale_))) {
                return;
            }
        }
        emit_strip(clip_);
    }

    void Painter::icon(std::string_view name, Rect r, Color color) {
        if (color.a * alpha_ <= 1.f / 512.f) {
            return;
        }
        int size = static_cast<int>(std::lround(std::min(r.w, r.h) * scale_));
        if (size <= 0) {
            return;
        }
        const float fsize = static_cast<float>(size);
        const float px_x0 = (r.x + ox_) * scale_ + (r.w * scale_ - fsize) * 0.5f;
        const float px_y0 = (r.y + oy_) * scale_ + (r.h * scale_ - fsize) * 0.5f;
        const float raw_x0 = zoom_ == 1 ? std::round(px_x0) : px_x0;
        const float raw_y0 = zoom_ == 1 ? std::round(px_y0) : px_y0;
        const float zx0 = zoom_ == 1 ? raw_x0 : zx_ + (raw_x0 - zx_) * zoom_;
        const float zy0 = zoom_ == 1 ? raw_y0 : zy_ + (raw_y0 - zy_) * zoom_;
        const float zsz = fsize * zoom_;
        if (!recording_ && clipped_out(zx0, zy0, zx0 + zsz, zy0 + zsz, 0.f)) {
            return;
        }
        if (atlas_) {
            const auto &entry = atlas_->icon(name, size);
            if (!entry.w) {
                return;
            }
            if (!clipped_out(zx0, zy0, zx0 + entry.w * zoom_, zy0 + entry.h * zoom_, 0.f)) {
                auto &prim = emit_zoomed(gfx::Kind::glyph, raw_x0, raw_y0, entry.w, entry.h);
                premul(prim.color, color);
                const float inv = atlas_->inv_size();
                prim.uv[0] = entry.x * inv, prim.uv[1] = entry.y * inv, prim.uv[2] = (entry.x + entry.w) * inv, prim.uv[3] = (entry.y + entry.h) * inv;
                prim.info[1] = atlas_->texture();
            }
        }
        if (recording_) {
            note(name, r, color.a * alpha_, false, true);
        }
    }

    void Painter::image(Rect r, gfx::TextureId tex, float radius, Color tint,
                        Rect uv, bool dither, float angle, bool alpha_mask,
                        std::uint32_t blend_mode,
                        std::uint32_t color_space) {
        if (r.w <= 0 || r.h <= 0 || tint.a * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float x0 = (r.x + ox_) * scale_, y0 = (r.y + oy_) * scale_, x1 = (r.right() + ox_) * scale_, y1 = (r.bottom() + oy_) * scale_;
        if (clipped_out_rotated(x0, y0, x1, y1, angle)) {
            return;
        }
        auto &p = emit(gfx::Kind::image, x0, y0, x1, y1);
        premul(p.color, tint);
        p.radii.fill(radius * scale_);
        p.uv[0] = uv.x, p.uv[1] = uv.y, p.uv[2] = uv.right(), p.uv[3] = uv.bottom();
        p.params[3] = angle;
        p.info[1] = tex;
        if (dither) {
            p.info[2] |= gfx::flag_gradient;
        }
        if (alpha_mask) {
            p.info[2] |= gfx::flag_alpha_mask;
        }
        encode_blend_mode(p.info[2], blend_mode);
        if (color_space != 0) {
            p.info[2] |=
                (color_space & 7u) << gfx::flag_source_color_shift;
        }
    }

    void Painter::mask_gradient(Rect r, gfx::TextureId mask, Color start,
                                Color end, float x0, float y0, float x1,
                                float y1, std::uint32_t blend_mode) {
        if (r.w <= 0 || r.h <= 0 ||
            std::max(start.a, end.a) * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float rx0 = (r.x + ox_) * scale_;
        const float ry0 = (r.y + oy_) * scale_;
        const float rx1 = (r.right() + ox_) * scale_;
        const float ry1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(rx0, ry0, rx1, ry1)) {
            return;
        }
        auto &p = emit(gfx::Kind::mask_gradient, rx0, ry0, rx1, ry1);
        premul(p.color, start);
        premul(p.color2, end);
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = mask;
        encode_blend_mode(p.info[2], blend_mode);
        p.radii = {(x0 + ox_) * scale_, (y0 + oy_) * scale_,
                   (x1 - x0) * scale_, (y1 - y0) * scale_};
    }

    void Painter::mask_radial_gradient(Rect r, gfx::TextureId mask,
                                       Color start, Color end, float cx,
                                       float cy, float radius, float inv_xx,
                                       float inv_xy, float inv_yx,
                                       float inv_yy,
                                       std::uint32_t blend_mode) {
        if (r.w <= 0 || r.h <= 0 ||
            std::max(start.a, end.a) * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float rx0 = (r.x + ox_) * scale_;
        const float ry0 = (r.y + oy_) * scale_;
        const float rx1 = (r.right() + ox_) * scale_;
        const float ry1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(rx0, ry0, rx1, ry1)) {
            return;
        }
        auto &p = emit(gfx::Kind::mask_radial_gradient, rx0, ry0, rx1, ry1);
        premul(p.color, start);
        premul(p.color2, end);
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = mask;
        encode_blend_mode(p.info[2], blend_mode);
        p.radii = {(cx + ox_) * scale_, (cy + oy_) * scale_, radius, 0.0f};
        p.params = {inv_xx, inv_xy, inv_yx, inv_yy};
    }

    void Painter::mask_gradient_lut(Rect r, gfx::TextureId mask,
                                    gfx::TextureId gradient, float x0,
                                    float y0, float x1, float y1,
                                    std::uint32_t blend_mode) {
        if (r.w <= 0 || r.h <= 0 || alpha_ <= 1.f / 512.f) {
            return;
        }
        const float rx0 = (r.x + ox_) * scale_;
        const float ry0 = (r.y + oy_) * scale_;
        const float rx1 = (r.right() + ox_) * scale_;
        const float ry1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(rx0, ry0, rx1, ry1)) {
            return;
        }
        auto &p = emit(gfx::Kind::mask_gradient, rx0, ry0, rx1, ry1);
        // LUT already carries stop alpha; p.color.a supplies Canvas alpha.
        p.color = {0.0f, 0.0f, 0.0f, alpha_};
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = mask;
        p.info[3] = gradient;
        p.info[2] |= gfx::flag_gradient_lut;
        encode_blend_mode(p.info[2], blend_mode);
        p.radii = {(x0 + ox_) * scale_, (y0 + oy_) * scale_,
                   (x1 - x0) * scale_, (y1 - y0) * scale_};
    }

    void Painter::mask_radial_gradient_lut(
        Rect r, gfx::TextureId mask, gfx::TextureId gradient, float cx,
        float cy, float radius, float inv_xx, float inv_xy, float inv_yx,
        float inv_yy, std::uint32_t blend_mode) {
        if (r.w <= 0 || r.h <= 0 || alpha_ <= 1.f / 512.f) {
            return;
        }
        const float rx0 = (r.x + ox_) * scale_;
        const float ry0 = (r.y + oy_) * scale_;
        const float rx1 = (r.right() + ox_) * scale_;
        const float ry1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(rx0, ry0, rx1, ry1)) {
            return;
        }
        auto &p = emit(gfx::Kind::mask_radial_gradient, rx0, ry0, rx1, ry1);
        // LUT already carries stop alpha; p.color.a supplies Canvas alpha.
        p.color = {0.0f, 0.0f, 0.0f, alpha_};
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = mask;
        p.info[3] = gradient;
        p.info[2] |= gfx::flag_gradient_lut;
        encode_blend_mode(p.info[2], blend_mode);
        p.radii = {(cx + ox_) * scale_, (cy + oy_) * scale_, radius, 0.0f};
        p.params = {inv_xx, inv_xy, inv_yx, inv_yy};
    }

    void Painter::mask_conic_gradient(Rect r, gfx::TextureId mask,
                                      Color start, Color end, float cx,
                                      float cy, float start_angle,
                                      float inv_xx, float inv_xy, float inv_yx,
                                      float inv_yy,
                                      std::uint32_t blend_mode) {
        if (r.w <= 0 || r.h <= 0 ||
            std::max(start.a, end.a) * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float rx0 = (r.x + ox_) * scale_;
        const float ry0 = (r.y + oy_) * scale_;
        const float rx1 = (r.right() + ox_) * scale_;
        const float ry1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(rx0, ry0, rx1, ry1)) {
            return;
        }
        auto &p = emit(gfx::Kind::mask_conic_gradient, rx0, ry0, rx1, ry1);
        premul(p.color, start);
        premul(p.color2, end);
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = mask;
        encode_blend_mode(p.info[2], blend_mode);
        p.radii = {(cx + ox_) * scale_, (cy + oy_) * scale_, start_angle,
                   0.0f};
        p.params = {inv_xx, inv_xy, inv_yx, inv_yy};
    }

    void Painter::mask_conic_gradient_lut(
        Rect r, gfx::TextureId mask, gfx::TextureId gradient, float cx,
        float cy, float start_angle, float inv_xx, float inv_xy, float inv_yx,
        float inv_yy, std::uint32_t blend_mode) {
        if (r.w <= 0 || r.h <= 0 || alpha_ <= 1.f / 512.f) {
            return;
        }
        const float rx0 = (r.x + ox_) * scale_;
        const float ry0 = (r.y + oy_) * scale_;
        const float rx1 = (r.right() + ox_) * scale_;
        const float ry1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(rx0, ry0, rx1, ry1)) {
            return;
        }
        auto &p = emit(gfx::Kind::mask_conic_gradient, rx0, ry0, rx1, ry1);
        // LUT already carries stop alpha; p.color.a supplies Canvas alpha.
        p.color = {0.0f, 0.0f, 0.0f, alpha_};
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = mask;
        p.info[3] = gradient;
        p.info[2] |= gfx::flag_gradient_lut;
        encode_blend_mode(p.info[2], blend_mode);
        p.radii = {(cx + ox_) * scale_, (cy + oy_) * scale_, start_angle,
                   0.0f};
        p.params = {inv_xx, inv_xy, inv_yx, inv_yy};
    }

    void Painter::mask_image(Rect r, gfx::TextureId mask, gfx::TextureId image,
                             Color tint, float image_x0, float image_y0,
                             float image_x1, float image_y1, float origin_x,
                             float origin_y, float inv_xx, float inv_xy,
                             float inv_yx, float inv_yy,
                             std::uint32_t blend_mode,
                             std::uint32_t image_color_space, bool tile,
                             bool tile_x, bool tile_y) {
        if (r.w <= 0 || r.h <= 0 || tint.a * alpha_ <= 1.f / 512.f ||
            image_x1 <= image_x0 || image_y1 <= image_y0) {
            return;
        }
        const float rx0 = (r.x + ox_) * scale_;
        const float ry0 = (r.y + oy_) * scale_;
        const float rx1 = (r.right() + ox_) * scale_;
        const float ry1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(rx0, ry0, rx1, ry1)) {
            return;
        }
        auto &p = emit(gfx::Kind::mask_image, rx0, ry0, rx1, ry1);
        premul(p.color, tint);
        p.uv = {(origin_x + ox_) * scale_, (origin_y + oy_) * scale_, 0.0f,
                0.0f};
        p.info[1] = mask;
        p.info[3] = image;
        encode_blend_mode(p.info[2], blend_mode);
        if (image_color_space != 0) {
            p.info[2] |=
                (image_color_space & 7u) << gfx::flag_source_color_shift;
        }
        if (tile) {
            p.info[2] |= gfx::flag_image_tile;
        }
        if (tile_x) {
            p.info[2] |= gfx::flag_image_tile_x;
        }
        if (tile_y) {
            p.info[2] |= gfx::flag_image_tile_y;
        }
        p.radii = {image_x0, image_y0, image_x1, image_y1};
        p.params = {inv_xx, inv_xy, inv_yx, inv_yy};
    }

    void Painter::mask_pattern(Rect r, gfx::TextureId mask,
                               gfx::TextureId image, Color tint,
                               float image_width, float image_height,
                               float tx, float ty, float inv_xx,
                               float inv_xy, float inv_yx, float inv_yy,
                               std::uint32_t blend_mode,
                               std::uint32_t image_color_space,
                               std::uint32_t repeat) {
        if (r.w <= 0 || r.h <= 0 || tint.a * alpha_ <= 1.f / 512.f ||
            image_width <= 0 || image_height <= 0) {
            return;
        }
        const float rx0 = (r.x + ox_) * scale_;
        const float ry0 = (r.y + oy_) * scale_;
        const float rx1 = (r.right() + ox_) * scale_;
        const float ry1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(rx0, ry0, rx1, ry1)) {
            return;
        }
        auto &p = emit(gfx::Kind::mask_image, rx0, ry0, rx1, ry1);
        premul(p.color, tint);
        // p.uv is the buffer position of the pattern origin (Canvas logical
        // tx/ty); p.params map buffer deltas to pattern pixel coordinates.
        p.uv = {(tx + ox_) * scale_, (ty + oy_) * scale_, 0.0f, 0.0f};
        p.info[1] = mask;
        p.info[3] = image;
        encode_blend_mode(p.info[2], blend_mode);
        if (image_color_space != 0) {
            p.info[2] |=
                (image_color_space & 7u) << gfx::flag_source_color_shift;
        }
        p.info[2] |= gfx::flag_pattern;
        if (repeat != 1u && repeat != 3u) {
            p.info[2] |= gfx::flag_pattern_repeat_y;
        }
        if (repeat != 2u && repeat != 3u) {
            p.info[2] |= gfx::flag_pattern_repeat_x;
        }
        p.radii = {0.0f, 0.0f, image_width, image_height};
        p.params = {inv_xx, inv_xy, inv_yx, inv_yy};
    }

    void Painter::filtered_layer(Rect layer, gfx::TextureId layer_texture,
                                 gfx::TextureId mask_texture, Rect mask,
                                 Color tint, float blur,
                                 std::uint32_t blend_mode,
                                 std::uint32_t color_space) {
        if (layer.w <= 0 || layer.h <= 0 || tint.a * alpha_ <= 1.f / 512.f ||
            !std::isfinite(blur) || blur < 0.0f) {
            return;
        }
        const float lx0 = (layer.x + ox_) * scale_;
        const float ly0 = (layer.y + oy_) * scale_;
        const float lx1 = (layer.right() + ox_) * scale_;
        const float ly1 = (layer.bottom() + oy_) * scale_;
        if (clipped_out(lx0, ly0, lx1, ly1)) {
            return;
        }
        auto &p = emit(gfx::Kind::filtered_layer, lx0, ly0, lx1, ly1);
        premul(p.color, tint);
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = mask_texture;
        p.info[3] = layer_texture;
        encode_blend_mode(p.info[2], blend_mode);
        p.info[2] |= (color_space & 7u) << gfx::flag_source_color_shift;
        p.radii.fill(0.0f);
        p.color2 = {blur * scale_, 0.0f, 0.0f, 0.0f};
        if (mask_texture != 0) {
            const float mx0 = (mask.x + ox_) * scale_;
            const float my0 = (mask.y + oy_) * scale_;
            const float mx1 = (mask.right() + ox_) * scale_;
            const float my1 = (mask.bottom() + oy_) * scale_;
            p.params = {mx0, my0, mx1 - mx0, my1 - my0};
        } else {
            p.params.fill(0.0f);
        }
    }

    void Painter::masked_layer(Rect layer, gfx::TextureId layer_texture,
                               gfx::TextureId mask_texture, Rect mask,
                               Color tint, std::uint32_t blend_mode,
                               std::uint32_t color_space) {
        if (layer.w <= 0 || layer.h <= 0 || mask.w <= 0 || mask.h <= 0 ||
            tint.a * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float lx0 = (layer.x + ox_) * scale_;
        const float ly0 = (layer.y + oy_) * scale_;
        const float lx1 = (layer.right() + ox_) * scale_;
        const float ly1 = (layer.bottom() + oy_) * scale_;
        if (clipped_out(lx0, ly0, lx1, ly1)) {
            return;
        }
        const float mx0 = (mask.x + ox_) * scale_;
        const float my0 = (mask.y + oy_) * scale_;
        const float mx1 = (mask.right() + ox_) * scale_;
        const float my1 = (mask.bottom() + oy_) * scale_;
        auto &p = emit(gfx::Kind::masked_layer, lx0, ly0, lx1, ly1);
        premul(p.color, tint);
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = mask_texture;
        p.info[3] = layer_texture;
        encode_blend_mode(p.info[2], blend_mode);
        p.info[2] |= (color_space & 7u) << gfx::flag_source_color_shift;
        p.radii.fill(0.0f);
        p.params = {mx0, my0, mx1 - mx0, my1 - my0};
    }

    void Painter::texture_shadow(Rect r, gfx::TextureId shadow_tex,
                                 Color color, float offset_x,
                                 float offset_y, float source_width,
                                 float source_height, float mask_width,
                                 float mask_height, float pad) {
        if (r.w <= 0.0f || r.h <= 0.0f ||
            color.a * alpha_ <= 1.0f / 512.0f ||
            source_width <= 0.0f || source_height <= 0.0f) {
            return;
        }
        const float sx = r.w / source_width;
        const float sy = r.h / source_height;
        const float x = r.x + offset_x - pad * sx;
        const float y = r.y + offset_y - pad * sy;
        const float x0 = (x + ox_) * scale_;
        const float y0 = (y + oy_) * scale_;
        const float x1 = (x + mask_width * sx + ox_) * scale_;
        const float y1 = (y + mask_height * sy + oy_) * scale_;
        if (clipped_out(x0, y0, x1, y1)) {
            return;
        }
        auto &p = emit(gfx::Kind::glyph, x0, y0, x1, y1);
        premul(p.color, color);
        p.uv = {0.0f, 0.0f, 1.0f, 1.0f};
        p.info[1] = shadow_tex;
    }

    void Painter::mask_shadow_buffer(float x0, float y0, float w, float h,
                                     gfx::TextureId tex, Rect uv,
                                     Color color, float offset_x,
                                     float offset_y, float blur,
                                     bool alpha_mask) {
        if (w <= 0.0f || h <= 0.0f ||
            color.a * alpha_ <= 1.0f / 512.0f) {
            return;
        }
        const float pad = blur + 2.0f;
        auto &p = emit(gfx::Kind::mask_shadow, x0 + offset_x - pad,
                       y0 + offset_y - pad,
                       x0 + offset_x + w + pad,
                       y0 + offset_y + h + pad);
        premul(p.color, color);
        p.uv = {uv.x, uv.y, uv.right(), uv.bottom()};
        p.radii = {pad, 0.0f, w, h};
        p.params[0] = blur;
        p.info[1] = tex;
        if (alpha_mask) {
            p.info[2] = gfx::flag_alpha_mask;
        }
    }

    void Painter::arc(Rect r, float thickness, float start, float sweep, Color color) {
        if (r.w <= 0 || r.h <= 0 || color.a * alpha_ <= 1.f / 512.f) {
            return;
        }
        const float x0 = (r.x + ox_) * scale_, y0 = (r.y + oy_) * scale_, x1 = (r.right() + ox_) * scale_, y1 = (r.bottom() + oy_) * scale_;
        if (clipped_out(x0, y0, x1, y1)) {
            return;
        }
        auto &p = emit(gfx::Kind::arc, x0, y0, x1, y1);
        premul(p.color, color);
        p.params[0] = thickness * scale_, p.params[1] = start, p.params[2] = sweep;
    }

    void Painter::wave(Rect r, float filled, float amplitude, float wavelength, float phase, Color color, Color rest, Pluck pluck) {
        float y = r.y + r.h / 2, h = amplitude + std::abs(pluck.lift) + r.h;
        const float x0 = (r.x + ox_) * scale_, y0 = (y + oy_ - h) * scale_, x1 = (r.right() + ox_) * scale_, y1 = (y + oy_ + h) * scale_;
        if (clipped_out(x0, y0, x1, y1)) {
            return;
        }
        auto &p = emit(gfx::Kind::wave, x0, y0, x1, y1);
        premul(p.color, color);
        premul(p.color2, rest);
        p.uv[0] = filled * scale_;
        p.params[0] = r.h * scale_, p.params[1] = amplitude * scale_, p.params[2] = wavelength * scale_, p.params[3] = phase;
        p.radii = {pluck.at * scale_, pluck.lift * scale_, std::max(pluck.spread, 1.f) * scale_, 0};
    }

    void Painter::glyphs(const text::Shaped &shaped, size_t first, size_t count,
                         float x, float baseline, const TextStyle &style) {
        const Color color = style.color;
        if (!atlas_ || count == 0 ||
            std::max({color.a, wipe_ ? wipe_->rest.a : 0.f,
                      style.has_shadow() ? style.shadow_color.a : 0.f}) *
                    alpha_ == 0) {
            return;
        }
        const float px = style.size * scale_;
        const float oversample =
            std::clamp(text_oversample_, 1.0f, 4.0f);
        const float raster_px = px * oversample;
        const float inv_oversample = 1.0f / oversample;
        const float bx = (x + ox_) * scale_, by = snap(baseline + oy_);
        const auto &c = clip_;
        if (zoom_ == 1.f && lifts_.empty() && (by - px * 1.6f >= c[3] || by + px * 0.8f <= c[1])) {
            return;
        }
        const bool subpixel = zoom_ == 1.f && px < 24.f;
        const uint32_t q = text::Atlas::quantize_size(raster_px);
        const int max_subpixel =
            std::max(0, static_cast<int>(std::lround(4.0f * oversample)) - 1);
        std::array<float, 4> fg_premul{};
        premul(fg_premul, color);
        std::array<float, 4> wipe_premul{};
        float wipe_x = 0.f, wipe_half = 0.f;
        const bool has_wipe = wipe_.has_value();
        if (has_wipe) {
            premul(wipe_premul, wipe_->rest);
            wipe_x = zx_ + ((wipe_->at + ox_) * scale_ - zx_) * zoom_;
            wipe_half = std::max(0.5f, wipe_->soft * scale_ * zoom_ * 0.5f);
        }
        auto &dest = deferring_ ? deferred_ : prims_;
        dest.reserve(dest.size() + count);
        const bool has_lifts = !lifts_.empty();
        size_t lift_idx = 0;
        uint32_t prev_cluster = 0;
        for (size_t i = 0; i < count; ++i) {
            const auto &g = shaped.glyphs[first + i];
            const std::uint8_t synthetic =
                fonts_.synthetic_style(g.face, style.features);
            const float pen = bx + g.x * px;
            if (zoom_ == 1.f && (pen + px * 2.5f < c[0] || pen - px * 1.5f > c[2])) {
                continue;
            }
            const float whole = std::floor(pen);
            const int sub =
                subpixel ? std::min(
                               max_subpixel,
                               static_cast<int>((pen - whole) * 4.f *
                                                oversample))
                         : 0;
            const auto &e =
                atlas_->glyph_q(g.face, g.gid, q, sub, synthetic);
            if (!e.w) {
                continue;
            }
            float x0 = whole + e.left * inv_oversample;
            float y0 = (g.y == 0.f ? by : by - std::round(g.y * px)) -
                       e.top * inv_oversample;
            float gw = e.w * inv_oversample;
            float gh = e.h * inv_oversample;
            if (has_lifts) {
                if (g.cluster < prev_cluster) {
                    lift_idx = static_cast<size_t>(std::ranges::upper_bound(lifts_, g.cluster, {}, &Lift::from) - lifts_.begin());
                } else {
                    while (lift_idx < lifts_.size() && lifts_[lift_idx].from <= g.cluster) {
                        ++lift_idx;
                    }
                }
                prev_cluster = g.cluster;
                if (lift_idx > 0) {
                    const auto &l = lifts_[lift_idx - 1];
                    y0 -= l.dy * scale_;
                    if (float swell = l.scale; swell != 1.f) {
                        // The glyph keeps its raster and swells about its centre and the baseline.
                        const float raw_gw = gw;
                        gw *= swell, gh *= swell;
                        x0 += (raw_gw - gw) * 0.5f,
                        y0 = by + (y0 - by) * swell;
                    }
                }
            }
            const float zx0 = zoom_ == 1.f ? x0 : zx_ + (x0 - zx_) * zoom_;
            const float zy0 = zoom_ == 1.f ? y0 : zy_ + (y0 - zy_) * zoom_;
            const float zw = gw * zoom_, zh = gh * zoom_;
            if (clipped_out(zx0, zy0, zx0 + zw, zy0 + zh, e.color ? 1.f : 0.f)) {
                continue;
            }
            if (style.has_shadow()) {
                const float offset_x =
                    style.shadow_offset_x * scale_ * zoom_;
                const float offset_y =
                    style.shadow_offset_y * scale_ * zoom_;
                const float blur_px =
                    style.shadow_blur * scale_ * zoom_;
                const bool preblurred = !e.color && blur_px > 0.0f;
                if (preblurred) {
                    // Shadows are low-frequency. Rasterizing/blurring them at
                    // the text oversample size makes a 4x shadow cost 16x the
                    // pixels (and turns every glyph into a large CPU blur while
                    // a font-size slider moves). Keep the main glyph at its
                    // oversampled quality, but generate the mask at target
                    // resolution and without a subpixel phase: the blur hides
                    // that phase, and the shadow atlas no longer thrashes on
                    // every movement.
                    const uint32_t shadow_q =
                        text::Atlas::quantize_size(px);
                    const text::AtlasEntry shadow_entry =
                        atlas_->glyph_shadow(g.face, g.gid, shadow_q, 0,
                                             blur_px, synthetic);
                    if (shadow_entry.w != 0) {
                        const float pad =
                            (shadow_entry.w - e.w * inv_oversample) * 0.5f *
                            zoom_;
                        auto &sp = dest.emplace_back();
                        sp.rect = {zx0 + offset_x - pad,
                                   zy0 + offset_y - pad,
                                   shadow_entry.w * zoom_,
                                   shadow_entry.h * zoom_};
                        sp.clip = clip_;
                        premul(sp.color, style.shadow_color);
                        const float sinv = atlas_->shadow_inv_size();
                        sp.uv = {shadow_entry.x * sinv,
                                 shadow_entry.y * sinv,
                                 (shadow_entry.x + shadow_entry.w) * sinv,
                                 (shadow_entry.y + shadow_entry.h) * sinv};
                        sp.info[0] =
                            static_cast<std::uint32_t>(gfx::Kind::glyph);
                        sp.info[1] = atlas_->shadow_texture();
                        // The shadow mask is already at target resolution and
                        // pre-blurred; one sample is enough.
                        sp.radii[0] = 1.0f;
                    }
                } else {
                    const bool color_glyph = e.color;
                    const float shadow_inv =
                        color_glyph ? atlas_->color_inv_size()
                                    : atlas_->inv_size();
                    const gfx::TextureId shadow_texture =
                        color_glyph ? atlas_->color_texture()
                                    : atlas_->texture();
                    const Rect shadow_uv{
                        e.x * shadow_inv, e.y * shadow_inv,
                        (e.x + e.w) * shadow_inv,
                        (e.y + e.h) * shadow_inv};
                    mask_shadow_buffer(
                        zx0, zy0, zw, zh, shadow_texture, shadow_uv,
                        style.shadow_color, offset_x, offset_y,
                        blur_px, color_glyph);
                }
            }
            if (e.color) {
                // Emoji keep their own colours and take only the text's alpha, unless they are a silhouette.
                auto &p = dest.emplace_back();
                p.rect = {zx0, zy0, zw, zh};
                p.clip = clip_;
                premul(p.color, style.silhouette ? color : Color{1, 1, 1, color.a});
                const float cinv = atlas_->color_inv_size();
                p.uv = {e.x * cinv, e.y * cinv, (e.x + e.w) * cinv, (e.y + e.h) * cinv};
                p.info[0] = static_cast<uint32_t>(gfx::Kind::image);
                p.info[1] = atlas_->color_texture();
                continue;
            }
            const float inv = atlas_->inv_size();
            auto &p = dest.emplace_back();
            p.rect = {zx0, zy0, zw, zh};
            p.clip = clip_;
            p.uv = {e.x * inv, e.y * inv, (e.x + e.w) * inv, (e.y + e.h) * inv};
            p.color = fg_premul;
            p.info[0] = static_cast<uint32_t>(gfx::Kind::glyph);
            p.info[1] = atlas_->texture();
            // Tell the fragment shader how many source texels one output
            // pixel spans, so 3x/4x can average the full footprint.
            p.radii[0] = oversample;
            if (has_wipe) {
                p.color2 = wipe_premul;
                p.params[0] = wipe_x;
                p.params[1] = wipe_half;
                p.info[2] = gfx::flag_gradient;
            }
        }
    }

    void Painter::note(std::string_view s, float x, float baseline, float width, const TextStyle &style, bool ellipsized) {
        const float a = ascent(style);
        note(s, {x, baseline - a, width, a + descent(style)}, std::max(style.color.a, wipe_ ? wipe_->rest.a : 0.f) * alpha_, ellipsized, false);
    }

    void Painter::note(std::string_view s, Rect box, float alpha, bool ellipsized, bool icon) {
        if (s.empty() || alpha <= 0) {
            return;
        }
        // As drawn: zoomed about its centre, then cut by the clip.
        const float cx = zx_ / scale_ - ox_, cy = zy_ / scale_ - oy_;
        const float x0 = cx + (box.x - cx) * zoom_, y0 = cy + (box.y - cy) * zoom_;
        const float x1 = x0 + box.w * zoom_, y1 = y0 + box.h * zoom_;
        const auto &c = clip_;
        const float left = std::max(x0, c[0] / scale_ - ox_), top = std::max(y0, c[1] / scale_ - oy_);
        const float right = std::min(x1, c[2] / scale_ - ox_), bottom = std::min(y1, c[3] / scale_ - oy_);
        if (right <= left || bottom <= top) {
            return;
        }
        const bool clipped = right - left < (x1 - x0) - 0.75f || bottom - top < (y1 - y0) - 0.75f;
        runs_.push_back({std::string(s), {left, top, right - left, bottom - top}, alpha, ellipsized || clipped, icon});
    }

    float Painter::text_shaped(float x, float baseline, std::string_view s, const text::Shaped &shaped, const TextStyle &style, float max_width) {
        float width = shaped.width * style.size;
        if (width <= max_width) {
            glyphs(shaped, 0, shaped.glyphs.size(), x, baseline, style);
            if (recording_) {
                note(s, x, baseline, width, style, false);
            }
            return width;
        }
        // Keep whole clusters that fit before the ellipsis.
        const auto &dots = shaper_.shape(
            "…",
            style.features & (text::medium | text::semibold | text::lyrics),
            resolved_face(style), letter_spacing_em(style));
        float limit = (max_width - dots.width * style.size) / style.size;
        size_t n = 0;
        while (n < shaped.glyphs.size()) {
            float end = n + 1 < shaped.glyphs.size() ? shaped.glyphs[n + 1].x : shaped.width;
            if (end > limit) {
                break;
            }
            ++n;
        }
        // A cluster may span several glyphs (marks); cut at its first glyph.
        while (n > 0 && n < shaped.glyphs.size() && shaped.glyphs[n].cluster == shaped.glyphs[n - 1].cluster) {
            --n;
        }
        float cut = n < shaped.glyphs.size() ? shaped.glyphs[n].x : shaped.width;
        glyphs(shaped, 0, n, x, baseline, style);
        glyphs(dots, 0, dots.glyphs.size(), x + cut * style.size, baseline, style);
        if (recording_) {
            note(s, x, baseline, (cut + dots.width) * style.size, style, true);
        }
        return (cut + dots.width) * style.size;
    }

    float Painter::text(float x, float baseline, std::string_view s, const TextStyle &style, float max_width) {
        if (s.empty() || max_width <= 0.f) {
            return 0.f;
        }
        if (!recording_ && zoom_ == 1.f && lifts_.empty()) {
            const float px = style.size * scale_;
            const float by = snap(baseline + oy_);
            const auto &c = clip_;
            if (by - px * 1.6f >= c[3] || by + px * 0.8f <= c[1]) {
                return 0.f;
            }
            if (std::max(style.color.a, wipe_ ? wipe_->rest.a : 0.f) * alpha_ == 0.f) {
                return 0.f;
            }
        }
        return text_shaped(
            x, baseline, s,
            shaper_.shape(s, style.features, resolved_face(style),
                          letter_spacing_em(style)),
            style, max_width);
    }

    void Painter::text_decorations(float x0, float x1, float baseline,
                                   const TextStyle &style, bool underline,
                                   bool strikethrough, bool overline,
                                   std::uint16_t face_index) {
        if (x0 == x1 || (!underline && !strikethrough && !overline)) {
            return;
        }
        const float left = std::min(x0, x1);
        const float width = std::abs(x1 - x0);
        const float base_thickness =
            std::max(1.0f, 1.0f / std::max(1.0f, scale_));
        float underline_y = baseline + descent(style) * 0.45f;
        float underline_thickness = base_thickness;
        float strike_y = baseline - style.size * (6.0f / 21.0f);
        float strike_thickness = base_thickness;
        float overline_y = baseline - ascent(style);
        float overline_thickness = base_thickness;
        if (face_index == text::no_face) {
            face_index = style.face;
        }
        if (face_index == text::no_face && !style.family.empty()) {
            face_index = fonts_.family_face(style.family, style.features);
        }
        if (face_index == text::no_face) {
            face_index = fonts_.face_for(U'H', style.features, false);
        }
        if (face_index != text::no_face) {
            text::Face &font_face = fonts_.face(face_index);
            FT_Face metrics = font_face.ft;
            const float upem =
                font_face.upem > 0.0f ? font_face.upem : 1000.0f;
            const float scale = style.size / upem;
            if (metrics != nullptr) {
                if (metrics->underline_thickness > 0) {
                    underline_y =
                        baseline -
                        static_cast<float>(metrics->underline_position) *
                            scale;
                    underline_thickness = std::max(
                        1.0f,
                        static_cast<float>(metrics->underline_thickness) *
                            scale);
                    overline_thickness = underline_thickness;
                }
                if (metrics->ascender > 0) {
                    overline_y =
                        baseline -
                        static_cast<float>(metrics->ascender) * scale;
                }
            }
            if (font_face.hb != nullptr) {
                hb_position_t strike_offset = 0;
                hb_position_t strike_size = 0;
                if (hb_ot_metrics_get_position(
                        font_face.hb, HB_OT_METRICS_TAG_STRIKEOUT_OFFSET,
                        &strike_offset) &&
                    hb_ot_metrics_get_position(
                        font_face.hb, HB_OT_METRICS_TAG_STRIKEOUT_SIZE,
                        &strike_size) &&
                    strike_size > 0) {
                    strike_y =
                        baseline -
                        static_cast<float>(strike_offset) * scale;
                    strike_thickness = std::max(
                        1.0f, static_cast<float>(strike_size) * scale);
                }
            }
        }
        if (style.decoration_thickness > 0.0f) {
            const float thickness = style.decoration_thickness;
            underline_thickness = thickness;
            strike_thickness = thickness;
            overline_thickness = thickness;
        }
        const Color decoration_color =
            style.decoration_color.a > 0.0f ? style.decoration_color
                                           : style.color;
        const auto line = [&](float y, float thickness) {
            rect({left, y, width, thickness}, decoration_color);
        };
        const auto underline_solid = [&](float y, float thickness) {
            line(y, thickness);
        };
        const auto underline_dashed = [&](float y, float thickness) {
            const float dash = std::max(4.0f, thickness * 4.0f);
            const float gap = std::max(2.0f, thickness * 2.0f);
            for (float x = left; x < left + width; x += dash + gap) {
                rect({x, y, std::min(dash, left + width - x), thickness},
                     decoration_color);
            }
        };
        const auto underline_dotted = [&](float y, float thickness) {
            const float gap = std::max(1.0f, thickness * 1.5f);
            for (float x = left; x < left + width; x += thickness + gap) {
                rect({x, y, thickness, thickness}, decoration_color,
                     thickness * 0.5f);
            }
        };
        const auto underline_curly = [&](float y, float thickness) {
            const float amplitude =
                std::max(thickness, style.size * 0.06f);
            const float wavelength =
                std::max(thickness * 6.0f, style.size * 0.35f);
            wave({left, y, width, thickness}, width, amplitude, wavelength,
                 0.0f, decoration_color, decoration_color);
        };
        if (underline) {
            switch (style.underline_style) {
                case TextUnderlineStyle::double_line:
                    underline_solid(underline_y, underline_thickness);
                    underline_solid(underline_y + underline_thickness * 2.0f,
                                    underline_thickness);
                    break;
                case TextUnderlineStyle::curly:
                    underline_curly(underline_y, underline_thickness);
                    break;
                case TextUnderlineStyle::dotted:
                    underline_dotted(underline_y, underline_thickness);
                    break;
                case TextUnderlineStyle::dashed:
                    underline_dashed(underline_y, underline_thickness);
                    break;
                case TextUnderlineStyle::single:
                default:
                    underline_solid(underline_y, underline_thickness);
                    break;
            }
        }
        if (strikethrough) {
            line(strike_y, strike_thickness);
        }
        if (overline) {
            line(overline_y, overline_thickness);
        }
    }

    float Painter::text_in_shaped(Rect r, std::string_view s, const text::Shaped &shaped, const TextStyle &style, Align align) {
        float x = r.x;
        float max_w = r.w;
        if (align != Align::left) {
            const float measured = shaped.width * style.size;
            if (measured <= r.w) {
                x += align == Align::center ? (r.w - measured) / 2 : r.w - measured;
                max_w = measured + 0.5f;
            }
        }
        const float a = line_ascent(style), d = line_descent(style);
        return text_shaped(x, r.y + (r.h - a - d) / 2 + a, s, shaped, style, max_w);
    }

    float Painter::text_in(Rect r, std::string_view s, const TextStyle &style, Align align) {
        if (s.empty() || r.w <= 0.f) {
            return 0.f;
        }
        if (!recording_ && zoom_ == 1.f && lifts_.empty()) {
            const float px = style.size * scale_;
            const float a = line_ascent(style), d = line_descent(style);
            const float by = snap(r.y + (r.h - a - d) / 2 + a + oy_);
            const auto &c = clip_;
            if (by - px * 1.6f >= c[3] || by + px * 0.8f <= c[1]) {
                return 0.f;
            }
            if (std::max(style.color.a, wipe_ ? wipe_->rest.a : 0.f) * alpha_ == 0.f) {
                return 0.f;
            }
        }
        return text_in_shaped(
            r, s,
            shaper_.shape(s, style.features, resolved_face(style),
                          letter_spacing_em(style)),
            style, align);
    }

    float Painter::measure(std::string_view s, const TextStyle &style) {
        return shaper_.shape(s, style.features, resolved_face(style),
                             letter_spacing_em(style))
                   .width *
               style.size;
    }

    void Painter::push_clip(Rect r) {
        clips_.push_back(clip_);
        clip_ = {std::max(clip_[0], snap(r.x + ox_)), std::max(clip_[1], snap(r.y + oy_)), std::min(clip_[2], snap(r.right() + ox_)), std::min(clip_[3], snap(r.bottom() + oy_))};
    }

    void Painter::pop_clip() {
        clip_ = clips_.back();
        clips_.pop_back();
    }

    void Painter::push_state() {
        states_.push_back(PaintState{clip_, clips_, alpha_});
    }

    bool Painter::pop_state() {
        if (states_.empty()) {
            return false;
        }
        clip_ = states_.back().clip;
        clips_ = std::move(states_.back().clips);
        alpha_ = states_.back().alpha;
        states_.pop_back();
        return true;
    }

    std::size_t Painter::clip_depth() const {
        return clips_.size();
    }

    // Line breaking at spaces and around CJK characters, from a single shaping pass. The lines point into s.
    void Painter::wrap_into(std::vector<std::string_view> &out, std::string_view s, float size, float width, uint8_t features,
                            bool balanced, uint16_t face, float letter_spacing) {
        const text::Shaped &sh = shaper_.shape(
            s, features, face,
            size > 0.0f ? letter_spacing / size : 0.0f);
        if (sh.width * size <= width || sh.glyphs.size() < 2) {
            out.push_back(s);
            return;
        }
        const std::vector<char> brks = line_break_opportunities(s);
        auto emit = [&](size_t from, size_t to) {
            if (to <= from || from >= s.size()) {
                return;
            }
            std::string_view v = s.substr(from, std::min(to, s.size()) - from);
            while (v.ends_with(' ')) {
                v.remove_suffix(1);
            }
            while (v.starts_with(' ')) {
                v.remove_prefix(1);
            }
            if (!v.empty()) {
                out.push_back(v);
            }
        };
        const auto &g = sh.glyphs;
        auto is_space_glyph = [&](size_t idx) {
            const uint32_t cb = g[idx].cluster;
            return cb < s.size() && s[cb] == ' ';
        };
        auto span_width = [&](size_t a, size_t b) {
            while (a < b && is_space_glyph(a)) {
                ++a;
            }
            while (b > a && is_space_glyph(b - 1)) {
                --b;
            }
            return a < b ? ((b < g.size() ? g[b].x : sh.width) - g[a].x) * size : 0.f;
        };

        bool monotonic = true;
        for (size_t i = 1; i < g.size(); ++i) {
            if (g[i].cluster < g[i - 1].cluster) {
                monotonic = false;
                break;
            }
        }
        if (!monotonic) {
            // HarfBuzz emits RTL runs in visual order (descending clusters); wrap in logical byte order so lines aren't dropped.
            struct Cluster {
                uint32_t byte;
                float width;
            };
            std::vector<Cluster> clusters;
            clusters.reserve(g.size());
            for (size_t i = 0; i < g.size();) {
                size_t next = i + 1;
                while (next < g.size() && g[next].cluster == g[i].cluster) {
                    ++next;
                }
                const float right = next < g.size() ? g[next].x : sh.width;
                clusters.push_back({g[i].cluster, (right - g[i].x) * size});
                i = next;
            }
            std::ranges::sort(clusters, {}, &Cluster::byte);
            size_t start = 0, candidate = 0;
            float used = 0.f;
            for (size_t i = 0; i < clusters.size(); ++i) {
                if (i > 0) {
                    const uint32_t c = clusters[i].byte;
                    if (allowed_break_after(brks, c)) {
                        candidate = i;
                    }
                }
                used += clusters[i].width;
                if (i > start && used > width && candidate > start) {
                    emit(start == 0 ? 0 : clusters[start].byte, clusters[candidate].byte);
                    while (start < candidate) {
                        used -= clusters[start++].width;
                    }
                }
            }
            emit(start == 0 ? 0 : clusters[start].byte, s.size());
            return;
        }

        std::inplace_vector<size_t, 256> cands;
        bool can_balance = balanced && width > 0.f;
        if (can_balance) {
            cands.push_back(0);
        }

        const size_t base_out = out.size();
        size_t start = 0, candidate = 0;
        uint32_t prev_cluster = g[0].cluster;
        for (size_t i = 1; i < g.size(); ++i) {
            const uint32_t c = g[i].cluster;
            if (c != prev_cluster) {
                if (allowed_break_after(brks, c)) {
                    candidate = i;
                    if (can_balance) {
                        if (span_width(cands.back(), i) <= 0.f) {
                            cands.back() = i;
                        } else if (cands.size() < cands.capacity() - 1) {
                            cands.push_back(i);
                        } else {
                            can_balance = false;
                        }
                    }
                }
                prev_cluster = c;
            }
            float end = (i + 1 < g.size() ? g[i + 1].x : sh.width) - g[start].x;
            if (end * size > width && candidate > start) {
                emit(g[start].cluster, g[candidate].cluster);
                start = candidate;
            }
        }
        emit(g[start].cluster, s.size());

        const size_t line_count = out.size() - base_out;
        if (can_balance && line_count >= 2 && line_count <= 4) {
            if (span_width(cands.back(), g.size()) <= 0.f) {
                cands.back() = g.size();
            } else {
                cands.push_back(g.size());
            }
            const size_t m = cands.size() - 1;
            if (m >= line_count) {
                constexpr float inf = std::numeric_limits<float>::infinity();
                std::array<std::array<float, 256>, 5> dp;
                std::array<std::array<uint16_t, 256>, 5> prev;
                for (size_t l = 0; l <= line_count; ++l) {
                    std::fill_n(dp[l].begin(), m + 1, inf);
                }
                dp[0][0] = 0.f;
                const float avg = span_width(cands.front(), cands.back()) / static_cast<float>(line_count);
                for (size_t l = 1; l <= line_count; ++l) {
                    const float target = avg * (1.f + 0.01f * (0.5f * static_cast<float>(line_count - 1) - static_cast<float>(l - 1)));
                    const size_t max_q = m - (line_count - l);
                    for (size_t q = l; q <= max_q; ++q) {
                        for (size_t p = q; p-- > l - 1;) {
                            const float w = span_width(cands[p], cands[q]);
                            if (q > p + 1 && w > width + 1e-3f) {
                                break;
                            }
                            if (dp[l - 1][p] < inf) {
                                const float d = w - target;
                                const float cost = dp[l - 1][p] + d * d;
                                if (cost < dp[l][q]) {
                                    dp[l][q] = cost;
                                    prev[l][q] = static_cast<uint16_t>(p);
                                }
                            }
                        }
                    }
                }
                if (dp[line_count][m] < inf) {
                    std::array<size_t, 5> idx{};
                    idx[line_count] = m;
                    for (size_t l = line_count; l > 0; --l) {
                        idx[l - 1] = prev[l][idx[l]];
                    }
                    out.resize(base_out);
                    for (size_t l = 0; l < line_count; ++l) {
                        const size_t a = cands[idx[l]], b = cands[idx[l + 1]];
                        emit(a < g.size() ? g[a].cluster : s.size(), b < g.size() ? g[b].cluster : s.size());
                    }
                }
            }
        }
    }

    void Painter::wrap_lines_into(std::vector<std::string_view> &out, std::string_view s, float size, float width,
                                  uint8_t features, bool balanced, uint16_t face,
                                  float letter_spacing) {
        out.clear();
        for (auto part : std::views::split(s, '\n')) {
            wrap_into(out, std::string_view(part.begin(), part.end()), size,
                      width, features, balanced, face, letter_spacing);
        }
    }

    std::vector<std::string_view> Painter::wrap_lines(std::string_view s, float size, float width, uint8_t features,
                                                      bool balanced, uint16_t face,
                                                      float letter_spacing) {
        std::vector<std::string_view> out;
        wrap_lines_into(out, s, size, width, features, balanced, face,
                        letter_spacing);
        return out;
    }

} // namespace libliui::ui
