#pragma once

#include <cstdint>
#include <map>
#include <optional>

#include "geom/path.hpp"
#include "gfx/renderer.hpp"

namespace libliui::ui {

    struct PathMaskTexture {
        gfx::TextureId texture = 0;
        double x = 0.0;
        double y = 0.0;
        double width = 0.0;
        double height = 0.0;
    };

    // Renderer-owned cache of antialiased CPU coverage masks. The path object
    // only supplies immutable geometry for the lookup; the cache owns every
    // texture and retires them with the renderer/window lifetime.
    class PathMaskCache {
    public:
        explicit PathMaskCache(gfx::Renderer &renderer);
        ~PathMaskCache();
        PathMaskCache(const PathMaskCache &) = delete;
        PathMaskCache &operator=(const PathMaskCache &) = delete;

        // On a miss, rasterizes at device scale and uploads an R8-ish coverage
        // texture (stored as white RGBA with alpha coverage) for tinted image
        // composition. Returns nullopt for an empty/invalid/huge path.
        std::optional<PathMaskTexture> get(const geom::Path &path,
                                            double scale);

    private:
        struct Key {
            const geom::Path *path = nullptr;
            std::uint64_t instance = 0;
            std::uint64_t generation = 0;
            std::uint32_t fill_rule = 0;
            double scale = 1.0;

            bool operator<(const Key &other) const;
        };

        struct Entry {
            PathMaskTexture texture;
        };

        void erase_oldest();

        gfx::Renderer &renderer_;
        std::map<Key, Entry> entries_;
    };

} // namespace libliui::ui
