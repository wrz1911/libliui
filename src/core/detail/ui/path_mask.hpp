#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "geom/path.hpp"
#include "geom/stroke.hpp"
#include "geom/transform.hpp"
#include "gfx/renderer.hpp"

namespace libliui::ui {

    struct PathMaskTexture {
        gfx::TextureId texture = 0;
        double x = 0.0;
        double y = 0.0;
        double width = 0.0;
        double height = 0.0;
    };

    // Renderer-owned cache of antialiased path coverage masks. Fill masks use
    // GPU stencil-then-cover (4x MSAA) with a CPU fallback; stroke masks still
    // use the CPU distance-field rasterizer. Entries are keyed by authored
    // geometry content, so rebuilt Paths with identical commands share masks;
    // excess entries are evicted least-recently-used. The future owner of the
    // Path can still mutate it; a changed signature simply misses.
    class PathMaskCache {
    public:
        explicit PathMaskCache(gfx::Renderer &renderer);
        ~PathMaskCache();
        PathMaskCache(const PathMaskCache &) = delete;
        PathMaskCache &operator=(const PathMaskCache &) = delete;

        // On a miss, rasterizes at device scale and uploads a coverage texture
        // (white RGBA with alpha coverage) for tinted image composition.
        // Returns nullopt for an empty/invalid/huge path.
        std::optional<PathMaskTexture> get(const geom::Path &path,
                                            double scale,
                                            const geom::Affine &transform = {});
        std::optional<PathMaskTexture> get_stroke(const geom::Path &path,
                                                   const geom::StrokeStyle &style,
                                                   double scale,
                                                   const geom::Affine &transform = {});

        // Evicts excess entries only before a frame starts, when none of the
        // current frame's primitives can still reference those textures.
        void begin_frame();
        // Drops cached GPU textures after Renderer::recover_device().
        void reset_after_device_loss();

    private:
        enum class Kind : std::uint8_t {
            fill,
            stroke
        };

        struct Key {
            // Content identity, not object identity: Canvas apps commonly
            // rebuild Path objects every frame while drawing the same shapes.
            std::string geometry_signature;
            std::uint32_t fill_rule = 0;
            double scale = 1.0;
            geom::Affine transform{};
            Kind kind = Kind::fill;
            double stroke_width = 0.0;
            std::uint32_t stroke_cap = 0;
            std::uint32_t stroke_join = 0;
            double miter_limit = 0.0;
            std::vector<double> dashes;
            double dash_offset = 0.0;

            bool operator<(const Key &other) const;
        };

        struct Entry {
            PathMaskTexture texture;
            std::uint64_t last_used = 0;
        };

        std::optional<PathMaskTexture> get_impl(const geom::Path &path,
                                                double scale,
                                                const geom::Affine &transform,
                                                Kind kind,
                                                const geom::StrokeStyle *style);
        void erase_oldest();

        gfx::Renderer &renderer_;
        std::uint64_t access_clock_ = 0;
        std::map<Key, Entry> entries_;
    };

} // namespace libliui::ui
