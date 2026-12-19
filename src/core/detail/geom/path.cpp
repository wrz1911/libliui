#include "geom/path.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

namespace libliui::geom {

    namespace {
        constexpr int kMaxFlattenDepth = 16;
        constexpr double kMinTolerance = 1.0e-4;

        Point midpoint(Point a, Point b) {
            return Point{(a.x + b.x) * 0.5, (a.y + b.y) * 0.5};
        }

        Point eval_quad(Point p0, Point p1, Point p2, double t) {
            const double u = 1.0 - t;
            return Point{u * u * p0.x + 2.0 * u * t * p1.x + t * t * p2.x,
                         u * u * p0.y + 2.0 * u * t * p1.y + t * t * p2.y};
        }

        Point eval_cubic(Point p0, Point p1, Point p2, Point p3, double t) {
            const double u = 1.0 - t;
            const double uu = u * u;
            const double tt = t * t;
            return Point{
                uu * u * p0.x + 3.0 * uu * t * p1.x +
                    3.0 * u * tt * p2.x + tt * t * p3.x,
                uu * u * p0.y + 3.0 * uu * t * p1.y +
                    3.0 * u * tt * p2.y + tt * t * p3.y};
        }

        double line_distance(Point p, Point a, Point b) {
            const double dx = b.x - a.x;
            const double dy = b.y - a.y;
            const double length = std::hypot(dx, dy);
            if (length <= 1.0e-12) {
                return std::hypot(p.x - a.x, p.y - a.y);
            }
            return std::abs((p.x - a.x) * dy - (p.y - a.y) * dx) /
                   length;
        }

        void flatten_quad(Point p0, Point p1, Point p2, double tolerance,
                          std::vector<Point> &out, int depth) {
            if (depth >= kMaxFlattenDepth ||
                line_distance(p1, p0, p2) <= tolerance) {
                out.push_back(p2);
                return;
            }
            const Point q0 = midpoint(p0, p1);
            const Point q1 = midpoint(p1, p2);
            const Point r = midpoint(q0, q1);
            flatten_quad(p0, q0, r, tolerance, out, depth + 1);
            flatten_quad(r, q1, p2, tolerance, out, depth + 1);
        }

        void flatten_cubic(Point p0, Point p1, Point p2, Point p3,
                           double tolerance, std::vector<Point> &out,
                           int depth) {
            if (depth >= kMaxFlattenDepth ||
                std::max(line_distance(p1, p0, p3),
                         line_distance(p2, p0, p3)) <= tolerance) {
                out.push_back(p3);
                return;
            }
            const Point p01 = midpoint(p0, p1);
            const Point p12 = midpoint(p1, p2);
            const Point p23 = midpoint(p2, p3);
            const Point p012 = midpoint(p01, p12);
            const Point p123 = midpoint(p12, p23);
            const Point mid = midpoint(p012, p123);
            flatten_cubic(p0, p01, p012, mid, tolerance, out, depth + 1);
            flatten_cubic(mid, p123, p23, p3, tolerance, out, depth + 1);
        }

        void include_point(Bounds &bounds, Point point) {
            if (!bounds.valid) {
                bounds.min = bounds.max = point;
                bounds.valid = true;
                return;
            }
            bounds.min.x = std::min(bounds.min.x, point.x);
            bounds.min.y = std::min(bounds.min.y, point.y);
            bounds.max.x = std::max(bounds.max.x, point.x);
            bounds.max.y = std::max(bounds.max.y, point.y);
        }

        void include_quad(Bounds &bounds, Point p0, Point p1, Point p2) {
            include_point(bounds, p0);
            include_point(bounds, p2);
            const double denom = p0.x - 2.0 * p1.x + p2.x;
            if (std::abs(denom) > 1.0e-12) {
                const double t = (p0.x - p1.x) / denom;
                if (t > 0.0 && t < 1.0) {
                    include_point(bounds, eval_quad(p0, p1, p2, t));
                }
            }
            const double denom_y = p0.y - 2.0 * p1.y + p2.y;
            if (std::abs(denom_y) > 1.0e-12) {
                const double t = (p0.y - p1.y) / denom_y;
                if (t > 0.0 && t < 1.0) {
                    include_point(bounds, eval_quad(p0, p1, p2, t));
                }
            }
        }

        void solve_quadratic(double a, double b, double c,
                             std::vector<double> &roots) {
            constexpr double epsilon = 1.0e-12;
            if (std::abs(a) <= epsilon) {
                if (std::abs(b) > epsilon) {
                    roots.push_back(-c / b);
                }
                return;
            }
            const double discriminant = b * b - 4.0 * a * c;
            if (discriminant < 0.0) {
                return;
            }
            const double root = std::sqrt(discriminant);
            const double denominator = 2.0 * a;
            roots.push_back((-b + root) / denominator);
            if (root > epsilon) {
                roots.push_back((-b - root) / denominator);
            }
        }

        void include_cubic(Bounds &bounds, Point p0, Point p1, Point p2,
                           Point p3) {
            include_point(bounds, p0);
            include_point(bounds, p3);
            std::vector<double> roots;
            const double ax = -p0.x + 3.0 * p1.x - 3.0 * p2.x + p3.x;
            const double bx = 2.0 * (p0.x - 2.0 * p1.x + p2.x);
            const double cx = p1.x - p0.x;
            solve_quadratic(ax, bx, cx, roots);
            const double ay = -p0.y + 3.0 * p1.y - 3.0 * p2.y + p3.y;
            const double by = 2.0 * (p0.y - 2.0 * p1.y + p2.y);
            const double cy = p1.y - p0.y;
            solve_quadratic(ay, by, cy, roots);
            for (const double t : roots) {
                if (t > 0.0 && t < 1.0) {
                    include_point(bounds, eval_cubic(p0, p1, p2, p3, t));
                }
            }
        }

        bool on_segment(Point point, Point a, Point b) {
            const double dx = b.x - a.x;
            const double dy = b.y - a.y;
            const double length = std::hypot(dx, dy);
            if (length <= 1.0e-12) {
                return std::hypot(point.x - a.x, point.y - a.y) <= 1.0e-7;
            }
            const double distance =
                std::abs((point.x - a.x) * dy - (point.y - a.y) * dx) /
                length;
            if (distance > 1.0e-6) {
                return false;
            }
            return point.x >= std::min(a.x, b.x) - 1.0e-6 &&
                   point.x <= std::max(a.x, b.x) + 1.0e-6 &&
                   point.y >= std::min(a.y, b.y) - 1.0e-6 &&
                   point.y <= std::max(a.y, b.y) + 1.0e-6;
        }

        double cross(Point a, Point b, Point c) {
            return (b.x - a.x) * (c.y - a.y) -
                   (b.y - a.y) * (c.x - a.x);
        }
        bool append_elliptic_arc(Path &path, double cx, double cy, double rx,
                                 double ry, double start_angle,
                                 double sweep_angle) {
            if (!std::isfinite(cx) || !std::isfinite(cy) ||
                !std::isfinite(rx) || !std::isfinite(ry) ||
                !std::isfinite(start_angle) ||
                !std::isfinite(sweep_angle) || rx <= 0.0 || ry <= 0.0 ||
                sweep_angle == 0.0) {
                return false;
            }
            const double half_pi = std::numbers::pi * 0.5;
            const int segments = std::max(
                1, static_cast<int>(
                       std::ceil(std::abs(sweep_angle) / half_pi)));
            const double segment_sweep =
                sweep_angle / static_cast<double>(segments);
            for (int i = 0; i < segments; ++i) {
                const double a0 =
                    start_angle + segment_sweep * static_cast<double>(i);
                const double a1 = a0 + segment_sweep;
                const double k =
                    4.0 / 3.0 * std::tan(segment_sweep * 0.25);
                const double cos0 = std::cos(a0);
                const double sin0 = std::sin(a0);
                const double cos1 = std::cos(a1);
                const double sin1 = std::sin(a1);
                const Point c1{cx + rx * (cos0 - k * sin0),
                               cy + ry * (sin0 + k * cos0)};
                const Point c2{cx + rx * (cos1 + k * sin1),
                               cy + ry * (sin1 - k * cos1)};
                const Point end{cx + rx * cos1, cy + ry * sin1};
                if (!path.cubic_to(c1.x, c1.y, c2.x, c2.y, end.x, end.y)) {
                    return false;
                }
            }
            return true;
        }
        std::uint64_t next_instance_id() {
            static std::atomic<std::uint64_t> next{1};
            return next.fetch_add(1, std::memory_order_relaxed);
        }
    } // namespace

    Path::Path() : instance_id_(next_instance_id()) {}

    std::string Path::geometry_signature() const {
        std::string signature;
        signature.reserve(commands_.size() * 49u + 16u);
        const auto append_point = [&signature](const Point &point) {
            signature.append(reinterpret_cast<const char *>(&point.x),
                             sizeof(point.x));
            signature.append(reinterpret_cast<const char *>(&point.y),
                             sizeof(point.y));
        };
        for (const Command &command : commands_) {
            signature.push_back(static_cast<char>(command.kind));
            switch (command.kind) {
                case Kind::move:
                case Kind::line:
                    append_point(command.p0);
                    break;
                case Kind::quad:
                    append_point(command.p0);
                    append_point(command.p1);
                    break;
                case Kind::cubic:
                    append_point(command.p0);
                    append_point(command.p1);
                    append_point(command.p2);
                    break;
                case Kind::close:
                    break;
            }
        }
        return signature;
    }

    void Path::clear() {
        if (!commands_.empty() || !open_) {
            commands_.clear();
            open_ = false;
            current_ = {};
            start_ = {};
            ++generation_;
        }
    }

    bool Path::move_to(double x, double y) {
        if (!std::isfinite(x) || !std::isfinite(y)) {
            return false;
        }
        commands_.push_back(
            Command{Kind::move, Point{x, y}, {}, {}});
        open_ = true;
        current_ = start_ = Point{x, y};
        ++generation_;
        return true;
    }

    bool Path::line_to(double x, double y) {
        if (!open_ || !std::isfinite(x) || !std::isfinite(y)) {
            return false;
        }
        commands_.push_back(
            Command{Kind::line, Point{x, y}, {}, {}});
        current_ = Point{x, y};
        ++generation_;
        return true;
    }

    bool Path::quad_to(double cx, double cy, double x, double y) {
        if (!open_ || !std::isfinite(cx) || !std::isfinite(cy) ||
            !std::isfinite(x) || !std::isfinite(y)) {
            return false;
        }
        commands_.push_back(
            Command{Kind::quad, Point{cx, cy}, Point{x, y}, {}});
        current_ = Point{x, y};
        ++generation_;
        return true;
    }

    bool Path::cubic_to(double c1x, double c1y, double c2x, double c2y,
                        double x, double y) {
        if (!open_ || !std::isfinite(c1x) || !std::isfinite(c1y) ||
            !std::isfinite(c2x) || !std::isfinite(c2y) ||
            !std::isfinite(x) || !std::isfinite(y)) {
            return false;
        }
        commands_.push_back(Command{Kind::cubic,
                                    Point{c1x, c1y},
                                    Point{c2x, c2y},
                                    Point{x, y}});
        current_ = Point{x, y};
        ++generation_;
        return true;
    }

    bool Path::arc_to(double x1, double y1, double x2, double y2,
                      double radius) {
        if (!std::isfinite(x1) || !std::isfinite(y1) ||
            !std::isfinite(x2) || !std::isfinite(y2) ||
            !std::isfinite(radius) || radius < 0.0) {
            return false;
        }
        if (!open_) {
            return move_to(x1, y1);
        }
        if (radius == 0.0 ||
            (current_.x == x1 && current_.y == y1)) {
            return line_to(x1, y1);
        }
        if (x1 == x2 && y1 == y2) {
            return line_to(x2, y2);
        }
        const Point p0 = current_;
        const Point p1{x1, y1};
        const Point p2{x2, y2};
        const double v1x = p0.x - p1.x;
        const double v1y = p0.y - p1.y;
        const double v2x = p2.x - p1.x;
        const double v2y = p2.y - p1.y;
        const double l1 = std::hypot(v1x, v1y);
        const double l2 = std::hypot(v2x, v2y);
        constexpr double kEpsilon = 1.0e-12;
        if (l1 <= kEpsilon || l2 <= kEpsilon) {
            return line_to(x2, y2);
        }
        const double u1x = v1x / l1;
        const double u1y = v1y / l1;
        const double u2x = v2x / l2;
        const double u2y = v2y / l2;
        const double cosine =
            std::clamp(u1x * u2x + u1y * u2y, -1.0, 1.0);
        // Collinear points (same or opposite ray) have no finite corner arc.
        if (cosine >= 1.0 - kEpsilon || cosine <= -1.0 + kEpsilon) {
            return line_to(x2, y2);
        }
        const double theta = std::acos(cosine);
        const double half = theta * 0.5;
        const double tangent_distance = radius / std::tan(half);
        const Point t1{p1.x + u1x * tangent_distance,
                       p1.y + u1y * tangent_distance};
        const Point t2{p1.x + u2x * tangent_distance,
                       p1.y + u2y * tangent_distance};
        double bisector_x = u1x + u2x;
        double bisector_y = u1y + u2y;
        const double bisector_length =
            std::hypot(bisector_x, bisector_y);
        if (bisector_length <= kEpsilon) {
            return line_to(x2, y2);
        }
        bisector_x /= bisector_length;
        bisector_y /= bisector_length;
        const Point center{
            p1.x + bisector_x * (radius / std::sin(half)),
            p1.y + bisector_y * (radius / std::sin(half))};
        if (!std::isfinite(t1.x) || !std::isfinite(t1.y) ||
            !std::isfinite(t2.x) || !std::isfinite(t2.y) ||
            !std::isfinite(center.x) || !std::isfinite(center.y)) {
            return line_to(x2, y2);
        }
        const double ax = t1.x - center.x;
        const double ay = t1.y - center.y;
        const double bx = t2.x - center.x;
        const double by = t2.y - center.y;
        const double sweep = std::atan2(ax * by - ay * bx,
                                        ax * bx + ay * by);
        if (!std::isfinite(sweep) || std::abs(sweep) <= kEpsilon) {
            return line_to(x2, y2);
        }
        if (std::hypot(t1.x - current_.x, t1.y - current_.y) >
            kEpsilon) {
            if (!line_to(t1.x, t1.y)) {
                return false;
            }
        }
        constexpr double kHalfPi = std::numbers::pi / 2.0;
        const int segments = std::max(
            1, static_cast<int>(std::ceil(std::abs(sweep) / kHalfPi)));
        const double segment_sweep =
            sweep / static_cast<double>(segments);
        const double start_angle = std::atan2(ay, ax);
        for (int i = 0; i < segments; ++i) {
            const double a0 =
                start_angle + segment_sweep * static_cast<double>(i);
            const double a1 = a0 + segment_sweep;
            const double k =
                4.0 / 3.0 * std::tan(segment_sweep * 0.25) * radius;
            const Point start{
                center.x + radius * std::cos(a0),
                center.y + radius * std::sin(a0)};
            const Point end{
                center.x + radius * std::cos(a1),
                center.y + radius * std::sin(a1)};
            const Point c1{start.x - k * std::sin(a0),
                           start.y + k * std::cos(a0)};
            const Point c2{end.x + k * std::sin(a1),
                           end.y - k * std::cos(a1)};
            if (!cubic_to(c1.x, c1.y, c2.x, c2.y, end.x, end.y)) {
                return false;
            }
        }
        return true;
    }

    bool Path::rect(double x, double y, double width, double height) {
        if (!std::isfinite(x) || !std::isfinite(y) ||
            !std::isfinite(width) || !std::isfinite(height) ||
            width <= 0.0 || height <= 0.0) {
            return false;
        }
        commands_.reserve(commands_.size() + 5u);
        return move_to(x, y) && line_to(x + width, y) &&
               line_to(x + width, y + height) &&
               line_to(x, y + height) && close();
    }

    bool Path::ellipse(double cx, double cy, double rx, double ry) {
        if (!std::isfinite(cx) || !std::isfinite(cy) ||
            !std::isfinite(rx) || !std::isfinite(ry) || rx <= 0.0 ||
            ry <= 0.0) {
            return false;
        }
        commands_.reserve(commands_.size() + 6u);
        if (!move_to(cx + rx, cy) ||
            !append_elliptic_arc(*this, cx, cy, rx, ry, 0.0,
                                 std::numbers::pi * 2.0)) {
            return false;
        }
        return close();
    }

    bool Path::circle(double cx, double cy, double radius) {
        return ellipse(cx, cy, radius, radius);
    }

    bool Path::rounded_rect(double x, double y, double width, double height,
                            double radius) {
        if (!std::isfinite(x) || !std::isfinite(y) ||
            !std::isfinite(width) || !std::isfinite(height) ||
            !std::isfinite(radius) || width <= 0.0 || height <= 0.0 ||
            radius < 0.0) {
            return false;
        }
        const double r = std::min(radius, std::min(width, height) * 0.5);
        if (r == 0.0) {
            return rect(x, y, width, height);
        }
        const double half_pi = std::numbers::pi * 0.5;
        commands_.reserve(commands_.size() + 10u);
        return move_to(x + r, y) &&
               line_to(x + width - r, y) &&
               append_elliptic_arc(*this, x + width - r, y + r, r, r,
                                   -half_pi, half_pi) &&
               line_to(x + width, y + height - r) &&
               append_elliptic_arc(*this, x + width - r, y + height - r,
                                   r, r, 0.0, half_pi) &&
               line_to(x + r, y + height) &&
               append_elliptic_arc(*this, x + r, y + height - r, r, r,
                                   half_pi, half_pi) &&
               line_to(x, y + r) &&
               append_elliptic_arc(*this, x + r, y + r, r, r,
                                   std::numbers::pi, half_pi) &&
               close();
    }

    bool Path::arc(double cx, double cy, double radius, double start_angle,
                   double sweep_angle) {
        if (!std::isfinite(cx) || !std::isfinite(cy) ||
            !std::isfinite(radius) || !std::isfinite(start_angle) ||
            !std::isfinite(sweep_angle) || radius <= 0.0 ||
            sweep_angle == 0.0) {
            return false;
        }
        const double two_pi = std::numbers::pi * 2.0;
        const double sweep = std::clamp(sweep_angle, -two_pi, two_pi);
        const int segments = std::max(
            1, static_cast<int>(
                   std::ceil(std::abs(sweep) / (std::numbers::pi * 0.5))));
        const Point start{cx + radius * std::cos(start_angle),
                          cy + radius * std::sin(start_angle)};
        commands_.reserve(commands_.size() + 2u +
                          static_cast<std::size_t>(segments));
        if (!open_) {
            if (!move_to(start.x, start.y)) {
                return false;
            }
        } else if (std::hypot(current_.x - start.x,
                              current_.y - start.y) > 1.0e-12) {
            if (!line_to(start.x, start.y)) {
                return false;
            }
        }
        return append_elliptic_arc(*this, cx, cy, radius, radius, start_angle,
                                   sweep);
    }

    bool Path::close() {
        if (!open_) {
            return false;
        }
        commands_.push_back(Command{Kind::close, {}, {}, {}});
        current_ = start_;
        open_ = false;
        ++generation_;
        return true;
    }

    std::vector<Contour> Path::flatten(double tolerance) const {
        const double flatness = std::max(tolerance, kMinTolerance);
        std::vector<Contour> contours;
        Contour current;
        bool active = false;
        Point cursor{};
        Point start{};

        const auto flush = [&]() {
            if (active) {
                if (current.points.size() >= 2) {
                    contours.push_back(std::move(current));
                }
                current = Contour{};
                active = false;
            }
        };

        for (const Command &command : commands_) {
            switch (command.kind) {
                case Kind::move:
                    flush();
                    current.points.push_back(command.p0);
                    cursor = start = command.p0;
                    active = true;
                    break;
                case Kind::line:
                    if (active) {
                        current.points.push_back(command.p0);
                        cursor = command.p0;
                    }
                    break;
                case Kind::quad:
                    if (active) {
                        flatten_quad(cursor, command.p0, command.p1,
                                     flatness, current.points, 0);
                        cursor = command.p1;
                    }
                    break;
                case Kind::cubic:
                    if (active) {
                        flatten_cubic(cursor, command.p0, command.p1,
                                      command.p2, flatness, current.points, 0);
                        cursor = command.p2;
                    }
                    break;
                case Kind::close:
                    if (active) {
                        if (!(current.points.back() == start)) {
                            current.points.push_back(start);
                        }
                        if (current.points.size() >= 2) {
                            current.closed = true;
                            contours.push_back(std::move(current));
                        }
                        current = Contour{};
                        active = false;
                        cursor = start;
                    }
                    break;
            }
        }
        flush();
        return contours;
    }

    Bounds Path::bounds() const {
        Bounds result;
        Point current{};
        Point start{};
        for (const Command &command : commands_) {
            switch (command.kind) {
                case Kind::move:
                    include_point(result, command.p0);
                    current = start = command.p0;
                    break;
                case Kind::line:
                    include_point(result, command.p0);
                    current = command.p0;
                    break;
                case Kind::quad:
                    include_quad(result, current, command.p0, command.p1);
                    current = command.p1;
                    break;
                case Kind::cubic:
                    include_cubic(result, current, command.p0, command.p1,
                                  command.p2);
                    current = command.p2;
                    break;
                case Kind::close:
                    current = start;
                    break;
            }
        }
        return result;
    }

    bool Path::contains(Point point, double tolerance) const {
        const auto contours = flatten(tolerance);
        bool inside = false;
        int winding = 0;
        int crossings = 0;
        for (const Contour &contour : contours) {
            const auto &points = contour.points;
            if (points.size() < 2) {
                continue;
            }
            for (std::size_t i = 0; i < points.size(); ++i) {
                const Point a = points[i];
                const Point b = points[(i + 1) % points.size()];
                if (on_segment(point, a, b)) {
                    return true;
                }
                if (a.y <= point.y) {
                    if (b.y > point.y && cross(a, b, point) > 0.0) {
                        ++winding;
                    }
                } else if (b.y <= point.y && cross(a, b, point) < 0.0) {
                    --winding;
                }
                if ((a.y > point.y) != (b.y > point.y)) {
                    const double x =
                        a.x + (point.y - a.y) * (b.x - a.x) / (b.y - a.y);
                    if (x > point.x) {
                        ++crossings;
                    }
                }
            }
        }
        if (fill_rule_ == FillRule::even_odd) {
            inside = (crossings & 1) != 0;
        } else {
            inside = winding != 0;
        }
        return inside;
    }

} // namespace libliui::geom
