#include "geom/stroke.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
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

        void append_unique_point(std::vector<Point> &points, Point point) {
            if (points.empty() || !near_zero(subtract(point, points.back()))) {
                points.push_back(point);
            }
        }

        std::vector<double> normalized_dash_pattern(
            const std::vector<double> &dashes) {
            std::vector<double> pattern;
            if (dashes.empty()) {
                return pattern;
            }
            pattern.reserve(dashes.size());
            for (const double value : dashes) {
                if (!std::isfinite(value) || value <= 0.0) {
                    return {};
                }
                pattern.push_back(value);
            }
            if (pattern.size() % 2u != 0u) {
                const std::vector<double> copy = pattern;
                pattern.insert(pattern.end(), copy.begin(), copy.end());
            }
            return pattern;
        }

        void append_dash_range(const std::vector<Segment> &segments,
                               double start, double end,
                               std::vector<Point> &out) {
            if (!(end > start + kEpsilon)) {
                return;
            }
            double position = 0.0;
            for (const Segment &segment : segments) {
                const double length =
                    std::hypot(segment.b.x - segment.a.x,
                               segment.b.y - segment.a.y);
                if (length <= kEpsilon) {
                    continue;
                }
                const double next = position + length;
                if (next <= start + kEpsilon) {
                    position = next;
                    continue;
                }
                if (position >= end - kEpsilon) {
                    break;
                }
                const double from = std::max(start, position);
                const double to = std::min(end, next);
                if (to > from + kEpsilon) {
                    const Point delta = subtract(segment.b, segment.a);
                    const double t0 = (from - position) / length;
                    const double t1 = (to - position) / length;
                    append_unique_point(
                        out, add(segment.a, scale(delta, t0)));
                    append_unique_point(
                        out, add(segment.a, scale(delta, t1)));
                }
                position = next;
            }
        }

        std::vector<Contour> dash_contours(
            const std::vector<Contour> &contours,
            const std::vector<double> &pattern, double dash_offset) {
            std::vector<Contour> result;
            if (pattern.empty()) {
                return result;
            }
            double pattern_length = 0.0;
            for (const double value : pattern) {
                pattern_length += value;
            }
            if (!(pattern_length > kEpsilon) ||
                !std::isfinite(pattern_length)) {
                return result;
            }
            double phase = std::fmod(dash_offset, pattern_length);
            if (!std::isfinite(phase)) {
                phase = 0.0;
            }
            if (phase < 0.0) {
                phase += pattern_length;
            }
            for (const Contour &contour : contours) {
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
                double length = 0.0;
                for (const Segment &segment : segments) {
                    length += std::hypot(segment.b.x - segment.a.x,
                                         segment.b.y - segment.a.y);
                }
                if (!(length > kEpsilon)) {
                    continue;
                }

                std::size_t index = 0;
                double remaining = pattern[0];
                bool visible = true;
                double skip = phase;
                while (skip > kEpsilon) {
                    if (skip + kEpsilon >= remaining) {
                        skip -= remaining;
                        index = (index + 1u) % pattern.size();
                        visible = !visible;
                        remaining = pattern[index];
                    } else {
                        remaining -= skip;
                        skip = 0.0;
                    }
                }

                std::vector<std::pair<double, double>> intervals;
                double position = 0.0;
                while (position < length - kEpsilon) {
                    const double step =
                        std::min(remaining, length - position);
                    if (step <= kEpsilon) {
                        break;
                    }
                    if (visible) {
                        if (!intervals.empty() &&
                            std::abs(intervals.back().second - position) <=
                                kEpsilon) {
                            intervals.back().second = position + step;
                        } else {
                            intervals.emplace_back(position, position + step);
                        }
                    }
                    position += step;
                    remaining -= step;
                    if (remaining <= kEpsilon) {
                        index = (index + 1u) % pattern.size();
                        visible = !visible;
                        remaining = pattern[index];
                    }
                }
                if (intervals.empty()) {
                    continue;
                }

                const bool first_at_start =
                    intervals.front().first <= kEpsilon;
                const bool last_at_end =
                    intervals.back().second >= length - kEpsilon;
                if (contour.closed && first_at_start && last_at_end) {
                    if (intervals.size() == 1u) {
                        result.push_back(Contour{points, true});
                        continue;
                    }
                    std::vector<Point> merged;
                    append_dash_range(segments, intervals.back().first,
                                      length, merged);
                    append_dash_range(segments, 0.0,
                                      intervals.front().second, merged);
                    if (merged.size() >= 2) {
                        result.push_back(Contour{std::move(merged), false});
                    }
                    for (std::size_t i = 1; i + 1u < intervals.size(); ++i) {
                        std::vector<Point> points_out;
                        append_dash_range(segments, intervals[i].first,
                                          intervals[i].second, points_out);
                        if (points_out.size() >= 2) {
                            result.push_back(
                                Contour{std::move(points_out), false});
                        }
                    }
                    continue;
                }

                for (const auto &[start, end] : intervals) {
                    std::vector<Point> points_out;
                    append_dash_range(segments, start, end, points_out);
                    if (points_out.size() >= 2) {
                        result.push_back(
                            Contour{std::move(points_out), false});
                    }
                }
            }
            return result;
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
        std::vector<Contour> contours = path.flatten(tolerance);
        if (!style.dashes.empty()) {
            const std::vector<double> pattern =
                normalized_dash_pattern(style.dashes);
            contours =
                dash_contours(contours, pattern, style.dash_offset);
        }
        for (const Contour &contour : contours) {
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
