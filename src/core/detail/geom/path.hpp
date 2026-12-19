#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace libliui::geom {

    struct Point {
        double x = 0.0;
        double y = 0.0;

        bool operator==(const Point &) const = default;
    };

    struct Bounds {
        Point min{};
        Point max{};
        bool valid = false;
    };

    enum class FillRule {
        non_zero,
        even_odd
    };

    struct Contour {
        std::vector<Point> points;
        bool closed = false;
    };

    // Reusable vector path core. It keeps authored commands (curves are not
    // flattened until a consumer asks), supports winding/even-odd fill
    // semantics, and exposes exact curve bounds. No renderer state lives here.
    class Path {
    public:
        Path();

        void clear();
        bool empty() const {
            return commands_.empty();
        }

        FillRule fill_rule() const {
            return fill_rule_;
        }
        void set_fill_rule(FillRule rule) {
            if (fill_rule_ != rule) {
                fill_rule_ = rule;
                ++generation_;
            }
        }

        std::uint64_t instance_id() const {
            return instance_id_;
        }
        std::uint64_t generation() const {
            return generation_;
        }
        // In-process byte signature of authored commands. Equal signatures
        // mean equal render geometry; caches can share masks across distinct
        // Path objects without relying on pointer or generation identity.
        std::string geometry_signature() const;

        bool move_to(double x, double y);
        bool line_to(double x, double y);
        bool quad_to(double cx, double cy, double x, double y);
        bool cubic_to(double c1x, double c1y, double c2x, double c2y,
                      double x, double y);
        bool arc_to(double x1, double y1, double x2, double y2,
                    double radius);
        // Convenience shape constructors. Closed shapes append a new closed
        // subpath without using the current point; arc connects to an open
        // subpath when present and leaves it open. Rounded radii are clamped
        // to half the smaller side; arc sweeps are clamped to one turn.
        bool rect(double x, double y, double width, double height);
        bool ellipse(double cx, double cy, double rx, double ry);
        bool circle(double cx, double cy, double radius);
        bool rounded_rect(double x, double y, double width, double height,
                          double radius);
        bool arc(double cx, double cy, double radius, double start_angle,
                 double sweep_angle);
        bool close();

        // Flattens curves with a maximum chord flatness tolerance in logical
        // pixels. Open contours remain open; fill consumers close implicitly.
        std::vector<Contour> flatten(double tolerance) const;
        Bounds bounds() const;
        bool contains(Point point, double tolerance) const;

    private:
        enum class Kind : unsigned char {
            move,
            line,
            quad,
            cubic,
            close
        };

        struct Command {
            Kind kind = Kind::move;
            Point p0{};
            Point p1{};
            Point p2{};
        };

        std::vector<Command> commands_;
        FillRule fill_rule_ = FillRule::non_zero;
        bool open_ = false;
        Point current_{};
        Point start_{};
        std::uint64_t instance_id_ = 0;
        std::uint64_t generation_ = 0;
    };

} // namespace libliui::geom
