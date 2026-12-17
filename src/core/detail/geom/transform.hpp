#pragma once

#include <algorithm>
#include <cmath>
#include <tuple>

#include "geom/path.hpp"

namespace libliui::geom {

    // Affine map from local logical coordinates to window logical coordinates:
    //   x' = xx*x + xy*y + tx
    //   y' = yx*x + yy*y + ty
    struct Affine {
        double xx = 1.0;
        double xy = 0.0;
        double yx = 0.0;
        double yy = 1.0;
        double tx = 0.0;
        double ty = 0.0;

        Point apply(Point point) const {
            return Point{xx * point.x + xy * point.y + tx,
                         yx * point.x + yy * point.y + ty};
        }

        // Compose this * next: next is applied first, then this.
        Affine concat(const Affine &next) const {
            return Affine{
                xx * next.xx + xy * next.yx,
                xx * next.xy + xy * next.yy,
                yx * next.xx + yy * next.yx,
                yx * next.xy + yy * next.yy,
                xx * next.tx + xy * next.ty + tx,
                yx * next.tx + yy * next.ty + ty};
        }

        static Affine translation(double x, double y) {
            return Affine{1.0, 0.0, 0.0, 1.0, x, y};
        }

        static Affine scaling(double x, double y) {
            return Affine{x, 0.0, 0.0, y, 0.0, 0.0};
        }

        // Positive angle is clockwise because window coordinates have y down.
        static Affine rotation(double radians) {
            const double c = std::cos(radians);
            const double s = std::sin(radians);
            return Affine{c, -s, s, c, 0.0, 0.0};
        }

        // Maximum axis stretch, used to choose flatten tolerance and a
        // conservative stroke width under affine transforms.
        double max_scale() const {
            return std::max(std::hypot(xx, yx), std::hypot(xy, yy));
        }

        bool operator<(const Affine &other) const {
            return std::tie(xx, xy, yx, yy, tx, ty) <
                   std::tie(other.xx, other.xy, other.yx, other.yy,
                            other.tx, other.ty);
        }
    };

} // namespace libliui::geom
