#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "geom/path.hpp"

namespace libliui::geom {

    // A tightly bounded alpha coverage mask in device pixels. origin_x/origin_y
    // are logical coordinates of the first pixel (top-left). scale converts
    // logical units to mask pixels.
    struct Mask {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        double origin_x = 0.0;
        double origin_y = 0.0;
        double scale = 1.0;
        std::vector<std::uint8_t> alpha;
    };

    /*
     * Rasterizes the fill of a path into a 4x vertically supersampled,
     * horizontally analytic coverage mask. Handles non-zero and even-odd
     * rules, holes and self-intersections without triangulation. pad_pixels
     * leaves room for antialiased edges. Returns nullopt for an empty or
     * unreasonably large path.
     */
    std::optional<Mask> rasterize_fill(const Path &path, double scale,
                                       double pad_pixels = 1.0);

} // namespace libliui::geom
