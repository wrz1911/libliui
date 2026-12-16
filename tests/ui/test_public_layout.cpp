#include <array>
#include <cstdio>
#include <vector>

#include "libliui/ui/layout.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool near(float a, float b) {
    return a > b - 0.01f && a < b + 0.01f;
}

} // namespace

int main() {
    using namespace libliui::ui;
    namespace core = libliui::core;

    check(near(minimum_hit_target, 28.0f), "minimum hit target");
    std::array<LayoutItem, 4> items{};
    for (LayoutItem &item : items) {
        item.width = 100.0f;
        item.height = 40.0f;
    }
    LayoutFlowOptions flow_options;
    flow_options.gap = 8.0f;
    flow_options.cross_gap = 10.0f;
    auto flow = flow_layout(core::Rect{10.0f, 20.0f, 300.0f, 200.0f},
                            std::span<const LayoutItem>(items), flow_options);
    check(flow.has_value(), "flow layout succeeds");
    if (flow) {
        check(flow->rects.size() == 4 && near(flow->rects[0].x, 10.0f) &&
                  near(flow->rects[0].y, 20.0f) &&
                  near(flow->rects[1].x, 118.0f) &&
                  near(flow->rects[2].x, 10.0f) &&
                  near(flow->rects[2].y, 70.0f) &&
                  !overlaps(flow->rects[0], flow->rects[1]),
              "flow positions and non-overlap");
    }

    LayoutGridOptions grid_options;
    grid_options.columns = 2;
    grid_options.gap = 10.0f;
    grid_options.row_gap = 10.0f;
    auto grid = grid_layout(core::Rect{0.0f, 0.0f, 300.0f, 200.0f},
                            std::span<const LayoutItem>(items.data(), 3),
                            grid_options);
    check(grid.has_value() && grid->rects.size() == 3 &&
              !overlaps(grid->rects[0], grid->rects[1]) &&
              grid->rects[2].y > grid->rects[0].y,
          "grid wraps rows without overlap");

    auto compact = width_class(500.0f);
    auto medium = width_class(700.0f);
    auto expanded = width_class(1000.0f);
    check(compact && *compact == LayoutWidthClass::compact, "compact class");
    check(medium && *medium == LayoutWidthClass::medium, "medium class");
    check(expanded && *expanded == LayoutWidthClass::expanded,
          "expanded class");

    auto floating = place_floating(core::Rect{100.0f, 100.0f, 100.0f, 40.0f},
                                   LayoutSize{80.0f, 60.0f},
                                   core::Rect{0.0f, 0.0f, 400.0f, 300.0f},
                                   8.0f, true);
    check(floating && near(floating->x, 110.0f) &&
              near(floating->y, 148.0f),
          "place floating below anchor");

    auto snapped = snap_to_pixel(core::Rect{1.2f, 1.2f, 10.1f, 10.1f}, 2.0f);
    check(snapped && near(snapped->x, 1.0f) &&
              near(snapped->width, 10.5f),
          "snap to physical pixel");
    check(!snap_to_pixel(core::Rect{0.0f, 0.0f, 1.0f, 1.0f}, 0.0f).has_value(),
          "snap rejects zero scale");
    check(overlaps(core::Rect{0.0f, 0.0f, 10.0f, 10.0f},
                   core::Rect{5.0f, 5.0f, 10.0f, 10.0f}),
          "overlap detection");
    const std::vector<core::Rect> no_overlap_rects{
        core::Rect{0.0f, 0.0f, 10.0f, 10.0f},
        core::Rect{20.0f, 0.0f, 10.0f, 10.0f},
    };
    check(!find_overlap(no_overlap_rects).has_value(), "no overlap");
    return failures == 0 ? 0 : 1;
}
