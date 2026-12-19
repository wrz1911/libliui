#pragma once

#include <vector>

#include "geom/path.hpp"

namespace libliui::geom {

    enum class StrokeCap {
        butt,
        round,
        square
    };

    enum class StrokeJoin {
        miter,
        round,
        bevel
    };

    struct StrokeStyle {
        double width = 1.0;
        StrokeCap cap = StrokeCap::round;
        StrokeJoin join = StrokeJoin::round;
        // Maximum miter length / stroke width; >= 1. Fallback is bevel.
        double miter_limit = 4.0;
        // Alternating dash/gap lengths in logical pixels; empty means solid.
        // An odd count is repeated to make an even pattern by the builder.
        std::vector<double> dashes;
        double dash_offset = 0.0;
    };

    // Builds a local-coordinate outline made of consistently oriented segment
    // quads, caps and joins, ready for a non-zero fill rasterizer. Curves are
    // flattened using tolerance. Keeping the outline in local coordinates
    // means affine transforms apply to the whole stroke geometry.
    Path build_stroke_outline(const Path &path, const StrokeStyle &style,
                              double tolerance);

} // namespace libliui::geom
