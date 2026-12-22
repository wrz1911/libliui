// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "gfx/renderer.hpp"
#include "text/atlas.hpp"
#include "text/shaper.hpp"
#include "ui/types.hpp"

namespace libliui::ui {

    enum class Align : uint8_t {
        left,
        center,
        right
    };

    // A local displacement of a progress string, in logical pixels.
    struct Pluck {
        float at = 0, lift = 0, spread = 1;
    };

    // A sheen band in window coordinates (logical pixels), projected along unit axis (dx, dy).
    struct Shimmer {
        float dx = 1, dy = 0, at = 0, half_width = 1;
    };

    // Turns logical-pixel drawing calls into renderer primitives in buffer pixels. Rectangle edges and text
    // baselines snap to whole buffer pixels so edges stay sharp at fractional scales.
    class Painter {
    public:
        Painter(text::Atlas &atlas, text::Shaper &shaper, text::Fonts &fonts)
        : atlas_(&atlas),
          shaper_(shaper),
          fonts_(fonts) {}
        Painter(text::Shaper &shaper, text::Fonts &fonts)
        : shaper_(shaper),
          fonts_(fonts) {}

        void begin(float scale, float origin_x, float origin_y);
        // Called between UI frames. Retry if rasterizing the scene replaces a glyph atlas.
        gfx::Readback render_offscreen(gfx::Renderer &renderer, uint32_t width, uint32_t height, float scale, std::function_ref<void(Painter &)> paint);
        // Captures primitives for a low-res sub-pass without disturbing the current frame.
        void capture(std::vector<gfx::Prim> &dest, float scale, std::function_ref<void(Painter &)> paint);
        // Creates an empty sub-painter with the same text/font resources, used
        // by Canvas Core offscreen layers. Coordinates start at the layer
        // origin; Canvas state is not inherited.
        std::unique_ptr<Painter> make_capture(float scale, float origin_x = 0.0f,
                                              float origin_y = 0.0f) const;
        std::span<const gfx::Prim> prims() const {
            return prims_;
        }
        // Optional observation hook for owner-declared draw scopes. Bounds are
        // in Painter window-logical coordinates (before the Canvas transform).
        using DrawObserver =
            std::function<void(std::uint32_t kind, Rect bounds)>;
        void set_draw_observer(DrawObserver observer) {
            draw_observer_ = std::move(observer);
        }
        float scale() const {
            return scale_;
        }

        void set_text_oversample(float factor) {
            text_oversample_ = std::clamp(factor, 1.0f, 4.0f);
        }
        float text_oversample() const { return text_oversample_; }

        void rect(Rect r, Color fill, float radius = 0);
        void rect(Rect r, Color fill, float radius, Color border, float border_width, float angle = 0);
        void rect(Rect r, Color fill, const std::array<float, 4> &radii);
        // One-physical-pixel rule: horizontal when r.w >= r.h, otherwise vertical,
        // centred in r's thickness. Works at fractional display scales.
        void hairline(Rect r, Color color);
        void gradient(Rect r, Color top, Color bottom, float radius = 0, float angle = 0);
        void hgradient(Rect r, Color left, Color right, float radius = 0);
        void shimmer(Rect r, Color base, Color highlight, float radius, Shimmer band);
        void shadow(Rect r, float radius, float blur, Color color, bool cutout = false, std::optional<Rect> hole = std::nullopt, float angle = 0);
        // Pre-blurred alpha-mask shadow for a texture; the caller draws the
        // texture itself. source_width/source_height describe the original
        // texture; mask_width/mask_height/pad describe the blurred R8 copy.
        void texture_shadow(Rect r, gfx::TextureId shadow_tex, Color color,
                            float offset_x, float offset_y,
                            float source_width, float source_height,
                            float mask_width, float mask_height,
                            float pad);
        // uv selects the part of the texture that fills r. dither breaks 8-bit banding on smooth low-res layers.
        void image(Rect r, gfx::TextureId tex, float radius,
                   Color tint = {1, 1, 1, 1}, Rect uv = {0, 0, 1, 1},
                   bool dither = false, float angle = 0,
                   bool alpha_mask = false, std::uint32_t blend_mode = 0,
                   std::uint32_t color_space = 0);
        // Mask alpha times a linear gradient. Gradient points are logical
        // coordinates in the Painter's window space.
        void mask_gradient(Rect r, gfx::TextureId mask, Color start, Color end,
                           float x0, float y0, float x1, float y1,
                           std::uint32_t blend_mode = 0);
        // Mask alpha times a multi-stop linear gradient LUT.
        void mask_gradient_lut(Rect r, gfx::TextureId mask,
                               gfx::TextureId gradient, float x0, float y0,
                               float x1, float y1,
                               std::uint32_t blend_mode = 0);
        // Mask alpha times a radial gradient evaluated in path-local space.
        // cx/cy are window-space center coordinates; radius is local. The
        // inverse map converts buffer-space deltas back to local deltas.
        void mask_radial_gradient(Rect r, gfx::TextureId mask, Color start,
                                  Color end, float cx, float cy, float radius,
                                  float inv_xx, float inv_xy, float inv_yx,
                                  float inv_yy,
                                  std::uint32_t blend_mode = 0);
        // Mask alpha times a multi-stop radial gradient LUT.
        void mask_radial_gradient_lut(
            Rect r, gfx::TextureId mask, gfx::TextureId gradient, float cx,
            float cy, float radius, float inv_xx, float inv_xy, float inv_yx,
            float inv_yy, std::uint32_t blend_mode = 0);
        // Mask alpha times a conic gradient. The center is window-space and
        // start_angle is in path-local radians clockwise from +x.
        void mask_conic_gradient(Rect r, gfx::TextureId mask, Color start,
                                 Color end, float cx, float cy,
                                 float start_angle, float inv_xx,
                                 float inv_xy, float inv_yx, float inv_yy,
                                 std::uint32_t blend_mode = 0);
        // Mask alpha times a multi-stop conic gradient LUT.
        void mask_conic_gradient_lut(
            Rect r, gfx::TextureId mask, gfx::TextureId gradient, float cx,
            float cy, float start_angle, float inv_xx, float inv_xy,
            float inv_yx, float inv_yy, std::uint32_t blend_mode = 0);
        // Mask alpha times an image placed in path-local space. origin_x/y is
        // the window-space position of path-local (0,0); the inverse map
        // converts buffer deltas to local deltas.
        void mask_image(Rect r, gfx::TextureId mask, gfx::TextureId image,
                        Color tint, float image_x0, float image_y0,
                        float image_x1, float image_y1, float origin_x,
                        float origin_y, float inv_xx, float inv_xy,
                        float inv_yx, float inv_yy,
                        std::uint32_t blend_mode = 0,
                        std::uint32_t image_color_space = 0,
                        bool tile = false, bool tile_x = false,
                        bool tile_y = false);
        // Mask alpha times a CanvasPattern-like Image: the image is anchored
        // at the Canvas origin and uses an independent transform (translation
        // tx/ty in logical units, inverse linear map in buffer units).
        void mask_pattern(Rect r, gfx::TextureId mask, gfx::TextureId image,
                          Color tint, float image_width, float image_height,
                          float tx, float ty, float inv_xx, float inv_xy,
                          float inv_yx, float inv_yy,
                          std::uint32_t blend_mode,
                          std::uint32_t image_color_space,
                          std::uint32_t repeat);
        // Composites an offscreen layer through a path mask. Both rects are
        // window logical coordinates; their intersection behavior is handled by
        // the shader's mask coverage and the layer primitive's coverage.
        void masked_layer(Rect layer, gfx::TextureId layer_texture,
                          gfx::TextureId mask_texture, Rect mask, Color tint,
                          std::uint32_t blend_mode = 0,
                          std::uint32_t color_space = 4u);
        // Offscreen layer composite with optional blur (logical pixels) and
        // optional path mask. mask_texture == 0 means no mask.
        void filtered_layer(Rect layer, gfx::TextureId layer_texture,
                            gfx::TextureId mask_texture, Rect mask, Color tint,
                            float blur, std::uint32_t blend_mode = 0,
                            std::uint32_t color_space = 4u);
        void icon(std::string_view name, Rect r, Color color);
        // Arc inscribed in r; angles in radians, clockwise from 12 o'clock.
        void arc(Rect r, float thickness, float start, float sweep, Color color);
        // One progress stroke in r: a tapered sine in the played part and a flat tail. phase is in radians.
        void wave(Rect r, float filled, float amplitude, float wavelength, float phase, Color color, Color rest, Pluck pluck = {});

        // Draws one line with its baseline at y, ellipsized to max_width. Returns the drawn width.
        float text(float x, float baseline, std::string_view s, const TextStyle &style, float max_width = std::numeric_limits<float>::infinity());
        // Draws decoration lines over the logical span [x0, x1].
        void text_decorations(float x0, float x1, float baseline,
                              const TextStyle &style, bool underline,
                              bool strikethrough, bool overline,
                              std::uint16_t face = text::no_face);
        // Draws one already-shaped line with its baseline at y, ellipsized to max_width.
        float text_shaped(float x, float baseline, std::string_view s, const text::Shaped &shaped, const TextStyle &style,
                          float max_width = std::numeric_limits<float>::infinity());
        // Draws a glyph range of an already-shaped line at the same pen origin.
        void glyphs_range(const text::Shaped &shaped, std::size_t first,
                          std::size_t count, float x, float baseline,
                          const TextStyle &style) {
            glyphs(shaped, first, count, x, baseline, style);
        }
        // Draws text vertically centred in r, aligned horizontally within it.
        float text_in(Rect r, std::string_view s, const TextStyle &style, Align align = Align::left);
        float text_in_shaped(Rect r, std::string_view s, const text::Shaped &shaped, const TextStyle &style, Align align = Align::left);
        float measure(std::string_view s, const TextStyle &style);
        // Display text wraps at word and CJK boundaries; returned views borrow s. features: as in the style it is
        // drawn with, since a heavier weight is wider.
        void wrap_into(std::vector<std::string_view> &out, std::string_view s, float size, float width, uint8_t features = 0,
                       bool balanced = false, uint16_t face = text::no_face,
                       float letter_spacing = 0.0f);
        void wrap_into(std::vector<std::string_view> &out, std::string_view s, const TextStyle &style, float width,
                       bool balanced = false) {
            wrap_into(out, s, style.size, width, style.features, balanced,
                      resolved_face(style), style.letter_spacing);
        }
        // Explicit line breaks and blank lines stay.
        void wrap_lines_into(std::vector<std::string_view> &out, std::string_view s, float size, float width, uint8_t features = 0,
                             bool balanced = false, uint16_t face = text::no_face,
                             float letter_spacing = 0.0f);
        void wrap_lines_into(std::vector<std::string_view> &out, std::string_view s, const TextStyle &style, float width,
                             bool balanced = false) {
            wrap_lines_into(out, s, style.size, width, style.features, balanced,
                            resolved_face(style), style.letter_spacing);
        }
        std::vector<std::string_view> wrap_lines(std::string_view s, float size, float width, uint8_t features = 0,
                                                 bool balanced = false, uint16_t face = text::no_face,
                                                 float letter_spacing = 0.0f);
        std::vector<std::string_view> wrap_lines(std::string_view s, const TextStyle &style, float width,
                                                 bool balanced = false) {
            return wrap_lines(s, style.size, width, style.features, balanced,
                              resolved_face(style), style.letter_spacing);
        }
        uint16_t resolved_face(const TextStyle &style) {
            if (style.face != text::no_face) {
                return style.face;
            }
            if (!style.family.empty()) {
                const uint16_t face =
                    fonts_.family_face(style.family, style.features);
                if (face != text::no_face) {
                    return face;
                }
            }
            return text::no_face;
        }
        float letter_spacing_em(const TextStyle &style) const {
            return style.size > 0.0f
                       ? style.letter_spacing / style.size
                       : 0.0f;
        }
        const text::Shaped &shape(std::string_view s, const TextStyle &style) {
            return shaper_.shape(s, style.features, resolved_face(style),
                                 letter_spacing_em(style));
        }
        text::Shaped shape_directed(std::string_view s, const TextStyle &style,
                                    bool rtl) {
            return shaper_.shape_directed(s, style.features,
                                          resolved_face(style), rtl,
                                          letter_spacing_em(style));
        }
        text::Fonts &fonts() {
            return fonts_;
        }
        uint16_t preview_face(const std::string &path, int index) {
            return fonts_.preview_face(path, index);
        }
        float ascent(float size) {
            return fonts_.face(0).ascender * size;
        }
        float descent(float size) {
            return fonts_.face(0).descender * size;
        }
        float ascent(const TextStyle &style) {
            const uint16_t face = resolved_face(style);
            return (face == text::no_face ? fonts_.face(0)
                                          : fonts_.face(face))
                       .ascender *
                   style.size;
        }
        float descent(const TextStyle &style) {
            const uint16_t face = resolved_face(style);
            return (face == text::no_face ? fonts_.face(0)
                                          : fonts_.face(face))
                       .descender *
                   style.size;
        }
        float line_height(const TextStyle &style) {
            return std::max(ascent(style) + descent(style),
                            style.line_height);
        }
        float line_ascent(const TextStyle &style) {
            const float base = ascent(style) + descent(style);
            const float height = std::max(base, style.line_height);
            return ascent(style) + (height - base) * 0.5f;
        }
        float line_descent(const TextStyle &style) {
            return line_height(style) - line_ascent(style);
        }

        // For tests: the text and icons drawn since begin(), where they landed and how much of them showed. Off unless
        // asked for.
        struct Run {
            std::string text; // an icon's name, for an icon
            Rect box;         // what the clip left of it, logical pixels
            float alpha = 1;  // as drawn, fades included
            bool cut = false; // ellipsized, or partly outside its clip
            bool icon = false;
        };
        void record(bool on) {
            recording_ = on;
        }
        std::span<const Run> runs() const {
            return runs_;
        }

        // Primitives drawn while deferring are held back until draw_deferred(), so they land above what is drawn in
        // between while their widgets still take input first (the title bar over the now-playing stage).
        void defer(bool on) {
            deferring_ = on;
        }
        void draw_deferred() {
            prims_.insert(prims_.end(), deferred_.begin(), deferred_.end());
            deferred_.clear();
        }

        // Where the next primitive goes, and moving the ones drawn since a mark above everything drawn after them: for
        // a floating layer laid out before what it covers, so that it takes input first, and painted over it.
        size_t mark() const {
            return prims_.size();
        }
        void raise(size_t from, size_t to) {
            std::rotate(prims_.begin() + static_cast<std::ptrdiff_t>(from), prims_.begin() + static_cast<std::ptrdiff_t>(to), prims_.end());
        }

        void push_clip(Rect r);
        void pop_clip();
        // Canvas Core state: save/restore clip and alpha. Canvas additionally
        // tracks its own affine transform.
        void push_state();
        bool pop_state();
        std::size_t clip_depth() const;
        // Multiplies the alpha of everything drawn afterwards (fades of popups and toasts).
        void set_alpha(float a) {
            alpha_ = a;
        }
        float alpha() const {
            return alpha_;
        }
        // Text drawn afterwards keeps its colour left of x = at and turns into `rest` right of it, blending across
        // `soft` px (the sung and unsung parts of a lyric line).
        void set_wipe(float at, float soft, Color rest) {
            wipe_ = Wipe{at, soft, rest};
        }
        void clear_wipe() {
            wipe_.reset();
        }
        // Text and icons drawn afterwards are scaled by s about (x, y), coordinates given to them and to set_wipe
        // included. They keep the raster of their unscaled size and skip pixel snapping, so text that resizes over a
        // few frames does not rasterize new glyphs every frame. 1 turns it off.
        void set_zoom(float s, float x = 0, float y = 0) {
            zoom_ = s, zx_ = (x + ox_) * scale_, zy_ = (y + oy_) * scale_;
        }
        // Glyphs of text drawn afterwards rise by the dy of the last entry whose byte offset in that text they have
        // reached (lyric words lifting as they are sung). Entries are in text order; the span must outlive the drawing.
        struct Lift {
            uint32_t from;
            float dy;
            float scale = 1; // and the glyph swells by this much about its own centre and the baseline
        };
        void set_lifts(std::span<const Lift> lifts) {
            lifts_ = lifts;
        }

    private:
        void premul(std::array<float, 4> &out, Color c) const;
        bool clipped_out(float x0, float y0, float x1, float y1, float pad = 1.f) const;
        bool clipped_out_rotated(float x0, float y0, float x1, float y1, float angle, float pad = 1.f) const;
        gfx::Prim &emit(gfx::Kind kind, float x0, float y0, float x1, float y1);
        void emit_gradient(Rect r, Color a, Color b, float radius, uint32_t flag, float angle = 0);
        gfx::Prim &emit_zoomed(gfx::Kind kind, float x0, float y0, float w, float h);
        float snap(float v) const;
        void glyphs(const text::Shaped &shaped, size_t first, size_t count,
                    float x, float baseline, const TextStyle &style);
        void mask_shadow_buffer(float x0, float y0, float w, float h,
                                gfx::TextureId tex, Rect uv, Color color,
                                float offset_x, float offset_y, float blur,
                                bool alpha_mask);
        void note(std::string_view s, float x, float baseline, float width, const TextStyle &style, bool ellipsized);
        // box: as given to the drawing call, before zoom and clipping.
        void note(std::string_view s, Rect box, float alpha, bool ellipsized, bool icon);

        text::Atlas *atlas_ = nullptr;
        text::Shaper &shaper_;
        text::Fonts &fonts_;
        std::array<float, 4> clip_{};
        float scale_ = 1, ox_ = 0, oy_ = 0, alpha_ = 1;
        float zoom_ = 1, zx_ = 0, zy_ = 0; // zx_, zy_ in buffer pixels
        float text_oversample_ = 1.0f;     // optional 1..4x glyph supersampling
        bool deferring_ = false;
        bool recording_ = false;
        std::vector<gfx::Prim> prims_, deferred_;
        DrawObserver draw_observer_;
        std::vector<std::array<float, 4>> clips_;
        struct PaintState {
            std::array<float, 4> clip;
            std::vector<std::array<float, 4>> clips;
            float alpha = 1.0f;
        };
        std::vector<PaintState> states_;
        struct Wipe {
            float at, soft;
            Color rest;
        };
        std::optional<Wipe> wipe_;
        std::span<const Lift> lifts_;
        std::vector<Run> runs_;
    };

} // namespace libliui::ui
