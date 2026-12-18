#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>
#include <limits>
#include <string>
#include <vector>

#include "ui/layout.hpp"

namespace {

using libliui::ui::Rect;
using libliui::ui::Size;
using namespace libliui::ui::layout;

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool near(float a, float b, float epsilon = 0.01f) {
    return std::abs(a - b) <= epsilon;
}

bool no_overlap(const Result &result) {
    return !find_overlap(result.rects).has_value();
}

std::string snapshot(const Result &result) {
    std::string out;
    for (const Rect &rect : result.rects) {
        out += std::format("{:.2f},{:.2f},{:.2f},{:.2f};", rect.x, rect.y, rect.w, rect.h);
    }
    out += std::format("cw={:.2f};ch={:.2f};ov={}", result.content_width, result.content_height,
                       result.overflow ? 1 : 0);
    return out;
}

Item fixed(float width, float height) {
    return Item{.width = width, .height = height};
}

} // namespace

int main() {
    const Rect bounds{10.0f, 20.0f, 300.0f, 200.0f};
    const std::vector<Item> buttons{
        fixed(100, 40), fixed(100, 40), fixed(100, 40), fixed(100, 40),
    };

    FlowOptions wrap_options;
    wrap_options.gap = 8.0f;
    wrap_options.cross_gap = 10.0f;
    const Result wrapped = flow(bounds, buttons, wrap_options);
    check(wrapped.rects.size() == buttons.size(), "row wrap returns all items");
    check(no_overlap(wrapped), "wrapped rows never overlap");
    check(!wrapped.overflow, "wrapped rows fit the bounds");
    check(near(wrapped.rects[0].x, 10.0f) && near(wrapped.rects[0].y, 20.0f), "first row position");
    check(near(wrapped.rects[1].x, 118.0f), "row gap");
    check(near(wrapped.rects[2].x, 10.0f) && near(wrapped.rects[2].y, 70.0f), "wrap to the next row");
    check(near(wrapped.rects[3].x, 118.0f), "second row gap");

    // A narrower container produces more rows, still without overlaps.
    FlowOptions narrow_options = wrap_options;
    Result narrow;
    for (float width : {180.0f, 240.0f, 300.0f, 420.0f}) {
        narrow = flow(Rect{10.0f, 20.0f, width, 400.0f}, buttons, narrow_options);
        check(no_overlap(narrow), "narrow container has no overlaps");
    }
    const Result wide = flow(Rect{10.0f, 20.0f, 520.0f, 400.0f}, buttons, narrow_options);
    check(near(wide.rects[3].y, wide.rects[0].y), "wide container keeps one row");
    const Result stacked = flow(Rect{10.0f, 20.0f, 180.0f, 400.0f}, buttons, narrow_options);
    check(stacked.rects[1].y > stacked.rects[0].y, "narrow container stacks items");

    FlowOptions grow_options;
    grow_options.gap = 8.0f;
    const std::vector<Item> grow_items{
        Item{.width = 100, .height = 40, .grow = 1},
        Item{.width = 100, .height = 40, .grow = 1},
    };
    const Result grown = flow(Rect{0, 0, 500, 100}, grow_items, grow_options);
    check(no_overlap(grown), "grow layout keeps gaps");
    check(near(grown.rects[0].w, 246.0f), "first grow share");
    check(near(grown.rects[1].w, 246.0f), "second grow share");
    check(near(grown.rects[1].x, 254.0f), "grow layout position");

    FlowOptions shrink_options;
    shrink_options.gap = 8.0f;
    shrink_options.wrap = false;
    const std::vector<Item> shrink_items{
        Item{.width = 200, .height = 40, .shrink = 1, .min_width = 80},
        Item{.width = 200, .height = 40, .shrink = 1, .min_width = 80},
    };
    const Result shrunk = flow(Rect{0, 0, 250, 100}, shrink_items, shrink_options);
    check(no_overlap(shrunk), "shrink layout keeps gaps");
    check(!shrunk.overflow, "shrink reaches the available width");
    check(near(shrunk.rects[0].w, 121.0f) && near(shrunk.rects[1].w, 121.0f), "shrink shares");
    check(near(shrunk.rects[1].x, 129.0f), "shrink position");

    FlowOptions grow_wrap_options;
    grow_wrap_options.gap = 8.0f;
    const std::vector<Item> grow_wrap_items{
        Item{.width = 260, .height = 40, .grow = 1},
        Item{.width = 260, .height = 40, .grow = 1},
    };
    const Result grow_wrapped = flow(Rect{0, 0, 400, 200}, grow_wrap_items, grow_wrap_options);
    check(no_overlap(grow_wrapped), "grown wrapped rows do not overlap");
    check(near(grow_wrapped.rects[0].w, 400.0f) && near(grow_wrapped.rects[1].w, 400.0f),
          "wrapped grow items fill their own rows");
    check(grow_wrapped.rects[1].y > grow_wrapped.rects[0].y, "grow items wrapped vertically");

    const std::vector<Item> grid_items{
        fixed(10, 30), fixed(10, 80), fixed(10, 50), fixed(10, 40), fixed(10, 60),
    };
    GridOptions grid_options;
    grid_options.min_cell_width = 150.0f;
    grid_options.gap = 10.0f;
    grid_options.row_gap = 10.0f;
    const Result grid = libliui::ui::layout::grid(Rect{0, 0, 500, 500}, grid_items, grid_options);
    check(grid.rects.size() == grid_items.size(), "grid returns all items");
    check(no_overlap(grid), "grid cells never overlap");
    check(near(grid.rects[0].w, 160.0f), "grid cell width");
    check(near(grid.rects[2].x, 340.0f), "grid third column");
    check(near(grid.rects[3].y, 90.0f), "grid next row");
    check(near(grid.content_height, 150.0f), "grid content height");

    GridOptions wide_grid_options = grid_options;
    const Result wide_grid = libliui::ui::layout::grid(Rect{0, 0, 1000, 500}, grid_items, wide_grid_options);
    check(near(wide_grid.rects[0].w, 192.0f), "wide grid uses all five columns");
    check(near(wide_grid.rects[4].y, 0.0f), "wide grid fits one row");

    GridOptions narrow_grid_options = grid_options;
    const Result narrow_grid =
        libliui::ui::layout::grid(Rect{0, 0, 200, 250}, grid_items, narrow_grid_options);
    check(near(narrow_grid.rects[1].y, 40.0f), "narrow grid wraps rows");
    check(narrow_grid.overflow, "narrow grid detects vertical overflow");

    GridOptions fixed_rows = grid_options;
    fixed_rows.row_height = 80.0f;
    const std::vector<Item> row_items{fixed(10, 30), fixed(10, 50)};
    const Result fixed_grid = libliui::ui::layout::grid(Rect{0, 0, 500, 500}, row_items, fixed_rows);
    check(near(fixed_grid.content_height, 80.0f), "grid row height minimum");
    check(near(fixed_grid.rects[0].h, 80.0f), "grid stretches cells to row height");

    GridOptions snapping_grid = grid_options;
    snapping_grid.pixel_scale = 1.5f;
    const Result snapped_grid =
        libliui::ui::layout::grid(Rect{11.3f, 17.4f, 333.7f, 400.0f}, grid_items, snapping_grid);
    check(no_overlap(snapped_grid), "snapped grid never overlaps");

    bool saw_flow_context = false;
    bool saw_flow_remeasure = false;
    std::vector<MeasuredItem> measured_flow;
    measured_flow.reserve(3);
    MeasuredItem first_measured;
    first_measured.measure = [&](MeasureContext context) {
        if (!saw_flow_context) {
            saw_flow_context = near(context.max_width, 290.0f) && near(context.max_height, 380.0f);
        } else {
            saw_flow_remeasure = near(context.max_width, 100.0f) && near(context.max_height, 380.0f);
        }
        return Size{100, context.max_width > 200.0f ? 80.0f : 40.0f};
    };
    measured_flow.push_back(std::move(first_measured));
    MeasuredItem second_measured;
    second_measured.measure = [](MeasureContext context) {
        return Size{100, context.max_height > 300.0f ? 30.0f : 20.0f};
    };
    measured_flow.push_back(std::move(second_measured));
    MeasuredItem fallback_measured;
    fallback_measured.item = fixed(50, 20);
    measured_flow.push_back(std::move(fallback_measured));
    FlowOptions measured_flow_options;
    measured_flow_options.gap = 8.0f;
    measured_flow_options.padding = Insets{5, 10, 5, 10};
    Result measured_flow_result =
        flow_measured(Rect{10, 20, 300, 400}, measured_flow, measured_flow_options);
    check(saw_flow_context, "flow measurement context uses padded content box");
    check(saw_flow_remeasure, "flow remeasurement context uses allocated width");
    check(measured_flow_result.rects.size() == 3 && no_overlap(measured_flow_result),
          "measured flow keeps items and gaps");
    check(near(measured_flow_result.rects[0].y, 30.0f) &&
              near(measured_flow_result.rects[0].w, 100.0f) &&
              near(measured_flow_result.rects[0].h, 40.0f),
          "measured flow uses remeasured first item height");
    check(near(measured_flow_result.rects[1].h, 30.0f), "measured flow uses measured second item");
    check(near(measured_flow_result.rects[2].w, 50.0f) &&
              near(measured_flow_result.rects[2].h, 20.0f),
          "measured flow falls back to item size");

    std::vector<MeasureContext> shrink_contexts_a, shrink_contexts_b;
    std::vector<MeasuredItem> shrunk_flow;
    shrunk_flow.reserve(2);
    for (std::size_t i = 0; i < 2; ++i) {
        MeasuredItem item;
        item.item.shrink = 1.0f;
        item.item.min_width = 50.0f;
        item.measure = [&, i](MeasureContext context) {
            (i == 0 ? shrink_contexts_a : shrink_contexts_b).push_back(context);
            return Size{100, context.max_width >= 100.0f ? 10.0f : 20.0f};
        };
        shrunk_flow.push_back(std::move(item));
    }
    FlowOptions remeasure_shrink_options;
    remeasure_shrink_options.gap = 10.0f;
    remeasure_shrink_options.wrap = false;
    const Result shrunk_result =
        flow_measured(Rect{0, 0, 150, 200}, shrunk_flow, remeasure_shrink_options);
    check(shrunk_result.rects.size() == 2 && no_overlap(shrunk_result),
          "compressed measured flow keeps items");
    check(shrink_contexts_a.size() == 2 && shrink_contexts_b.size() == 2,
          "flow measures compressed items twice");
    check(shrink_contexts_a.size() == 2 && near(shrink_contexts_a[0].max_width, 150.0f) &&
              near(shrink_contexts_a[1].max_width, 70.0f),
          "flow passes allocated compressed width to remeasure");
    check(near(shrunk_result.rects[0].w, 70.0f) && near(shrunk_result.rects[1].w, 70.0f) &&
              near(shrunk_result.rects[0].h, 20.0f) && near(shrunk_result.rects[1].h, 20.0f),
          "compressed text height is recomputed after shrink");

    std::vector<MeasureContext> grow_contexts;
    std::vector<MeasuredItem> grown_flow;
    grown_flow.reserve(2);
    for (std::size_t i = 0; i < 2; ++i) {
        MeasuredItem item;
        item.item.grow = 1.0f;
        item.measure = [&, i](MeasureContext context) {
            if (i == 0) {
                grow_contexts.push_back(context);
            }
            return Size{50, context.max_width >= 100.0f ? 10.0f : 20.0f};
        };
        grown_flow.push_back(std::move(item));
    }
    FlowOptions remeasure_grow_options;
    remeasure_grow_options.gap = 10.0f;
    remeasure_grow_options.wrap = false;
    const Result grown_result =
        flow_measured(Rect{0, 0, 200, 200}, grown_flow, remeasure_grow_options);
    check(grow_contexts.size() == 2 && near(grow_contexts[0].max_width, 200.0f) &&
              near(grow_contexts[1].max_width, 95.0f),
          "flow passes allocated grown width to remeasure");
    check(near(grown_result.rects[0].w, 95.0f) && near(grown_result.rects[1].w, 95.0f) &&
              near(grown_result.rects[0].h, 20.0f) && near(grown_result.rects[1].h, 20.0f),
          "grown text height is recomputed after extra space allocation");

    std::vector<MeasureContext> column_contexts_a, column_contexts_b;
    std::vector<MeasuredItem> column_flow;
    column_flow.reserve(2);
    for (std::size_t i = 0; i < 2; ++i) {
        MeasuredItem item;
        item.item.shrink = 1.0f;
        item.item.min_height = 50.0f;
        item.measure = [&, i](MeasureContext context) {
            (i == 0 ? column_contexts_a : column_contexts_b).push_back(context);
            return Size{context.max_height >= 100.0f ? 100.0f : 40.0f, 100.0f};
        };
        column_flow.push_back(std::move(item));
    }
    FlowOptions remeasure_column_options;
    remeasure_column_options.direction = Direction::column;
    remeasure_column_options.gap = 10.0f;
    remeasure_column_options.wrap = false;
    const Result column_result =
        flow_measured(Rect{0, 0, 200, 150}, column_flow, remeasure_column_options);
    check(column_contexts_a.size() == 2 && column_contexts_b.size() == 2,
          "column flow measures compressed items twice");
    check(column_contexts_a.size() == 2 && near(column_contexts_a[0].max_height, 150.0f) &&
              near(column_contexts_a[1].max_height, 70.0f),
          "column flow passes allocated compressed height to remeasure");
    check(near(column_result.rects[0].w, 40.0f) && near(column_result.rects[1].w, 40.0f) &&
              near(column_result.rects[0].h, 70.0f) && near(column_result.rects[1].h, 70.0f),
          "column cross size is recomputed after compressed height allocation");

    std::vector<MeasureContext> grid_contexts;
    std::vector<MeasuredItem> measured_grid;
    measured_grid.reserve(3);
    for (std::size_t i = 0; i < 3; ++i) {
        MeasuredItem item;
        item.measure = [&, i](MeasureContext context) {
            if (i == 0) {
                grid_contexts.push_back(context);
            }
            return Size{0, context.max_width > 100.0f ? 70.0f : 30.0f};
        };
        measured_grid.push_back(std::move(item));
    }
    GridOptions measured_grid_options;
    measured_grid_options.min_cell_width = 150.0f;
    measured_grid_options.gap = 10.0f;
    measured_grid_options.row_gap = 10.0f;
    Result measured_grid_result =
        grid_measured(Rect{0, 0, 500, 500}, measured_grid, measured_grid_options);
    check(grid_contexts.size() == 2 && near(grid_contexts[0].max_width, 160.0f) &&
              near(grid_contexts[0].max_height, 500.0f),
          "grid measurement context uses cell width");
    check(near(grid_contexts[1].max_width, 160.0f) &&
              near(grid_contexts[1].max_height, 70.0f),
          "grid remeasurement uses allocated row height");
    check(measured_grid_result.rects.size() == 3 && no_overlap(measured_grid_result),
          "measured grid returns all items");
    check(near(measured_grid_result.rects[0].w, 160.0f) &&
              near(measured_grid_result.rects[0].h, 70.0f),
          "measured grid uses cell width and measured height");

    std::vector<MeasureContext> row_height_contexts;
    std::vector<MeasuredItem> row_height_grid;
    MeasuredItem row_height_item;
    row_height_item.measure = [&](MeasureContext context) {
        row_height_contexts.push_back(context);
        return Size{0, row_height_contexts.size() == 1 ? 20.0f : 35.0f};
    };
    row_height_grid.push_back(std::move(row_height_item));
    MeasuredItem row_height_static;
    row_height_static.item.height = 30.0f;
    row_height_grid.push_back(std::move(row_height_static));
    GridOptions row_height_options;
    row_height_options.columns = 2;
    row_height_options.gap = 10.0f;
    row_height_options.row_gap = 0.0f;
    const Result row_height_result =
        grid_measured(Rect{0, 0, 800, 300}, row_height_grid, row_height_options);
    check(row_height_contexts.size() == 2 &&
              near(row_height_contexts[0].max_height, 300.0f) &&
              near(row_height_contexts[1].max_height, 30.0f),
          "grid row-height propagation reaches remeasurement");
    check(row_height_result.rects.size() == 2 &&
              near(row_height_result.rects[0].h, 35.0f) &&
              near(row_height_result.rects[1].h, 35.0f),
          "grid uses remeasured height after row allocation");

    FlowOptions stretch_options;
    stretch_options.stretch = true;
    const std::vector<Item> stretch_items{fixed(80, 30), fixed(80, 50)};
    const Result stretched = flow(Rect{0, 0, 300, 100}, stretch_items, stretch_options);
    check(near(stretched.rects[0].h, 50.0f) && near(stretched.rects[1].h, 50.0f),
          "stretch cross axis");
    const Result unstretched = flow(Rect{0, 0, 300, 100}, stretch_items, FlowOptions{});
    check(near(unstretched.rects[0].h, 30.0f) && near(unstretched.rects[1].h, 50.0f),
          "stretch off keeps item heights");

    FlowOptions align_options;
    align_options.gap = 0.0f;
    align_options.align = CrossAlign::center;
    const Result centered = flow(Rect{0, 0, 300, 100}, stretch_items, align_options);
    check(near(centered.rects[0].y, 10.0f) && near(centered.rects[1].y, 0.0f),
          "center cross alignment");
    align_options.align = CrossAlign::end;
    const Result bottomed = flow(Rect{0, 0, 300, 100}, stretch_items, align_options);
    check(near(bottomed.rects[0].y, 20.0f), "end cross alignment");

    const std::vector<Item> justify_items{fixed(80, 20), fixed(80, 20)};
    FlowOptions justify_options;
    justify_options.gap = 8.0f;
    justify_options.wrap = false;
    const Result justified_start = flow(Rect{0, 0, 300, 100}, justify_items, justify_options);
    check(near(justified_start.rects[0].x, 0.0f) && near(justified_start.rects[1].x, 88.0f),
          "justify start keeps main axis at origin");
    justify_options.justify = Justify::center;
    const Result justified_center = flow(Rect{0, 0, 300, 100}, justify_items, justify_options);
    check(near(justified_center.rects[0].x, 66.0f) && near(justified_center.rects[1].x, 154.0f),
          "justify center centers the main-axis content");
    justify_options.justify = Justify::end;
    const Result justified_end = flow(Rect{0, 0, 300, 100}, justify_items, justify_options);
    check(near(justified_end.rects[0].x, 132.0f) && near(justified_end.rects[1].x, 220.0f),
          "justify end pushes the main-axis content to the end");
    justify_options.justify = Justify::space_between;
    const Result justified_between = flow(Rect{0, 0, 300, 100}, justify_items, justify_options);
    check(near(justified_between.rects[0].x, 0.0f) &&
              near(justified_between.rects[1].x, 220.0f) && no_overlap(justified_between),
          "justify space-between distributes spare main-axis space");

    FlowOptions column_justify;
    column_justify.direction = Direction::column;
    column_justify.gap = 10.0f;
    column_justify.wrap = false;
    column_justify.justify = Justify::space_between;
    const std::vector<Item> column_justify_items{fixed(30, 50), fixed(30, 50)};
    const Result justified_column =
        flow(Rect{0, 0, 100, 200}, column_justify_items, column_justify);
    check(near(justified_column.rects[0].y, 0.0f) &&
              near(justified_column.rects[1].y, 150.0f) && no_overlap(justified_column),
          "column justify space-between distributes spare height");

    FlowOptions padded_options;
    padded_options.padding = Insets{5, 10, 5, 10};
    const Result padded = flow(bounds, std::span{&buttons[0], 1}, padded_options);
    check(near(padded.rects[0].x, 15.0f) && near(padded.rects[0].y, 30.0f),
          "padding offsets content");

    const std::vector<Item> oversized{fixed(200, 40)};
    FlowOptions overflow_options;
    overflow_options.gap = 0;
    const Result overflowed = flow(Rect{0, 0, 100, 100}, oversized, overflow_options);
    check(overflowed.overflow, "oversized item flags overflow");
    check(near(overflowed.rects[0].w, 200.0f), "oversized item keeps its size");

    const std::vector<Item> column_items{fixed(30, 50), fixed(30, 50), fixed(30, 50)};
    FlowOptions column_options;
    column_options.direction = Direction::column;
    column_options.gap = 10.0f;
    column_options.cross_gap = 8.0f;
    const Result columns = flow(Rect{0, 0, 150, 100}, column_items, column_options);
    check(no_overlap(columns), "column wrap keeps columns apart");
    check(!columns.overflow, "column wrap fits");
    check(near(columns.rects[0].x, 0.0f) && near(columns.rects[1].x, 38.0f),
          "column wrap positions");

    const std::vector<Item> limited{
        Item{.width = 100, .height = 40, .grow = 1, .max_width = 120},
    };
    const Result limited_result = flow(Rect{0, 0, 500, 100}, limited, FlowOptions{});
    check(near(limited_result.rects[0].w, 120.0f), "grow stops at max width");

    const Item small = with_min_hit_target(fixed(12, 12));
    const std::vector<Item> hit_items{small};
    const Result hit = flow(Rect{0, 0, 300, 300}, hit_items, FlowOptions{});
    check(near(hit.rects[0].w, 28.0f) && near(hit.rects[0].h, 28.0f),
          "minimum hit target raises small items");
    const Item already_large = with_min_hit_target(fixed(80, 40), 20.0f);
    check(near(already_large.min_width, 20.0f) && near(already_large.min_height, 20.0f),
          "hit target keeps existing larger sizes");
    const Item touch_min = with_min_hit_target(fixed(12, 12), 44.0f);
    check(near(touch_min.min_width, 44.0f) && near(touch_min.min_height, 44.0f),
          "minimum hit target accepts a wider touch target");
    const Item auto_hit = with_hit_target(fixed(12, 12));
    check(near(auto_hit.hit_target, 28.0f), "automatic hit target marker");
    const Item touch_hit = with_hit_target(fixed(12, 12), 44.0f);
    const std::vector<Item> touch_hit_items{touch_hit};
    const Result touch_hit_flow =
        flow(Rect{0, 0, 300, 300}, touch_hit_items, FlowOptions{});
    check(near(touch_hit_flow.rects[0].w, 44.0f) &&
              near(touch_hit_flow.rects[0].h, 44.0f),
          "flow enforces a parameterized 44x44 touch target");
    const std::vector<Item> auto_hit_items{auto_hit};
    const Result auto_hit_flow = flow(Rect{0, 0, 300, 300}, auto_hit_items, FlowOptions{});
    check(near(auto_hit_flow.rects[0].w, 28.0f) && near(auto_hit_flow.rects[0].h, 28.0f),
          "flow enforces automatic hit target");
    const std::vector<Item> auto_grid_items{with_hit_target(fixed(12, 12)),
                                            with_hit_target(fixed(12, 12))};
    GridOptions auto_grid_options;
    auto_grid_options.columns = 2;
    auto_grid_options.gap = 8.0f;
    const Result auto_grid =
        libliui::ui::layout::grid(Rect{0, 0, 40, 100}, auto_grid_items, auto_grid_options);
    check(near(auto_grid.rects[0].w, 28.0f) && near(auto_grid.rects[0].h, 28.0f) &&
              near(auto_grid.rects[1].w, 28.0f) && near(auto_grid.rects[1].h, 28.0f),
          "grid enforces automatic hit target");
    check(auto_grid.overflow, "hit target overflow is reported");
    std::vector<MeasuredItem> auto_hit_measured;
    MeasuredItem auto_measured;
    auto_measured.item = with_hit_target(Item{});
    auto_measured.measure = [](MeasureContext) { return Size{12, 12}; };
    auto_hit_measured.push_back(std::move(auto_measured));
    const Result auto_hit_measured_result =
        flow_measured(Rect{0, 0, 300, 300}, auto_hit_measured, FlowOptions{});
    check(near(auto_hit_measured_result.rects[0].w, 28.0f) &&
              near(auto_hit_measured_result.rects[0].h, 28.0f),
          "measured flow enforces automatic hit target");
    std::vector<float> auto_grid_widths;
    std::vector<MeasuredItem> auto_hit_grid_measured;
    for (int i = 0; i < 2; ++i) {
        MeasuredItem item;
        item.item = with_hit_target(Item{});
        item.measure = [&](MeasureContext context) {
            auto_grid_widths.push_back(context.max_width);
            return Size{12, 12};
        };
        auto_hit_grid_measured.push_back(std::move(item));
    }
    const Result auto_hit_grid_measured_result =
        grid_measured(Rect{0, 0, 40, 100}, auto_hit_grid_measured, auto_grid_options);
    check(auto_grid_widths.size() == 4 &&
              std::all_of(auto_grid_widths.begin(), auto_grid_widths.end(),
                          [](float width) { return near(width, 28.0f); }),
          "measured grid measures at the hit target width");
    check(near(auto_hit_grid_measured_result.rects[0].w, 28.0f) &&
              near(auto_hit_grid_measured_result.rects[0].h, 28.0f),
          "measured grid enforces automatic hit target");

    const Rect floater =
        place_floating(Rect{150, 100, 100, 30}, Size{120, 40}, Rect{0, 0, 400, 300});
    check(near(floater.x, 140.0f) && near(floater.y, 138.0f) &&
              near(floater.w, 120.0f) && near(floater.h, 40.0f),
          "floating placement prefers below");
    const Rect floater_flipped =
        place_floating(Rect{150, 260, 100, 30}, Size{120, 40}, Rect{0, 0, 400, 300});
    check(near(floater_flipped.y, 212.0f), "floating placement flips above");
    const Rect floater_above =
        place_floating(Rect{150, 10, 100, 30}, Size{120, 40}, Rect{0, 0, 400, 300}, 8.0f, false);
    check(near(floater_above.y, 48.0f), "floating placement flips below");
    const Rect floater_shifted =
        place_floating(Rect{0, 100, 20, 20}, Size{100, 30}, Rect{0, 0, 400, 300});
    check(near(floater_shifted.x, 0.0f) && near(floater_shifted.w, 100.0f),
          "floating placement slides inside bounds");
    const Rect floater_clamped =
        place_floating(Rect{0, 0, 20, 20}, Size{500, 400}, Rect{10, 20, 100, 80}, 8.0f, true);
    check(near(floater_clamped.x, 10.0f) && near(floater_clamped.y, 20.0f) &&
              near(floater_clamped.w, 100.0f) && near(floater_clamped.h, 80.0f),
          "floating placement shrinks and clamps to bounds");

    check(width_class(0.0f) == WidthClass::compact && width_class(599.9f) == WidthClass::compact,
          "compact width class");
    check(width_class(600.0f) == WidthClass::medium && width_class(959.9f) == WidthClass::medium,
          "medium width class");
    check(width_class(960.0f) == WidthClass::expanded, "expanded width class");
    const Breakpoints custom_breakpoints{.compact_max = 400.0f, .expanded_min = 800.0f};
    check(width_class(399.0f, custom_breakpoints) == WidthClass::compact &&
              width_class(400.0f, custom_breakpoints) == WidthClass::medium &&
              width_class(800.0f, custom_breakpoints) == WidthClass::expanded,
          "custom breakpoints");
    check(width_class(std::numeric_limits<float>::quiet_NaN()) == WidthClass::compact,
          "non-finite width is compact");

    const std::vector<Item> golden_flow_items{fixed(80, 20), fixed(90, 30), fixed(70, 40)};
    FlowOptions golden_flow_options;
    golden_flow_options.gap = 10.0f;
    golden_flow_options.cross_gap = 5.0f;
    golden_flow_options.padding = Insets{10, 10, 10, 10};
    const Result golden_flow =
        flow(Rect{0, 0, 250, 200}, golden_flow_items, golden_flow_options);
    check(snapshot(golden_flow) ==
              "10.00,10.00,80.00,20.00;100.00,10.00,90.00,30.00;"
              "10.00,45.00,70.00,40.00;cw=180.00;ch=75.00;ov=0",
          "golden wrapped flow snapshot");
    const std::vector<Item> golden_grid_items{fixed(10, 20), fixed(10, 40), fixed(10, 30)};
    GridOptions golden_grid_options;
    golden_grid_options.columns = 2;
    golden_grid_options.gap = 10.0f;
    golden_grid_options.row_gap = 5.0f;
    const Result golden_grid =
        libliui::ui::layout::grid(Rect{0, 0, 300, 200}, golden_grid_items, golden_grid_options);
    check(snapshot(golden_grid) ==
              "0.00,0.00,145.00,40.00;155.00,0.00,145.00,40.00;"
              "0.00,45.00,145.00,30.00;cw=300.00;ch=75.00;ov=0",
          "golden grid snapshot");

    check(overlaps(Rect{0, 0, 10, 10}, Rect{9, 9, 10, 10}), "overlap detection");
    check(!overlaps(Rect{0, 0, 10, 10}, Rect{10, 0, 10, 10}), "touching edges are not overlap");
    const std::vector<Rect> colliding{Rect{0, 0, 10, 10}, Rect{20, 0, 10, 10}, Rect{5, 5, 10, 10}};
    const auto collision = find_overlap(colliding);
    check(collision.has_value() && collision->first == 0 && collision->second == 2, "find first overlap");

    for (float scale : {1.0f, 1.25f, 1.5f, 2.0f}) {
        FlowOptions scaled_options = wrap_options;
        scaled_options.pixel_scale = scale;
        const std::vector<Item> fractional{
            fixed(93.3f, 31.7f), fixed(59.4f, 31.7f), fixed(77.8f, 31.7f),
            fixed(44.1f, 31.7f), fixed(88.8f, 31.7f),
        };
        const Result scaled = flow(Rect{13.3f, 17.2f, 277.7f, 300.0f}, fractional, scaled_options);
        check(no_overlap(scaled), "snapped layout never overlaps");
        for (const Rect &rect : scaled.rects) {
            check(near(rect.x * scale, std::round(rect.x * scale), 0.002f), "snapped x edge");
            check(near(rect.y * scale, std::round(rect.y * scale), 0.002f), "snapped y edge");
            check(near(rect.right() * scale, std::round(rect.right() * scale), 0.002f),
                  "snapped right edge");
            check(near(rect.bottom() * scale, std::round(rect.bottom() * scale), 0.002f),
                  "snapped bottom edge");
        }
    }

    const Result empty = flow(Rect{0, 0, 100, 100}, std::span<const Item>{});
    check(empty.rects.empty() && !empty.overflow, "empty layout");

    const std::vector<Rect> focus_rects{
        Rect{0, 0, 100, 30}, Rect{120, 0, 100, 30}, Rect{0, 50, 100, 30}, Rect{120, 50, 100, 30},
    };
    check(focus_move(focus_rects, std::nullopt, FocusMove::next) == std::optional<std::size_t>{0},
          "focus next starts at first");
    check(focus_move(focus_rects, std::nullopt, FocusMove::previous) == std::optional<std::size_t>{3},
          "focus previous starts at last");
    check(focus_move(focus_rects, 0, FocusMove::next) == std::optional<std::size_t>{1}, "focus next");
    check(focus_move(focus_rects, 3, FocusMove::next) == std::optional<std::size_t>{0}, "focus next wraps");
    check(focus_move(focus_rects, 0, FocusMove::previous) == std::optional<std::size_t>{3},
          "focus previous wraps");
    check(focus_move(focus_rects, 2, FocusMove::previous) == std::optional<std::size_t>{1},
          "focus previous order");
    check(focus_move(focus_rects, 0, FocusMove::right) == std::optional<std::size_t>{1},
          "focus arrow right");
    check(focus_move(focus_rects, 1, FocusMove::left) == std::optional<std::size_t>{0},
          "focus arrow left");
    check(focus_move(focus_rects, 0, FocusMove::down) == std::optional<std::size_t>{2},
          "focus arrow down");
    check(focus_move(focus_rects, 2, FocusMove::up) == std::optional<std::size_t>{0},
          "focus arrow up");
    check(!focus_move(focus_rects, 1, FocusMove::right).has_value(), "focus arrow at edge");
    check(focus_move(focus_rects, 3, FocusMove::left) == std::optional<std::size_t>{2},
          "focus arrow left second row");
    check(!focus_move(focus_rects, std::nullopt, FocusMove::right).has_value(),
          "focus arrow without current");
    check(focus_move(focus_rects, 99, FocusMove::next) == std::optional<std::size_t>{0},
          "focus invalid current");

    if (failures != 0) {
        return 1;
    }
    std::printf("UI layout test passed\n");
    return 0;
}
