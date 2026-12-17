#include "geom/path.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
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
        std::uint64_t next_instance_id() {
            static std::atomic<std::uint64_t> next{1};
            return next.fetch_add(1, std::memory_order_relaxed);
        }
    } // namespace

    Path::Path() : instance_id_(next_instance_id()) {}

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
