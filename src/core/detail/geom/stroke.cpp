#include "geom/stroke.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace libliui::geom {

    namespace {
        constexpr double kEpsilon = 1.0e-9;
        constexpr int kCircleSegments = 20;

        struct Segment {
            Point a{};
            Point b{};
            Point direction{};
        };

        double cross(const Point &a, const Point &b) {
            return a.x * b.y - a.y * b.x;
        }

        Point subtract(const Point &a, const Point &b) {
            return Point{a.x - b.x, a.y - b.y};
        }

        Point add(const Point &a, const Point &b) {
            return Point{a.x + b.x, a.y + b.y};
        }

        Point scale(const Point &a, double factor) {
            return Point{a.x * factor, a.y * factor};
        }

        bool near_zero(const Point &point) {
            return std::hypot(point.x, point.y) <= kEpsilon;
        }

        std::optional<Point> normalized(const Point &point) {
            const double length = std::hypot(point.x, point.y);
            if (length <= kEpsilon) {
                return std::nullopt;
            }
            return Point{point.x / length, point.y / length};
        }

        void add_polygon(Path &outline, std::vector<Point> points) {
            if (points.size() < 3) {
                return;
            }
            // Consecutive duplicate points create degenerate joins and edges.
            std::vector<Point> cleaned;
            for (const Point &point : points) {
                if (cleaned.empty() || !near_zero(subtract(point, cleaned.back()))) {
                    cleaned.push_back(point);
                }
            }
            if (cleaned.size() > 1 &&
                near_zero(subtract(cleaned.front(), cleaned.back()))) {
                cleaned.pop_back();
            }
            if (cleaned.size() < 3) {
                return;
            }
            double area = 0.0;
            for (std::size_t i = 0; i < cleaned.size(); ++i) {
                const Point &a = cleaned[i];
                const Point &b = cleaned[(i + 1) % cleaned.size()];
                area += a.x * b.y - a.y * b.x;
            }
            if (std::abs(area) <= kEpsilon) {
                return;
            }
            if (area < 0.0) {
                std::reverse(cleaned.begin(), cleaned.end());
            }
            outline.move_to(cleaned.front().x, cleaned.front().y);
            for (std::size_t i = 1; i < cleaned.size(); ++i) {
                outline.line_to(cleaned[i].x, cleaned[i].y);
            }
            outline.close();
        }

        void add_circle(Path &outline, Point center, double radius) {
            if (radius <= kEpsilon) {
                return;
            }
            std::vector<Point> points;
            points.reserve(kCircleSegments);
            for (int i = 0; i < kCircleSegments; ++i) {
                const double angle =
                    6.283185307179586 * static_cast<double>(i) /
                    static_cast<double>(kCircleSegments);
                points.push_back(
                    Point{center.x + std::cos(angle) * radius,
                          center.y + std::sin(angle) * radius});
            }
            add_polygon(outline, std::move(points));
        }

        void add_segment_quad(Path &outline, const Segment &segment,
                              double half_width) {
            const Point normal{-segment.direction.y * half_width,
                               segment.direction.x * half_width};
            const Point a = segment.a;
            const Point b = segment.b;
            add_polygon(outline,
                        {add(a, normal), add(b, normal), subtract(b, normal),
                         subtract(a, normal)});
        }

        void add_cap(Path &outline, Point endpoint, Point outward,
                     double half_width, StrokeCap cap) {
            switch (cap) {
                case StrokeCap::butt:
                    return;
                case StrokeCap::round:
                    add_circle(outline, endpoint, half_width);
                    return;
                case StrokeCap::square: {
                    const Point normal{-outward.y * half_width,
                                       outward.x * half_width};
                    const Point extension =
                        Point{outward.x * half_width,
                              outward.y * half_width};
                    add_polygon(outline,
                                {add(endpoint, normal),
                                 add(add(endpoint, normal), extension),
                                 add(subtract(endpoint, normal), extension),
                                 subtract(endpoint, normal)});
                    return;
                }
            }
        }

        void add_join(Path &outline, Point vertex, Point direction0,
                      Point direction1, double half_width, StrokeJoin join,
                      double miter_limit) {
            const double turn = cross(direction0, direction1);
            if (std::abs(turn) <= kEpsilon) {
                return;
            }
            if (join == StrokeJoin::round) {
                add_circle(outline, vertex, half_width);
                return;
            }
            const Point normal0{-direction0.y * half_width,
                                direction0.x * half_width};
            const Point normal1{-direction1.y * half_width,
                                direction1.x * half_width};
            const double outer = turn > 0.0 ? -1.0 : 1.0;
            const Point p0 = add(vertex, scale(normal0, outer));
            const Point p1 = add(vertex, scale(normal1, outer));
            if (join == StrokeJoin::bevel) {
                add_polygon(outline, {vertex, p0, p1});
                return;
            }
            const Point delta = subtract(p1, p0);
            const double t = cross(delta, direction1) / turn;
            const Point miter = add(p0, scale(direction0, t));
            const double ratio =
                std::hypot(miter.x - vertex.x, miter.y - vertex.y) /
                std::max(2.0 * half_width, kEpsilon);
            if (!std::isfinite(ratio) || ratio > miter_limit) {
                add_polygon(outline, {vertex, p0, p1});
                return;
            }
            add_polygon(outline, {vertex, p0, miter});
            add_polygon(outline, {vertex, miter, p1});
        }

        std::vector<Segment> segments_for(const std::vector<Point> &points,
                                          bool closed) {
            std::vector<Segment> segments;
            for (std::size_t i = 0; i + 1 < points.size(); ++i) {
                const auto direction =
                    normalized(subtract(points[i + 1], points[i]));
                if (direction.has_value()) {
                    segments.push_back(
                        Segment{points[i], points[i + 1], *direction});
                }
            }
            if (closed && points.size() >= 2) {
                const auto direction =
                    normalized(subtract(points.front(), points.back()));
                if (direction.has_value()) {
                    segments.push_back(
                        Segment{points.back(), points.front(), *direction});
                }
            }
            return segments;
        }

        std::vector<Point> cleaned_points(const std::vector<Point> &points,
                                          bool closed) {
            std::vector<Point> cleaned;
            for (const Point &point : points) {
                if (cleaned.empty() || !near_zero(subtract(point, cleaned.back()))) {
                    cleaned.push_back(point);
                }
            }
            if (closed && cleaned.size() > 1 &&
                near_zero(subtract(cleaned.front(), cleaned.back()))) {
                cleaned.pop_back();
            }
            return cleaned;
        }
    } // namespace

    Path build_stroke_outline(const Path &path, const StrokeStyle &style,
                              double tolerance) {
        Path outline;
        outline.set_fill_rule(FillRule::non_zero);
        const double half_width = style.width * 0.5;
        if (!std::isfinite(style.width) || style.width <= 0.0 ||
            half_width <= 0.0) {
            return outline;
        }
        for (const Contour &contour : path.flatten(tolerance)) {
            const std::vector<Point> points =
                cleaned_points(contour.points, contour.closed);
            if (points.size() < 2) {
                continue;
            }
            const std::vector<Segment> segments =
                segments_for(points, contour.closed);
            if (segments.empty()) {
                continue;
            }
            for (const Segment &segment : segments) {
                add_segment_quad(outline, segment, half_width);
            }
            if (contour.closed) {
                for (std::size_t i = 0; i < segments.size(); ++i) {
                    const Segment &first = segments[i];
                    const Segment &second =
                        segments[(i + 1) % segments.size()];
                    add_join(outline, first.b, first.direction,
                             second.direction, half_width, style.join,
                             style.miter_limit);
                }
            } else {
                add_cap(outline, points.front(), scale(segments.front().direction, -1.0),
                        half_width, style.cap);
                add_cap(outline, points.back(), segments.back().direction,
                        half_width, style.cap);
                for (std::size_t i = 0; i + 1 < segments.size(); ++i) {
                    add_join(outline, segments[i].b, segments[i].direction,
                             segments[i + 1].direction, half_width,
                             style.join, style.miter_limit);
                }
            }
        }
        return outline;
    }

} // namespace libliui::geom
