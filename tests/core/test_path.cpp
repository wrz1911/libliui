#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>

#include "libliui/core/path.hpp"
#include "geom/path_mask.hpp"
#include "geom/stroke.hpp"
#include "geom/transform.hpp"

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
    using libliui::core::Rect;

    auto created_path = Path::create();
    check(created_path.has_value() && created_path->valid(),
          "Path::create reports a valid handle");
    Path default_path;
    check(default_path.valid(), "default Path remains usable");

    libliui_core_path *raw = nullptr;
    check(libliui_core_path_create(&raw) == LIBLIUI_RESULT_OK && raw != nullptr,
          "C ABI creates a path");
    if (raw != nullptr) {
        check(libliui_core_path_move_to(raw, 0.0f, 0.0f) ==
                  LIBLIUI_RESULT_OK,
              "C ABI starts an arc path");
        check(libliui_core_path_arc_to(raw, 100.0f, 0.0f, 100.0f,
                                      100.0f, 10.0f) == LIBLIUI_RESULT_OK,
              "C ABI accepts arc_to");
        check(libliui_core_path_arc_to(raw, 100.0f, 0.0f, 100.0f,
                                      100.0f, -1.0f) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "C ABI rejects negative arc radius");
        check(libliui_core_path_rect(raw, libliui_rect{0.0f, 0.0f, 10.0f,
                                                       10.0f}) ==
                  LIBLIUI_RESULT_OK,
              "C ABI appends a rect subpath");
        check(libliui_core_path_ellipse(raw, 20.0f, 20.0f, 10.0f, 5.0f) ==
                  LIBLIUI_RESULT_OK,
              "C ABI appends an ellipse subpath");
        check(libliui_core_path_circle(raw, 50.0f, 50.0f, 5.0f) ==
                  LIBLIUI_RESULT_OK,
              "C ABI appends a circle subpath");
        check(libliui_core_path_rounded_rect(
                  raw, libliui_rect{0.0f, 0.0f, 10.0f, 10.0f}, 2.0f) ==
                  LIBLIUI_RESULT_OK,
              "C ABI appends a rounded rect subpath");
        check(libliui_core_path_arc(raw, 0.0f, 0.0f, 5.0f, 0.0f, 1.0f) ==
                  LIBLIUI_RESULT_OK,
              "C ABI appends an arc subpath");
        check(libliui_core_path_rect(
                  raw, libliui_rect{0.0f, 0.0f, -1.0f, 10.0f}) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "C ABI rejects negative rect size");
        check(libliui_core_path_rounded_rect(
                  raw, libliui_rect{0.0f, 0.0f, 10.0f, 10.0f}, -1.0f) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "C ABI rejects negative rounded rect radius");
        check(libliui_core_path_arc(raw, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "C ABI rejects zero arc radius");
    }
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

    libliui::core::Paint typed_paint =
        libliui::core::Paint::solid(libliui::core::Color{0.0f, 0.0f, 1.0f, 1.0f});
    typed_paint.set_blend(libliui::core::PaintBlend::add)
        .set_filter(libliui::core::PaintFilter::blur);
    check(typed_paint.blend == libliui::core::PaintBlend::add &&
              typed_paint.filter == libliui::core::PaintFilter::blur &&
              typed_paint.c_flags() ==
                  (LIBLIUI_CORE_PAINT_BLEND_ADD |
                   (LIBLIUI_CORE_PAINT_FILTER_BLUR << 2)),
          "typed Paint blend/filter helpers produce the C flag bits");
    typed_paint.set_color_matrix(
        {0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
         1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
         0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
         0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
    check(typed_paint.filter ==
              libliui::core::PaintFilter::color_matrix &&
              typed_paint.c_flags() ==
                  (LIBLIUI_CORE_PAINT_BLEND_ADD |
                   (LIBLIUI_CORE_PAINT_FILTER_COLOR_MATRIX << 2)) &&
              typed_paint.color_matrix[1] == 1.0f,
          "typed Paint color matrix sets the filter and C flag bits");
    libliui::core::Shadow shadow{};
    shadow.color = {0.0f, 0.0f, 0.0f, 0.5f};
    shadow.blur = 4.0f;
    typed_paint.set_shadow(shadow);
    check(typed_paint.filter == libliui::core::PaintFilter::shadow &&
              typed_paint.c_flags() ==
                  (LIBLIUI_CORE_PAINT_BLEND_ADD |
                   (LIBLIUI_CORE_PAINT_FILTER_SHADOW << 2)) &&
              typed_paint.shadow.blur == 4.0f,
          "typed Paint shadow/glow setters set filter bits");
    typed_paint.set_glow(shadow);
    check(typed_paint.filter == libliui::core::PaintFilter::glow &&
              typed_paint.c_flags() ==
                  (LIBLIUI_CORE_PAINT_BLEND_ADD |
                   (LIBLIUI_CORE_PAINT_FILTER_GLOW << 2)),
          "typed Paint glow uses the 3-bit filter field");
    check(!typed_paint.image_tile,
          "typed Paint image tiling defaults off");
    typed_paint.set_image_tile();
    check(typed_paint.image_tile &&
              (typed_paint.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE) != 0,
          "typed Paint image tiling maps to the C flag bit");
    auto axis_tile = libliui::core::Paint::solid(
        libliui::core::Color{0.0f, 0.0f, 1.0f, 1.0f});
    axis_tile.set_image_tile_x();
    check(axis_tile.image_tile_x && !axis_tile.image_tile_y &&
              (axis_tile.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X) != 0 &&
              (axis_tile.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_Y) == 0,
          "typed Paint x-only tiling maps to the C x-tile flag");
    axis_tile.set_image_tile_y();
    check(axis_tile.image_tile_x && axis_tile.image_tile_y &&
              (axis_tile.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X) != 0 &&
              (axis_tile.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_Y) != 0,
          "typed Paint y-only tiling maps to the C y-tile flag");
    typed_paint.set_blend(libliui::core::PaintBlend::xor_mode);
    check((typed_paint.c_flags() & 0x3u) == 3u &&
              (typed_paint.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH) != 0,
          "typed Paint extended blend modes set the high blend bit");
    typed_paint.set_blend(libliui::core::PaintBlend::source_in);
    check((typed_paint.c_flags() & 0x3u) == 0u &&
              (typed_paint.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH) == 0 &&
              (typed_paint.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2) != 0,
          "typed Paint source-in sets the second high blend bit");
    typed_paint.set_blend(libliui::core::PaintBlend::destination_atop);
    check((typed_paint.c_flags() & 0x3u) == 3u &&
              (typed_paint.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH) == 0 &&
              (typed_paint.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2) != 0,
          "typed Paint destination-atop encodes the low and second-high bits");
    typed_paint.set_blend(libliui::core::PaintBlend::copy);
    check((typed_paint.c_flags() & 0x3u) == 0u &&
              (typed_paint.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH) != 0 &&
              (typed_paint.c_flags() &
               LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2) != 0,
          "typed Paint copy encodes all three blend bits");

    Path rounded;
    check(rounded.move_to(20.0f, 0.0f).has_value(),
          "rounded rectangle starts");
    check(rounded.line_to(80.0f, 0.0f).has_value(),
          "rounded rectangle top edge");
    check(rounded.arc_to(100.0f, 0.0f, 100.0f, 20.0f, 20.0f).has_value(),
          "rounded rectangle top-right arc");
    check(rounded.line_to(100.0f, 80.0f).has_value(),
          "rounded rectangle right edge");
    check(rounded.arc_to(100.0f, 100.0f, 80.0f, 100.0f, 20.0f).has_value(),
          "rounded rectangle bottom-right arc");
    check(rounded.line_to(20.0f, 100.0f).has_value(),
          "rounded rectangle bottom edge");
    check(rounded.arc_to(0.0f, 100.0f, 0.0f, 80.0f, 20.0f).has_value(),
          "rounded rectangle bottom-left arc");
    check(rounded.line_to(0.0f, 20.0f).has_value(),
          "rounded rectangle left edge");
    check(rounded.arc_to(0.0f, 0.0f, 20.0f, 0.0f, 20.0f).has_value(),
          "rounded rectangle top-left arc");
    check(rounded.close().has_value(), "rounded rectangle closes");
    auto rounded_bounds = rounded.bounds();
    check(rounded_bounds.has_value() && near(rounded_bounds->x, 0.0f) &&
              near(rounded_bounds->y, 0.0f) &&
              near(rounded_bounds->width, 100.0f) &&
              near(rounded_bounds->height, 100.0f, 0.01f),
          "rounded rectangle bounds cover the four arcs");
    check(rounded.contains(50.0f, 50.0f).value_or(false),
          "rounded rectangle center is filled");
    check(!rounded.contains(1.0f, 1.0f).value_or(true),
          "rounded corner outside the arc is not filled");
    check(rounded.contains(10.0f, 10.0f).value_or(false),
          "rounded corner inside the arc is filled");

    Path rect_shape;
    check(rect_shape.rect(Rect{10.0f, 20.0f, 80.0f, 40.0f}).has_value(),
          "rect convenience emits a rectangle");
    auto rect_shape_bounds = rect_shape.bounds();
    check(rect_shape_bounds.has_value() &&
              near(rect_shape_bounds->x, 10.0f) &&
              near(rect_shape_bounds->y, 20.0f) &&
              near(rect_shape_bounds->width, 80.0f) &&
              near(rect_shape_bounds->height, 40.0f),
          "rect convenience has the requested bounds");
    check(rect_shape.contains(50.0f, 40.0f).value_or(false) &&
              !rect_shape.contains(5.0f, 40.0f).value_or(true),
          "rect convenience fills its interior");

    Path ellipse_shape;
    check(ellipse_shape.ellipse(50.0f, 50.0f, 30.0f, 20.0f).has_value(),
          "ellipse convenience emits an ellipse");
    auto ellipse_shape_bounds = ellipse_shape.bounds();
    check(ellipse_shape_bounds.has_value() &&
              near(ellipse_shape_bounds->x, 20.0f, 0.01f) &&
              near(ellipse_shape_bounds->y, 30.0f, 0.01f) &&
              near(ellipse_shape_bounds->width, 60.0f, 0.01f) &&
              near(ellipse_shape_bounds->height, 40.0f, 0.01f),
          "ellipse convenience has the requested bounds");
    check(ellipse_shape.contains(50.0f, 50.0f).value_or(false) &&
              !ellipse_shape.contains(22.0f, 32.0f).value_or(true),
          "ellipse convenience fills its interior");

    Path circle_shape;
    check(circle_shape.circle(50.0f, 50.0f, 25.0f).has_value(),
          "circle convenience emits a circle");
    auto circle_shape_bounds = circle_shape.bounds();
    check(circle_shape_bounds.has_value() &&
              near(circle_shape_bounds->x, 25.0f, 0.01f) &&
              near(circle_shape_bounds->y, 25.0f, 0.01f) &&
              near(circle_shape_bounds->width, 50.0f, 0.01f) &&
              near(circle_shape_bounds->height, 50.0f, 0.01f),
          "circle convenience has the requested bounds");
    check(circle_shape.contains(50.0f, 50.0f).value_or(false) &&
              !circle_shape.contains(20.0f, 20.0f).value_or(true),
          "circle convenience fills its interior");

    Path rounded_shape;
    check(rounded_shape.rounded_rect(Rect{0.0f, 0.0f, 100.0f, 100.0f},
                                     20.0f)
              .has_value(),
          "rounded_rect convenience emits a rounded rectangle");
    auto rounded_shape_bounds = rounded_shape.bounds();
    check(rounded_shape_bounds.has_value() &&
              near(rounded_shape_bounds->x, 0.0f) &&
              near(rounded_shape_bounds->y, 0.0f) &&
              near(rounded_shape_bounds->width, 100.0f) &&
              near(rounded_shape_bounds->height, 100.0f, 0.01f),
          "rounded_rect convenience has the requested bounds");
    check(rounded_shape.contains(50.0f, 50.0f).value_or(false) &&
              !rounded_shape.contains(1.0f, 1.0f).value_or(true) &&
              rounded_shape.contains(10.0f, 10.0f).value_or(false),
          "rounded_rect convenience clips its corners");

    Path clamped_rounded;
    check(clamped_rounded.rounded_rect(Rect{0.0f, 0.0f, 20.0f, 10.0f},
                                       100.0f)
              .has_value(),
          "rounded_rect convenience clamps an excessive radius");
    auto clamped_bounds = clamped_rounded.bounds();
    check(clamped_bounds.has_value() &&
              near(clamped_bounds->width, 20.0f) &&
              near(clamped_bounds->height, 10.0f) &&
              clamped_rounded.contains(10.0f, 5.0f).value_or(false) &&
              !clamped_rounded.contains(0.5f, 0.5f).value_or(true),
          "clamped rounded rect keeps its outer bounds and cut corners");

    Path arc_shape;
    check(arc_shape.arc(50.0f, 50.0f, 25.0f, 0.0f,
                        std::numbers::pi * 0.5f)
              .has_value(),
          "arc convenience emits an open arc");
    auto arc_shape_bounds = arc_shape.bounds();
    check(arc_shape_bounds.has_value() &&
              near(arc_shape_bounds->x, 50.0f, 0.01f) &&
              near(arc_shape_bounds->y, 50.0f, 0.01f) &&
              near(arc_shape_bounds->width, 25.0f, 0.01f) &&
              near(arc_shape_bounds->height, 25.0f, 0.01f),
          "arc convenience bounds cover the quarter arc");
    check(arc_shape.close().has_value(),
          "arc convenience leaves an open subpath");

    Path negative_arc;
    check(negative_arc.arc(50.0f, 50.0f, 25.0f, 0.0f,
                           -std::numbers::pi * 0.5f)
              .has_value(),
          "arc convenience accepts a negative sweep");
    auto negative_arc_bounds = negative_arc.bounds();
    check(negative_arc_bounds.has_value() &&
              near(negative_arc_bounds->x, 50.0f, 0.01f) &&
              near(negative_arc_bounds->y, 25.0f, 0.01f) &&
              near(negative_arc_bounds->width, 25.0f, 0.01f) &&
              near(negative_arc_bounds->height, 25.0f, 0.01f),
          "negative arc sweep covers the opposite quadrant");

    Path connected_arc;
    check(connected_arc.move_to(0.0f, 0.0f).has_value() &&
              connected_arc.line_to(10.0f, 0.0f).has_value() &&
              connected_arc.arc(10.0f, 0.0f, 5.0f, 0.0f,
                                std::numbers::pi * 0.5f)
                  .has_value(),
          "arc convenience connects to an open subpath");
    auto connected_bounds = connected_arc.bounds();
    check(connected_bounds.has_value() &&
              near(connected_bounds->x, 0.0f) &&
              near(connected_bounds->y, 0.0f) &&
              near(connected_bounds->width, 15.0f, 0.01f) &&
              near(connected_bounds->height, 5.0f, 0.01f),
          "connected arc bounds include the connector line");

    Path arc_negative;
    check(arc_negative.move_to(0.0f, 0.0f).has_value(),
          "arc validation starts");
    check(!arc_negative
               .arc_to(10.0f, 0.0f, 10.0f, 10.0f, -1.0f)
               .has_value(),
          "negative arc radius is rejected");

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

    auto alpha_at = [](const libliui::geom::Mask &mask, double x,
                       double y) -> int {
        const int px = static_cast<int>(std::floor((x - mask.origin_x) *
                                                   mask.scale));
        const int py = static_cast<int>(std::floor((y - mask.origin_y) *
                                                   mask.scale));
        if (px < 0 || py < 0 || px >= static_cast<int>(mask.width) ||
            py >= static_cast<int>(mask.height)) {
            return 0;
        }
        return mask.alpha[static_cast<std::size_t>(py) * mask.width + px];
    };

    libliui::geom::Path mask_rect;
    mask_rect.move_to(0.0, 0.0);
    mask_rect.line_to(10.0, 0.0);
    mask_rect.line_to(10.0, 10.0);
    mask_rect.line_to(0.0, 10.0);
    mask_rect.close();
    auto rect_mask = libliui::geom::rasterize_fill(mask_rect, 1.0);
    check(rect_mask.has_value(), "rectangle produces a fill mask");
    if (rect_mask.has_value()) {
        check(alpha_at(*rect_mask, 5.0, 5.0) == 255,
              "rectangle mask is opaque inside");
        check(alpha_at(*rect_mask, -1.0, 5.0) == 0,
              "rectangle mask is transparent outside");
        check(alpha_at(*rect_mask, 0.0, 5.0) > 0,
              "rectangle mask includes the left boundary");
    }

    libliui::geom::Path mask_hole;
    mask_hole.move_to(0.0, 0.0);
    mask_hole.line_to(20.0, 0.0);
    mask_hole.line_to(20.0, 20.0);
    mask_hole.line_to(0.0, 20.0);
    mask_hole.close();
    mask_hole.move_to(5.0, 5.0);
    mask_hole.line_to(5.0, 15.0);
    mask_hole.line_to(15.0, 15.0);
    mask_hole.line_to(15.0, 5.0);
    mask_hole.close();
    auto hole_mask = libliui::geom::rasterize_fill(mask_hole, 1.0);
    check(hole_mask.has_value(), "hole path produces a fill mask");
    if (hole_mask.has_value()) {
        check(alpha_at(*hole_mask, 10.0, 10.0) == 0,
              "opposite-winding inner contour is a mask hole");
        check(alpha_at(*hole_mask, 2.0, 2.0) == 255,
              "mask ring is opaque outside the hole");
    }
    mask_hole.set_fill_rule(libliui::geom::FillRule::even_odd);
    auto even_odd_mask = libliui::geom::rasterize_fill(mask_hole, 1.0);
    check(even_odd_mask.has_value(), "even-odd path produces a fill mask");
    if (even_odd_mask.has_value()) {
        check(alpha_at(*even_odd_mask, 2.0, 2.0) == 255,
              "even-odd mask keeps the ring");
    }

    auto scaled_mask = libliui::geom::rasterize_fill(mask_rect, 2.0);
    check(scaled_mask.has_value() && scaled_mask->width > 20,
          "mask resolution follows the target scale");
    if (scaled_mask.has_value()) {
        check(alpha_at(*scaled_mask, 5.0, 5.0) == 255,
              "scaled mask is opaque inside the shape");
    }

    auto moved_mask = libliui::geom::rasterize_fill(
        mask_rect, 1.0, libliui::geom::Affine::translation(30.0, 40.0));
    check(moved_mask.has_value(), "translated path produces a fill mask");
    if (moved_mask.has_value()) {
        check(alpha_at(*moved_mask, 35.0, 45.0) == 255,
              "translated path mask lands at the transformed position");
        check(alpha_at(*moved_mask, 5.0, 5.0) == 0,
              "translated path leaves the original position empty");
    }

    libliui::geom::Path stroke_line;
    stroke_line.move_to(0.0, 10.0);
    stroke_line.line_to(20.0, 10.0);
    auto stroke = libliui::geom::rasterize_stroke(stroke_line, 2.0, 1.0);
    check(stroke.has_value(), "an open line produces a stroke mask");
    if (stroke.has_value()) {
        check(alpha_at(*stroke, 10.0, 10.0) == 255,
              "stroke center is opaque");
        check(alpha_at(*stroke, 10.0, 13.0) == 0,
              "stroke mask stays near the line");
        check(alpha_at(*stroke, 0.1, 10.0) > 200,
              "open stroke gets a round cap");
    }
    auto translated_stroke = libliui::geom::rasterize_stroke(
        stroke_line, 2.0, 1.0,
        libliui::geom::Affine::translation(10.0, 20.0));
    check(translated_stroke.has_value(),
          "translated stroke produces a mask");
    if (translated_stroke.has_value()) {
        check(alpha_at(*translated_stroke, 20.0, 30.0) == 255,
              "translated stroke is opaque at its new center");
    }

    libliui::geom::StrokeStyle cap_style;
    cap_style.width = 4.0;
    cap_style.cap = libliui::geom::StrokeCap::butt;
    auto butt_cap =
        libliui::geom::rasterize_stroke(stroke_line, cap_style, 1.0);
    check(butt_cap.has_value(), "butt cap style produces a mask");
    if (butt_cap.has_value()) {
        check(alpha_at(*butt_cap, -0.5, 10.0) == 0,
              "butt cap does not extend beyond the endpoint");
    }
    cap_style.cap = libliui::geom::StrokeCap::round;
    auto round_cap =
        libliui::geom::rasterize_stroke(stroke_line, cap_style, 1.0);
    check(round_cap.has_value(), "round cap style produces a mask");
    if (round_cap.has_value()) {
        check(alpha_at(*round_cap, -0.5, 10.0) > 0,
              "round cap extends beyond the endpoint");
    }
    cap_style.cap = libliui::geom::StrokeCap::square;
    auto square_cap =
        libliui::geom::rasterize_stroke(stroke_line, cap_style, 1.0);
    check(square_cap.has_value(), "square cap style produces a mask");
    if (square_cap.has_value()) {
        check(alpha_at(*square_cap, -1.8, 10.0) > 0,
              "square cap extends by half the stroke width");
    }

    libliui::geom::Path corner;
    corner.move_to(0.0, 0.0);
    corner.line_to(20.0, 0.0);
    corner.line_to(20.0, 20.0);
    libliui::geom::StrokeStyle cap_round;
    cap_round.width = 4.0;
    cap_round.cap = libliui::geom::StrokeCap::butt;
    cap_round.join = libliui::geom::StrokeJoin::bevel;
    auto bevel_join =
        libliui::geom::rasterize_stroke(corner, cap_round, 1.0);
    check(bevel_join.has_value(), "bevel join produces a mask");
    if (bevel_join.has_value()) {
        check(alpha_at(*bevel_join, 21.5, -1.5) == 0,
              "bevel join leaves the outer miter corner empty");
    }
    cap_round.join = libliui::geom::StrokeJoin::miter;
    auto miter_join =
        libliui::geom::rasterize_stroke(corner, cap_round, 1.0);
    check(miter_join.has_value(), "miter join produces a mask");
    if (miter_join.has_value()) {
        check(alpha_at(*miter_join, 21.5, -1.5) > 0,
              "miter join fills the outer corner");
    }

    libliui::geom::Path closed_square;
    closed_square.move_to(0.0, 0.0);
    closed_square.line_to(20.0, 0.0);
    closed_square.line_to(20.0, 20.0);
    closed_square.line_to(0.0, 20.0);
    closed_square.close();
    auto ring_stroke = libliui::geom::rasterize_stroke(
        closed_square, libliui::geom::StrokeStyle{4.0,
                                                   libliui::geom::StrokeCap::butt,
                                                   libliui::geom::StrokeJoin::miter,
                                                   4.0},
        1.0);
    check(ring_stroke.has_value(), "closed contour stroke produces a mask");
    if (ring_stroke.has_value()) {
        check(alpha_at(*ring_stroke, 10.0, 10.0) == 0,
              "closed contour stroke leaves its interior empty");
        check(alpha_at(*ring_stroke, 0.5, 10.0) > 200,
              "closed contour stroke covers its edge band");
    }

    libliui::geom::Path dashed_line;
    dashed_line.move_to(0.0, 10.0);
    dashed_line.line_to(40.0, 10.0);
    libliui::geom::StrokeStyle dash_style;
    dash_style.width = 2.0;
    dash_style.cap = libliui::geom::StrokeCap::butt;
    dash_style.join = libliui::geom::StrokeJoin::bevel;
    dash_style.dashes = {10.0, 5.0};
    auto dashed_stroke =
        libliui::geom::rasterize_stroke(dashed_line, dash_style, 1.0);
    check(dashed_stroke.has_value(),
          "dashed line produces a stroke mask");
    if (dashed_stroke.has_value()) {
        check(alpha_at(*dashed_stroke, 5.0, 10.0) > 200 &&
                  alpha_at(*dashed_stroke, 12.0, 10.0) == 0,
              "dash pattern alternates opaque and gap segments");
        check(alpha_at(*dashed_stroke, 17.0, 10.0) > 200 &&
                  alpha_at(*dashed_stroke, 27.0, 10.0) == 0,
              "dash pattern repeats along the path");
    }

    dash_style.dash_offset = 5.0;
    auto offset_dash =
        libliui::geom::rasterize_stroke(dashed_line, dash_style, 1.0);
    check(offset_dash.has_value(),
          "dash offset produces a stroke mask");
    if (offset_dash.has_value()) {
        check(alpha_at(*offset_dash, 2.0, 10.0) > 200 &&
                  alpha_at(*offset_dash, 7.0, 10.0) == 0 &&
                  alpha_at(*offset_dash, 15.0, 10.0) > 200,
              "positive dash offset shifts the pattern phase");
    }

    dash_style.dash_offset = 0.0;
    dash_style.dashes = {10.0};
    auto odd_dash =
        libliui::geom::rasterize_stroke(dashed_line, dash_style, 1.0);
    check(odd_dash.has_value(), "odd dash count produces a stroke mask");
    if (odd_dash.has_value()) {
        check(alpha_at(*odd_dash, 5.0, 10.0) > 200 &&
                  alpha_at(*odd_dash, 15.0, 10.0) == 0 &&
                  alpha_at(*odd_dash, 25.0, 10.0) > 200,
              "odd dash counts repeat to form an even pattern");
    }

    libliui::geom::StrokeStyle seam_style;
    seam_style.width = 4.0;
    seam_style.cap = libliui::geom::StrokeCap::butt;
    seam_style.join = libliui::geom::StrokeJoin::miter;
    seam_style.dashes = {15.0, 5.0};
    seam_style.dash_offset = 5.0;
    auto seam_stroke = libliui::geom::rasterize_stroke(
        closed_square, seam_style, 1.0);
    check(seam_stroke.has_value(),
          "closed dashed stroke crossing the seam produces a mask");
    if (seam_stroke.has_value()) {
        check(alpha_at(*seam_stroke, 3.0, 0.0) > 200 &&
                  alpha_at(*seam_stroke, 0.0, 3.0) > 200 &&
                  alpha_at(*seam_stroke, -1.5, -1.5) > 0,
              "closed dashed seam keeps its join across the start point");
    }

    if (failures != 0) {
        return 1;
    }
    std::printf("Path core test passed\n");
    return 0;
}
