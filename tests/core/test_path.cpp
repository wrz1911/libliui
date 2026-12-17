#include <cmath>
#include <cstdio>
#include <string>

#include "libliui/core/path.hpp"
#include "geom/path_mask.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool near(float a, float b, float epsilon = 0.001f) {
    return std::abs(a - b) <= epsilon;
}

} // namespace

int main() {
    using libliui::core::FillRule;
    using libliui::core::Path;

    libliui_core_path *raw = nullptr;
    check(libliui_core_path_create(&raw) == LIBLIUI_RESULT_OK && raw != nullptr,
          "C ABI creates a path");
    libliui_core_path_destroy(raw);

    Path rectangle;
    check(rectangle.move_to(0.0f, 0.0f).has_value(), "move starts a subpath");
    check(rectangle.line_to(10.0f, 0.0f).has_value(), "line adds an edge");
    check(rectangle.line_to(10.0f, 10.0f).has_value(), "line adds an edge");
    check(rectangle.line_to(0.0f, 10.0f).has_value(), "line adds an edge");
    check(rectangle.close().has_value(), "close ends the subpath");

    auto bounds = rectangle.bounds();
    check(bounds.has_value() && near(bounds->x, 0.0f) &&
              near(bounds->y, 0.0f) && near(bounds->width, 10.0f) &&
              near(bounds->height, 10.0f),
          "bounds of a rectangle are exact");
    check(rectangle.contains(5.0f, 5.0f).value_or(false),
          "a point inside is filled");
    check(rectangle.contains(0.0f, 5.0f).value_or(false),
          "the boundary counts as filled");
    check(!rectangle.contains(-1.0f, 5.0f).value_or(true),
          "a point outside is not filled");
    check(!rectangle.close().has_value(),
          "close requires an open subpath");
    check(!rectangle.line_to(2.0f, 2.0f).has_value(),
          "drawing after close requires a new move");

    Path degenerate;
    check(!degenerate.contains(0.0f, 0.0f).value_or(true),
          "an empty path is not filled");

    Path quadratic;
    check(quadratic.move_to(0.0f, 0.0f).has_value(), "quadratic starts");
    check(quadratic.quad_to(5.0f, 10.0f, 10.0f, 0.0f).has_value(),
          "quadratic command is accepted");
    auto quad_bounds = quadratic.bounds();
    check(quad_bounds.has_value() && near(quad_bounds->x, 0.0f) &&
              near(quad_bounds->y, 0.0f) &&
              near(quad_bounds->width, 10.0f) &&
              near(quad_bounds->height, 5.0f, 0.002f),
          "quadratic bounds include the curve extremum");
    check(quadratic.contains(5.0f, 2.0f).value_or(false),
          "quadratic interior is filled");
    check(!quadratic.contains(5.0f, 6.0f).value_or(true),
          "point outside the quadratic is not filled");

    Path cubic;
    check(cubic.move_to(0.0f, 0.0f).has_value(), "cubic starts");
    check(cubic.cubic_to(0.0f, 10.0f, 10.0f, 10.0f, 10.0f, 0.0f).has_value(),
          "cubic command is accepted");
    auto cubic_bounds = cubic.bounds();
    check(cubic_bounds.has_value() && near(cubic_bounds->x, 0.0f) &&
              near(cubic_bounds->height, 7.5f, 0.002f),
          "cubic bounds include the curve extremum");
    check(cubic.contains(5.0f, 3.0f).value_or(false),
          "cubic interior is filled");

    Path contour_a;
    contour_a.move_to(0.0f, 0.0f).value();
    contour_a.line_to(20.0f, 0.0f).value();
    contour_a.line_to(20.0f, 20.0f).value();
    contour_a.line_to(0.0f, 20.0f).value();
    contour_a.close().value();
    contour_a.move_to(5.0f, 5.0f).value();
    contour_a.line_to(5.0f, 15.0f).value();
    contour_a.line_to(15.0f, 15.0f).value();
    contour_a.line_to(15.0f, 5.0f).value();
    contour_a.close().value();
    check(!contour_a.contains(10.0f, 10.0f).value_or(true),
          "opposite-winding inner contour is a non-zero hole");
    check(contour_a.contains(2.0f, 2.0f).value_or(false),
          "the ring around a non-zero hole is filled");

    Path contour_b;
    contour_b.move_to(0.0f, 0.0f).value();
    contour_b.line_to(20.0f, 0.0f).value();
    contour_b.line_to(20.0f, 20.0f).value();
    contour_b.line_to(0.0f, 20.0f).value();
    contour_b.close().value();
    contour_b.move_to(5.0f, 5.0f).value();
    contour_b.line_to(15.0f, 5.0f).value();
    contour_b.line_to(15.0f, 15.0f).value();
    contour_b.line_to(5.0f, 15.0f).value();
    contour_b.close().value();
    check(contour_b.contains(10.0f, 10.0f).value_or(false),
          "same-winding inner contour is filled under non-zero");
    check(contour_b.set_fill_rule(FillRule::even_odd).has_value(),
          "even-odd fill rule can be selected");
    check(!contour_b.contains(10.0f, 10.0f).value_or(true),
          "even-odd turns a same-winding inner contour into a hole");
    check(contour_b.fill_rule().value_or(FillRule::non_zero) ==
              FillRule::even_odd,
          "fill rule is queryable");

    check(!rectangle.contains(1.0f, 1.0f, 0.0f).has_value(),
          "hit test rejects zero tolerance");
    check(rectangle.clear().has_value(), "path can be cleared");
    auto empty_bounds = rectangle.bounds();
    check(!empty_bounds.has_value() &&
              empty_bounds.error().code == LIBLIUI_RESULT_INVALID_STATE,
          "cleared path has no bounds");

    Path invalid;
    check(!invalid.line_to(1.0f, 1.0f).has_value(),
          "line_to requires an open subpath");
    check(!invalid.move_to(std::nanf(""), 0.0f).has_value(),
          "non-finite coordinates are rejected");

    if (failures != 0) {
        return 1;
    }
    std::printf("Path core test passed\n");
    return 0;
}
