#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "geom/path.hpp"
#include "geom/stroke.hpp"
#include "geom/transform.hpp"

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
    std::optional<Mask> rasterize_fill(const Path &path, double scale,
                                       const Affine &transform,
                                       double pad_pixels = 1.0);

    // Transformed flattened contours and the exact mask bounds that
    // rasterize_fill would use, without allocating or filling coverage.
    struct FillGeometry {
        std::vector<Contour> contours;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        double origin_x = 0.0;
        double origin_y = 0.0;
        double raw_x0 = 0.0;
        double raw_y0 = 0.0;
        double scale = 1.0;
    };
    std::optional<FillGeometry> fill_geometry(
        const Path &path, double scale, const Affine &transform = {},
        double pad_pixels = 1.0);

    /*
     * Distance-field stroke mask (v0: round joins and round caps). width is in
     * path-local logical units; the transform and scale convert it to device
     * pixels. Non-uniform transforms use the maximum axis stretch, so stroke
     * width under shear/non-uniform scale is approximate. Closed contours have
     * no caps; open contours get round caps.
     */
    std::optional<Mask> rasterize_stroke(const Path &path, double width,
                                         double scale, const Affine &transform = {},
                                         double pad_pixels = 1.0);
    std::optional<Mask> rasterize_stroke(const Path &path,
                                         const StrokeStyle &style, double scale,
                                         const Affine &transform = {},
                                         double pad_pixels = 1.0);

} // namespace libliui::geom
