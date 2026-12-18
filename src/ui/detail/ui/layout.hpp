#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "ui/size.hpp"
#include "ui/types.hpp"

namespace libliui::ui::layout {

inline constexpr float unbounded = std::numeric_limits<float>::infinity();

struct Insets {
    float left = 0, top = 0, right = 0, bottom = 0;
};

enum class Direction : std::uint8_t {
    row,
    column
};

enum class CrossAlign : std::uint8_t {
    start,
    center,
    end
};

enum class Justify : std::uint8_t {
    start,
    center,
    end,
    space_between
};

// Width classes for breakpoint/container-query style layout decisions.
enum class WidthClass : std::uint8_t {
    compact,
    medium,
    expanded
};

struct Breakpoints {
    float compact_max = 600.0f;
    float expanded_min = 960.0f;
};

enum class FocusMove : std::uint8_t {
    next,
    previous,
    up,
    down,
    left,
    right
};

/*
 * Preferred size with min/max bounds and optional main-axis flex weights.
 * All sizes are logical pixels. A zero weight means "do not grow/shrink".
 */
struct Item {
    float width = 0;
    float height = 0;
    float grow = 0;
    float shrink = 0;
    float min_width = 0;
    float max_width = unbounded;
    float min_height = 0;
    float max_height = unbounded;
    // When positive, flow/grid enforce this as a minimum width and height.
    // Interactive items use with_hit_target() to opt into the default target.
    float hit_target = 0;
};

// Minimum comfortable hit target for a desktop control, in logical pixels.
inline constexpr float minimum_hit_target = 28.0f;

// Raises an item's min size constraints; layout clamps preferred sizes to them.
constexpr Item with_min_hit_target(Item item, float target = minimum_hit_target) noexcept {
    if (!std::isfinite(target) || target <= 0.0f) {
        return item;
    }
    item.min_width = std::max(item.min_width, target);
    item.min_height = std::max(item.min_height, target);
    return item;
}

// Marks an item as interactive so flow/grid raise its minimum size automatically.
constexpr Item with_hit_target(Item item, float target = minimum_hit_target) noexcept {
    if (!std::isfinite(target) || target <= 0.0f) {
        return item;
    }
    item.hit_target = std::max(item.hit_target, target);
    return item;
}

struct FlowOptions {
    Direction direction = Direction::row;
    bool wrap = true;
    // Distributes spare main-axis space within each line. space_between only
    // changes gaps; with a single item it behaves like start.
    Justify justify = Justify::start;
    // Stretch items on the cross axis to the line's cross size, clamped by their constraints.
    bool stretch = false;
    CrossAlign align = CrossAlign::start;
    float gap = 8;
    float cross_gap = 8;
    Insets padding{};
    // Positive values snap every result rectangle's edges to physical pixels.
    float pixel_scale = 0;
};

struct GridOptions {
    // Zero selects columns from min_cell_width; otherwise this is the column count.
    std::size_t columns = 0;
    float min_cell_width = 0;
    float gap = 8;
    float row_gap = 8;
    // Zero uses the tallest item in each row; a positive value is a minimum row height.
    float row_height = 0;
    Insets padding{};
    float pixel_scale = 0;
};

struct Result {
    std::vector<Rect> rects; // same order as the input items
    float content_width = 0;
    float content_height = 0;
    bool overflow = false;
};

struct MeasureContext {
    // Available content box for this measurement. flow_measured and
    // grid_measured may call a measure callback twice: first with the whole
    // content box, then with the final main-axis allocation / row height.
    float max_width = unbounded;
    float max_height = unbounded;
};

using MeasureFunction = std::move_only_function<Size(MeasureContext)>;

// A static fallback item plus an optional content measurement. The measure
// callback receives the content box available to the layout. In
// flow_measured it is called again after main-axis allocation with the final
// allocated main size (width for rows, height for columns); in grid_measured
// it is called again with the allocated cell width and row height. The
// callback must be pure because it may run more than once.
struct MeasuredItem {
    Item item;
    MeasureFunction measure;
};

/*
 * Non-overlapping flow layout. Items are placed in a row or column and, with
 * wrap, move to the next line when the main axis is full. grow/shrink only
 * redistribute space inside a line. Constraints are honoured down to their
 * minimums; if even the minimums or a single item cannot fit, rects still do
 * not overlap and Result::overflow is set.
 */
Result flow(Rect bounds, std::span<const Item> items, const FlowOptions &options = {});

/*
 * flow() with content measurement. Each item first measures its preferred
 * size with the padding-reduced content box (or uses item.width/height when
 * measure is empty), then is arranged by flow(). Min/max constraints and
 * grow/shrink still apply. Finally each measured item is measured again with
 * its allocated main-axis size; rows keep the allocated width and recompute
 * height, columns keep the allocated height and recompute width. This lets
 * compressed wrapped text update its cross size. Measure callbacks must be
 * pure because they run twice.
 */
Result flow_measured(Rect bounds, std::span<MeasuredItem> items, const FlowOptions &options = {});

/*
 * Equal-width adaptive grid. Columns come from GridOptions::columns or the
 * widest count that keeps cells at least min_cell_width. Cell widths are
 * uniform; per-item height constraints and item heights are honoured, and all
 * cells in a row share a row height. Grid never overlaps cells.
 */
Result grid(Rect bounds, std::span<const Item> items, const GridOptions &options = {});

/*
 * grid() with content measurement. Column count/cell width are resolved
 * first, then each item measures with the cell width and content height, and
 * is measured again with its allocated cell width and row height. Per-item
 * widths from measurement are ignored by the equal-width grid.
 */
Result grid_measured(Rect bounds, std::span<MeasuredItem> items, const GridOptions &options = {});

/*
 * Classifies the available content-box width of a container:
 * width < compact_max -> compact, then < expanded_min -> medium, otherwise
 * expanded. Pass the container's content width after padding, not the window
 * width, for container-query semantics. Non-finite widths are compact.
 */
WidthClass width_class(float width, const Breakpoints &breakpoints = {}) noexcept;

/*
 * Places a floating box next to an anchor. Prefers below/above, flips to the
 * opposite side when the preferred side does not fit, shrinks to the bounds if
 * oversized, and slides/clamps inside the bounds. Pass an already-inset bounds
 * rect when a viewport margin is wanted.
 */
Rect place_floating(Rect anchor, Size desired, Rect bounds, float gap = 8.0f,
                    bool prefer_below = true);

bool overlaps(Rect a, Rect b, float epsilon = 0.0001f);
std::optional<std::pair<std::size_t, std::size_t>>
find_overlap(std::span<const Rect> rects, float epsilon = 0.0001f);

// Rounds both edges of each axis to the physical pixel grid at this scale.
Rect snap_to_pixel(Rect rect, float scale);

/*
 * Geometry-only focus navigation. next/previous follow rectangle order and
 * wrap; arrows pick the nearest rectangle in that direction, preferring one
 * that overlaps on the cross axis. An invalid/absent current focus makes
 * next/previous start at the ends and arrows return nullopt.
 */
std::optional<std::size_t>
focus_move(std::span<const Rect> rects, std::optional<std::size_t> current, FocusMove move);

} // namespace libliui::ui::layout
