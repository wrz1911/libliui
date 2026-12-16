#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "ui/painter.hpp"

namespace libliui::ui::layout {

inline constexpr float unbounded = std::numeric_limits<float>::infinity();

struct Insets {
    float left = 0, top = 0, right = 0, bottom = 0;
};

enum class Direction : std::uint8_t {
    row,
    column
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
};

struct FlowOptions {
    Direction direction = Direction::row;
    bool wrap = true;
    // Stretch items on the cross axis to the line's cross size, clamped by their constraints.
    bool stretch = false;
    float gap = 8;
    float cross_gap = 8;
    Insets padding{};
    // Positive values snap every result rectangle's edges to physical pixels.
    float pixel_scale = 0;
};

struct Result {
    std::vector<Rect> rects; // same order as the input items
    float content_width = 0;
    float content_height = 0;
    bool overflow = false;
};

/*
 * Non-overlapping flow layout. Items are placed in a row or column and, with
 * wrap, move to the next line when the main axis is full. grow/shrink only
 * redistribute space inside a line. Constraints are honoured down to their
 * minimums; if even the minimums or a single item cannot fit, rects still do
 * not overlap and Result::overflow is set.
 */
Result flow(Rect bounds, std::span<const Item> items, const FlowOptions &options = {});

bool overlaps(Rect a, Rect b, float epsilon = 0.0001f);
std::optional<std::pair<std::size_t, std::size_t>>
find_overlap(std::span<const Rect> rects, float epsilon = 0.0001f);

// Rounds both edges of each axis to the physical pixel grid at this scale.
Rect snap_to_pixel(Rect rect, float scale);

} // namespace libliui::ui::layout
