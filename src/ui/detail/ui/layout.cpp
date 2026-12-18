#include "ui/layout.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace libliui::ui::layout {

namespace {

constexpr float epsilon = 1e-4f;

float non_negative(float value) noexcept {
    return std::isfinite(value) && value > 0.0f ? value : 0.0f;
}

float bounded_min(float value) noexcept {
    return non_negative(value);
}

float bounded_max(float value) noexcept {
    if (std::isnan(value) || value == unbounded) {
        return unbounded;
    }
    return non_negative(value);
}

float clamp_size(float preferred, float minimum, float maximum) noexcept {
    preferred = non_negative(preferred);
    minimum = bounded_min(minimum);
    maximum = bounded_max(maximum);
    if (maximum < minimum) {
        maximum = minimum;
    }
    return std::clamp(preferred, minimum, maximum);
}

struct AxisItem {
    std::size_t index = 0;
    float main = 0;
    float cross = 0;
    float min_main = 0;
    float max_main = unbounded;
    float min_cross = 0;
    float max_cross = unbounded;
    float grow = 0;
    float shrink = 0;
};

struct Line {
    std::vector<AxisItem> items;
    float main = 0;
};

std::vector<Line> build_lines(std::span<const AxisItem> items,
                              float available_main,
                              float gap,
                              bool wrap) {
    std::vector<Line> lines;
    Line current;
    float current_main = 0;

    for (const AxisItem &item : items) {
        const float needed =
            current.items.empty() ? item.main : current_main + gap + item.main;
        if (wrap && !current.items.empty() && needed > available_main + epsilon) {
            lines.push_back(std::move(current));
            current = {};
            current_main = 0;
        }
        if (!current.items.empty()) {
            current_main += gap;
        }
        current_main += item.main;
        current.items.push_back(item);
    }
    if (!current.items.empty()) {
        lines.push_back(std::move(current));
    }

    for (Line &line : lines) {
        line.main = 0;
        for (std::size_t i = 0; i < line.items.size(); ++i) {
            if (i != 0) {
                line.main += gap;
            }
            line.main += line.items[i].main;
        }
    }
    return lines;
}

void reduce_to_fit(std::vector<AxisItem> &items, float &total, float available, float gap) {
    while (total > available + epsilon) {
        float weight_sum = 0;
        for (const AxisItem &item : items) {
            if (item.shrink > 0 && item.main > item.min_main + epsilon) {
                weight_sum += item.shrink;
            }
        }
        if (weight_sum <= 0) {
            break;
        }
        const float deficit = total - available;
        float removed = 0;
        for (AxisItem &item : items) {
            if (item.shrink <= 0 || item.main <= item.min_main + epsilon) {
                continue;
            }
            const float capacity = item.main - item.min_main;
            const float take = std::min(capacity, deficit * (item.shrink / weight_sum));
            item.main -= take;
            removed += take;
        }
        if (removed <= epsilon) {
            break;
        }
        total = 0;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (i != 0) {
                total += gap;
            }
            total += items[i].main;
        }
    }
}

void grow_to_fill(std::vector<AxisItem> &items, float &total, float available, float gap) {
    while (total < available - epsilon) {
        float weight_sum = 0;
        for (const AxisItem &item : items) {
            if (item.grow > 0 && item.main < item.max_main - epsilon) {
                weight_sum += item.grow;
            }
        }
        if (weight_sum <= 0) {
            break;
        }
        const float extra = available - total;
        float added = 0;
        for (AxisItem &item : items) {
            if (item.grow <= 0 || item.main >= item.max_main - epsilon) {
                continue;
            }
            const float capacity = item.max_main - item.main;
            const float share = extra * (item.grow / weight_sum);
            const float take = std::min(capacity, share);
            item.main += take;
            added += take;
        }
        if (added <= epsilon) {
            break;
        }
        total = 0;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (i != 0) {
                total += gap;
            }
            total += items[i].main;
        }
    }
}

float finite_padding(float value) noexcept {
    return non_negative(value);
}

struct GridSetup {
    Insets padding;
    float available_width = 0, available_height = 0;
    float gap = 0, row_gap = 0, min_cell_width = 0;
    float origin_x = 0, origin_y = 0;
    std::size_t columns = 0;
    float cell_width = 0;
    bool width_overflow = false;
};

GridSetup grid_setup(Rect bounds, std::size_t item_count, const GridOptions &options) {
    GridSetup setup;
    setup.padding = Insets{
        finite_padding(options.padding.left),
        finite_padding(options.padding.top),
        finite_padding(options.padding.right),
        finite_padding(options.padding.bottom),
    };
    const float width = non_negative(bounds.w);
    const float height = non_negative(bounds.h);
    setup.available_width = std::max(0.0f, width - setup.padding.left - setup.padding.right);
    setup.available_height = std::max(0.0f, height - setup.padding.top - setup.padding.bottom);
    setup.gap = non_negative(options.gap);
    setup.row_gap = non_negative(options.row_gap);
    setup.min_cell_width = non_negative(options.min_cell_width);
    setup.origin_x = bounds.x + setup.padding.left;
    setup.origin_y = bounds.y + setup.padding.top;
    setup.columns = options.columns;
    if (setup.columns == 0) {
        if (setup.min_cell_width > 0) {
            const float fit = (setup.available_width + setup.gap) / (setup.min_cell_width + setup.gap);
            setup.columns = fit >= 1.0f ? static_cast<std::size_t>(std::floor(fit)) : 1;
        } else {
            setup.columns = 1;
        }
        setup.columns = std::min(setup.columns, item_count);
    }
    if (setup.columns > 0) {
        setup.cell_width = (setup.available_width - setup.gap * static_cast<float>(setup.columns - 1)) /
                           static_cast<float>(setup.columns);
        if (setup.cell_width < 0.0f) {
            setup.cell_width = 0.0f;
        }
        if (setup.min_cell_width > 0 && setup.cell_width + epsilon < setup.min_cell_width) {
            setup.width_overflow = true;
        }
    }
    return setup;
}

} // namespace

Result flow(Rect bounds, std::span<const Item> inputs, const FlowOptions &options) {
    Result result;
    result.rects.resize(inputs.size());

    const Insets padding{
        finite_padding(options.padding.left),
        finite_padding(options.padding.top),
        finite_padding(options.padding.right),
        finite_padding(options.padding.bottom),
    };
    const float width = non_negative(bounds.w);
    const float height = non_negative(bounds.h);
    const bool row = options.direction == Direction::row;
    const float available_main = row ? std::max(0.0f, width - padding.left - padding.right)
                                     : std::max(0.0f, height - padding.top - padding.bottom);
    const float available_cross = row ? std::max(0.0f, height - padding.top - padding.bottom)
                                      : std::max(0.0f, width - padding.left - padding.right);
    const float gap = non_negative(options.gap);
    const float cross_gap = non_negative(options.cross_gap);
    const float origin_main = row ? bounds.x + padding.left : bounds.y + padding.top;
    const float origin_cross = row ? bounds.y + padding.top : bounds.x + padding.left;

    std::vector<AxisItem> items;
    items.reserve(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const Item &source = inputs[i];
        const float target = non_negative(source.hit_target);
        const float min_width = std::max(source.min_width, target);
        const float min_height = std::max(source.min_height, target);
        const float preferred_main = row ? source.width : source.height;
        const float preferred_cross = row ? source.height : source.width;
        const float min_main = row ? min_width : min_height;
        const float max_main = row ? source.max_width : source.max_height;
        const float min_cross = row ? min_height : min_width;
        const float max_cross = row ? source.max_height : source.max_width;
        items.push_back(AxisItem{
            .index = i,
            .main = clamp_size(preferred_main, min_main, max_main),
            .cross = clamp_size(preferred_cross, min_cross, max_cross),
            .min_main = bounded_min(min_main),
            .max_main = bounded_max(max_main),
            .min_cross = bounded_min(min_cross),
            .max_cross = bounded_max(max_cross),
            .grow = non_negative(source.grow),
            .shrink = non_negative(source.shrink),
        });
    }

    std::vector<Line> lines = build_lines(items, available_main, gap, options.wrap);
    float cross_cursor = origin_cross;
    float content_main = 0;
    float content_cross = 0;

    for (std::size_t line_index = 0; line_index < lines.size(); ++line_index) {
        Line &line = lines[line_index];
        float line_main = line.main;
        reduce_to_fit(line.items, line_main, available_main, gap);
        grow_to_fill(line.items, line_main, available_main, gap);
        if (line_main > available_main + epsilon) {
            result.overflow = true;
        }
        content_main = std::max(content_main, line_main);

        float line_cross = 0;
        for (const AxisItem &item : line.items) {
            line_cross = std::max(line_cross, item.cross);
        }
        if (options.stretch) {
            for (AxisItem &item : line.items) {
                item.cross = std::min(line_cross, item.max_cross);
                item.cross = std::max(item.cross, item.min_cross);
            }
        }
        const float align_factor = options.align == CrossAlign::center
                                       ? 0.5f
                                       : (options.align == CrossAlign::end ? 1.0f : 0.0f);

        if (line_index != 0) {
            cross_cursor += cross_gap;
            content_cross += cross_gap;
        }

        const float extra_main = std::max(0.0f, available_main - line_main);
        float justify_offset = 0.0f;
        float extra_gap = 0.0f;
        switch (options.justify) {
            case Justify::center:
                justify_offset = extra_main * 0.5f;
                break;
            case Justify::end:
                justify_offset = extra_main;
                break;
            case Justify::space_between:
                if (line.items.size() > 1) {
                    extra_gap = extra_main / static_cast<float>(line.items.size() - 1);
                }
                break;
            case Justify::start:
                break;
        }
        float main_cursor = origin_main + justify_offset;
        for (std::size_t i = 0; i < line.items.size(); ++i) {
            AxisItem &item = line.items[i];
            if (i != 0) {
                main_cursor += gap + extra_gap;
            }
            Rect rect{};
            const float cross_offset = (line_cross - item.cross) * align_factor;
            if (row) {
                rect = Rect{main_cursor, cross_cursor + cross_offset, item.main, item.cross};
            } else {
                rect = Rect{cross_cursor + cross_offset, main_cursor, item.cross, item.main};
            }
            result.rects[item.index] = rect;
            main_cursor += item.main;
        }
        content_cross += line_cross;
        cross_cursor += line_cross;
    }

    if (content_cross > available_cross + epsilon) {
        result.overflow = true;
    }
    if (row) {
        result.content_width = content_main;
        result.content_height = content_cross;
    } else {
        result.content_width = content_cross;
        result.content_height = content_main;
    }

    if (options.pixel_scale > 0 && std::isfinite(options.pixel_scale)) {
        for (Rect &rect : result.rects) {
            rect = snap_to_pixel(rect, options.pixel_scale);
        }
    }
    return result;
}

Result grid(Rect bounds, std::span<const Item> inputs, const GridOptions &options) {
    Result result;
    if (inputs.empty()) {
        return result;
    }
    result.rects.resize(inputs.size());

    const GridSetup setup = grid_setup(bounds, inputs.size(), options);
    result.overflow = setup.width_overflow;
    if (setup.columns == 0) {
        return result;
    }

    const std::size_t columns = setup.columns;
    float required_hit_target = 0.0f;
    for (const Item &item : inputs) {
        required_hit_target = std::max(required_hit_target, non_negative(item.hit_target));
    }
    const float cell_width = std::max(setup.cell_width, required_hit_target);
    const std::size_t rows = (inputs.size() + columns - 1) / columns;
    float y = setup.origin_y;
    float used_height = 0;
    float used_width = 0;
    for (std::size_t row = 0; row < rows; ++row) {
        const std::size_t first = row * columns;
        const std::size_t last = std::min(inputs.size(), first + columns);
        float row_height = non_negative(options.row_height);
        for (std::size_t i = first; i < last; ++i) {
            const Item &item = inputs[i];
            const float min_height = std::max(item.min_height, non_negative(item.hit_target));
            row_height = std::max(row_height, clamp_size(item.height, min_height, item.max_height));
        }

        for (std::size_t i = first; i < last; ++i) {
            const Item &item = inputs[i];
            const std::size_t column = i - first;
            const float min_height = std::max(item.min_height, non_negative(item.hit_target));
            const float item_height = clamp_size(row_height, min_height, item.max_height);
            const float x = setup.origin_x + static_cast<float>(column) * (cell_width + setup.gap);
            result.rects[i] = Rect{x, y, cell_width, item_height};
        }
        used_width = std::max(used_width, std::min(columns, last - first) * cell_width +
                                               static_cast<float>(std::min(columns, last - first) - 1) * setup.gap);
        used_height += row_height;
        y += row_height;
        if (row + 1 < rows) {
            used_height += setup.row_gap;
            y += setup.row_gap;
        }
    }

    if (used_height > setup.available_height + epsilon) {
        result.overflow = true;
    }
    if (used_width > setup.available_width + epsilon) {
        result.overflow = true;
    }
    if (options.pixel_scale > 0 && std::isfinite(options.pixel_scale)) {
        for (Rect &rect : result.rects) {
            rect = snap_to_pixel(rect, options.pixel_scale);
        }
    }
    result.content_width = used_width;
    result.content_height = used_height;
    return result;
}

Result flow_measured(Rect bounds, std::span<MeasuredItem> inputs, const FlowOptions &options) {
    const Insets padding{
        finite_padding(options.padding.left),
        finite_padding(options.padding.top),
        finite_padding(options.padding.right),
        finite_padding(options.padding.bottom),
    };
    const float available_width =
        std::max(0.0f, non_negative(bounds.w) - padding.left - padding.right);
    const float available_height =
        std::max(0.0f, non_negative(bounds.h) - padding.top - padding.bottom);
    std::vector<Item> resolved;
    resolved.reserve(inputs.size());
    bool has_measure = false;
    for (MeasuredItem &source : inputs) {
        Item item = source.item;
        if (source.measure) {
            const Size measured = source.measure(MeasureContext{available_width, available_height});
            item.width = measured.width;
            item.height = measured.height;
            has_measure = true;
        }
        resolved.push_back(item);
    }
    if (!has_measure) {
        return flow(bounds, resolved, options);
    }

    // First arrange to obtain the final main-axis sizes (grow/shrink/wrap and
    // constraints), without pixel snapping: remeasure needs the allocated
    // size, not a rounded rectangle edge.
    FlowOptions unsnapped = options;
    unsnapped.pixel_scale = 0;
    const Result sized = flow(bounds, resolved, unsnapped);
    if (sized.rects.size() != inputs.size()) {
        return flow(bounds, resolved, options);
    }

    std::vector<Item> final_items;
    final_items.reserve(resolved.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        Item item = resolved[i];
        if (options.direction == Direction::row) {
            item.width = sized.rects[i].w;
            if (inputs[i].measure) {
                const Size remeasured =
                    inputs[i].measure(MeasureContext{item.width, available_height});
                item.height = remeasured.height;
            }
        } else {
            item.height = sized.rects[i].h;
            if (inputs[i].measure) {
                const Size remeasured =
                    inputs[i].measure(MeasureContext{available_width, item.height});
                item.width = remeasured.width;
            }
        }
        // Main-axis allocation is already final; do not redistribute again.
        item.grow = 0;
        item.shrink = 0;
        final_items.push_back(item);
    }
    return flow(bounds, final_items, options);
}

Result grid_measured(Rect bounds, std::span<MeasuredItem> inputs, const GridOptions &options) {
    if (inputs.empty()) {
        return {};
    }
    const GridSetup setup = grid_setup(bounds, inputs.size(), options);
    float required_hit_target = 0.0f;
    for (const MeasuredItem &source : inputs) {
        required_hit_target = std::max(required_hit_target, non_negative(source.item.hit_target));
    }
    const float measure_width = std::max(setup.cell_width, required_hit_target);
    std::vector<Item> resolved;
    resolved.reserve(inputs.size());
    bool has_measure = false;
    for (MeasuredItem &source : inputs) {
        Item item = source.item;
        if (source.measure) {
            const Size measured = source.measure(MeasureContext{measure_width, setup.available_height});
            item.width = measured.width;
            item.height = measured.height;
            has_measure = true;
        }
        resolved.push_back(item);
    }
    if (!has_measure) {
        return grid(bounds, resolved, options);
    }

    // First arrange to obtain final row heights, without pixel snapping:
    // remeasurement needs the allocated row height, not a rounded edge.
    GridOptions unsnapped = options;
    unsnapped.pixel_scale = 0;
    const Result sized = grid(bounds, resolved, unsnapped);
    if (sized.rects.size() != inputs.size()) {
        return grid(bounds, resolved, options);
    }

    std::vector<Item> final_items;
    final_items.reserve(resolved.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        Item item = resolved[i];
        if (inputs[i].measure) {
            const Size remeasured = inputs[i].measure(
                MeasureContext{sized.rects[i].w, sized.rects[i].h});
            item.width = sized.rects[i].w;
            item.height = remeasured.height;
        }
        final_items.push_back(item);
    }
    return grid(bounds, final_items, options);
}

WidthClass width_class(float width, const Breakpoints &breakpoints) noexcept {
    if (!std::isfinite(width)) {
        return WidthClass::compact;
    }
    const float compact_max =
        std::isfinite(breakpoints.compact_max) ? breakpoints.compact_max : 0.0f;
    const float expanded_min =
        std::isfinite(breakpoints.expanded_min) ? breakpoints.expanded_min : compact_max;
    if (width < compact_max) {
        return WidthClass::compact;
    }
    if (width < expanded_min) {
        return WidthClass::medium;
    }
    return WidthClass::expanded;
}

Rect place_floating(Rect anchor, Size desired, Rect bounds, float gap, bool prefer_below) {
    const float bounds_width = non_negative(bounds.w);
    const float bounds_height = non_negative(bounds.h);
    const Rect area{bounds.x, bounds.y, bounds_width, bounds_height};
    const float width = std::min(non_negative(desired.width), bounds_width);
    const float height = std::min(non_negative(desired.height), bounds_height);
    const float spacing = non_negative(gap);
    const float x = std::clamp(anchor.x + (anchor.w - width) * 0.5f, area.x,
                               area.x + bounds_width - width);
    const float below = anchor.bottom() + spacing;
    const float above = anchor.y - spacing - height;
    const bool below_fits = below >= area.y && below + height <= area.bottom() + epsilon;
    const bool above_fits = above >= area.y - epsilon && above + height <= area.bottom() + epsilon;

    float y = 0.0f;
    if (prefer_below ? below_fits : above_fits) {
        y = prefer_below ? below : above;
    } else if (prefer_below ? above_fits : below_fits) {
        y = prefer_below ? above : below;
    } else {
        const float below_room = area.bottom() - anchor.bottom() - spacing;
        const float above_room = anchor.y - area.y - spacing;
        y = below_room >= above_room ? below : above;
        y = std::clamp(y, area.y, area.bottom() - height);
    }
    return Rect{x, y, width, height};
}

bool overlaps(Rect a, Rect b, float epsilon_value) {
    const float tol = non_negative(epsilon_value);
    return std::min(a.right(), b.right()) - std::max(a.x, b.x) > tol &&
           std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y) > tol;
}

std::optional<std::pair<std::size_t, std::size_t>>
find_overlap(std::span<const Rect> rects, float epsilon_value) {
    for (std::size_t i = 0; i < rects.size(); ++i) {
        for (std::size_t j = i + 1; j < rects.size(); ++j) {
            if (overlaps(rects[i], rects[j], epsilon_value)) {
                return std::pair{i, j};
            }
        }
    }
    return std::nullopt;
}

Rect snap_to_pixel(Rect rect, float scale) {
    if (!(scale > 0) || !std::isfinite(scale)) {
        return rect;
    }
    const float x0 = std::round(rect.x * scale) / scale;
    const float y0 = std::round(rect.y * scale) / scale;
    const float x1 = std::round((rect.x + rect.w) * scale) / scale;
    const float y1 = std::round((rect.y + rect.h) * scale) / scale;
    return Rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
}

std::optional<std::size_t>
focus_move(std::span<const Rect> rects, std::optional<std::size_t> current, FocusMove move) {
    if (rects.empty()) {
        return std::nullopt;
    }
    const bool valid = current && *current < rects.size();
    if (move == FocusMove::next) {
        return valid ? std::optional<std::size_t>{(*current + 1) % rects.size()} : std::optional<std::size_t>{0};
    }
    if (move == FocusMove::previous) {
        return valid ? std::optional<std::size_t>{(*current + rects.size() - 1) % rects.size()}
                     : std::optional<std::size_t>{rects.size() - 1};
    }
    if (!valid) {
        return std::nullopt;
    }

    const Rect &from = rects[*current];
    const float from_cx = from.x + from.w * 0.5f;
    const float from_cy = from.y + from.h * 0.5f;
    const bool horizontal = move == FocusMove::left || move == FocusMove::right;
    const bool positive = move == FocusMove::right || move == FocusMove::down;
    const float from_cross_min = horizontal ? from.y : from.x;
    const float from_cross_max = horizontal ? from.bottom() : from.right();

    std::optional<std::size_t> best;
    int best_priority = 2;
    float best_score = 0;
    for (std::size_t i = 0; i < rects.size(); ++i) {
        if (i == *current) {
            continue;
        }
        const Rect &candidate = rects[i];
        const float cx = candidate.x + candidate.w * 0.5f;
        const float cy = candidate.y + candidate.h * 0.5f;
        const float dx = cx - from_cx;
        const float dy = cy - from_cy;
        const float primary = horizontal ? dx : dy;
        if (positive ? primary <= epsilon : primary >= -epsilon) {
            continue;
        }
        const float cross_min = horizontal ? candidate.y : candidate.x;
        const float cross_max = horizontal ? candidate.bottom() : candidate.right();
        const bool cross_overlap = std::min(from_cross_max, cross_max) - std::max(from_cross_min, cross_min) > epsilon;
        const int priority = cross_overlap ? 0 : 1;
        const float score = std::abs(primary) + 2.0f * std::abs(horizontal ? dy : dx);
        if (priority < best_priority ||
            (priority == best_priority && (!best || score < best_score - epsilon))) {
            best = i;
            best_priority = priority;
            best_score = score;
        }
    }
    return best;
}

} // namespace libliui::ui::layout
