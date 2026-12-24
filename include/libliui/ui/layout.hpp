#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <exception>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/layout.h"

namespace libliui::ui {

inline constexpr float minimum_hit_target = 28.0f;

struct LayoutSize {
    float width = 0.0f;
    float height = 0.0f;
};

struct LayoutInsets {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

enum class LayoutDirection : std::uint32_t {
    row = LIBLIUI_UI_LAYOUT_ROW,
    column = LIBLIUI_UI_LAYOUT_COLUMN,
};

enum class LayoutCrossAlign : std::uint32_t {
    start = LIBLIUI_UI_LAYOUT_ALIGN_START,
    center = LIBLIUI_UI_LAYOUT_ALIGN_CENTER,
    end = LIBLIUI_UI_LAYOUT_ALIGN_END,
};

enum class LayoutJustify : std::uint32_t {
    start = LIBLIUI_UI_LAYOUT_JUSTIFY_START,
    center = LIBLIUI_UI_LAYOUT_JUSTIFY_CENTER,
    end = LIBLIUI_UI_LAYOUT_JUSTIFY_END,
    space_between = LIBLIUI_UI_LAYOUT_JUSTIFY_SPACE_BETWEEN,
};

enum class LayoutWidthClass : std::uint32_t {
    compact = LIBLIUI_UI_WIDTH_COMPACT,
    medium = LIBLIUI_UI_WIDTH_MEDIUM,
    expanded = LIBLIUI_UI_WIDTH_EXPANDED,
};

struct LayoutBreakpoints {
    float compact_max = 600.0f;
    float expanded_min = 960.0f;
};

struct LayoutItem {
    float width = 0.0f;
    float height = 0.0f;
    float grow = 0.0f;
    float shrink = 0.0f;
    float min_width = 0.0f;
    float max_width = std::numeric_limits<float>::infinity();
    float min_height = 0.0f;
    float max_height = std::numeric_limits<float>::infinity();
    float hit_target = 0.0f;
};

struct LayoutMeasureContext {
    float max_width = std::numeric_limits<float>::infinity();
    float max_height = std::numeric_limits<float>::infinity();
};

struct MeasuredLayoutItem {
    LayoutItem item;
    std::move_only_function<LayoutSize(LayoutMeasureContext)> measure;
};

struct LayoutFlowOptions {
    LayoutDirection direction = LayoutDirection::row;
    bool wrap = true;
    LayoutJustify justify = LayoutJustify::start;
    bool stretch = false;
    LayoutCrossAlign align = LayoutCrossAlign::start;
    float gap = 8.0f;
    float cross_gap = 8.0f;
    LayoutInsets padding;
    float pixel_scale = 0.0f;
};

struct LayoutGridOptions {
    std::uint32_t columns = 0;
    float min_cell_width = 0.0f;
    float gap = 8.0f;
    float row_gap = 8.0f;
    float row_height = 0.0f;
    LayoutInsets padding;
    float pixel_scale = 0.0f;
};

struct LayoutResult {
    std::vector<core::Rect> rects;
    float content_width = 0.0f;
    float content_height = 0.0f;
    bool overflow = false;
};

namespace detail {
    inline libliui_rect to_public_rect(core::Rect rect) noexcept {
        return libliui_rect{rect.x, rect.y, rect.width, rect.height};
    }

    inline core::Rect from_public_rect(libliui_rect rect) noexcept {
        return core::Rect{rect.x, rect.y, rect.width, rect.height};
    }

    inline libliui_ui_insets to_public_insets(LayoutInsets insets) noexcept {
        return libliui_ui_insets{insets.left, insets.top, insets.right,
                                 insets.bottom};
    }

    inline libliui_ui_layout_item to_public_item(const LayoutItem &item) noexcept {
        libliui_ui_layout_item result{};
        result.struct_size = sizeof(result);
        result.width = item.width;
        result.height = item.height;
        result.grow = item.grow;
        result.shrink = item.shrink;
        result.min_width = item.min_width;
        result.max_width = item.max_width;
        result.min_height = item.min_height;
        result.max_height = item.max_height;
        result.hit_target = item.hit_target;
        return result;
    }
    struct PublicMeasureCallback {
        MeasuredLayoutItem *item;
        std::exception_ptr *error;
    };

    template <typename Call>
    inline std::expected<LayoutResult, Error> measured_layout(
        core::Rect bounds, std::span<MeasuredLayoutItem> items, Call &&call) {
        (void)bounds;
        if (items.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::vector<libliui_ui_layout_measured_item> converted(items.size());
        std::vector<PublicMeasureCallback> callbacks(items.size());
        std::exception_ptr callback_error;
        for (std::size_t i = 0; i < items.size(); ++i) {
            libliui_ui_layout_measured_item_init(&converted[i]);
            converted[i].item = to_public_item(items[i].item);
            if (!items[i].measure) {
                continue;
            }
            callbacks[i] = PublicMeasureCallback{&items[i], &callback_error};
            converted[i].userdata = &callbacks[i];
            converted[i].measure = [](void *userdata, std::uint32_t,
                                      libliui_ui_layout_measure_context context)
                -> libliui_ui_size {
                auto &callback = *static_cast<PublicMeasureCallback *>(userdata);
                if (*callback.error) {
                    return libliui_ui_size{0.0f, 0.0f};
                }
                try {
                    const LayoutSize size = callback.item->measure(
                        LayoutMeasureContext{context.max_width,
                                             context.max_height});
                    return libliui_ui_size{size.width, size.height};
                } catch (...) {
                    *callback.error = std::current_exception();
                    return libliui_ui_size{0.0f, 0.0f};
                }
            };
        }
        std::vector<libliui_rect> rects(items.size());
        libliui_ui_layout_result public_result{};
        public_result.struct_size = sizeof(public_result);
        const libliui_result result = call(
            converted.empty() ? nullptr : converted.data(),
            static_cast<std::uint32_t>(converted.size()),
            rects.empty() ? nullptr : rects.data(),
            static_cast<std::uint32_t>(rects.size()), &public_result);
        if (callback_error) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        LayoutResult output;
        output.rects.reserve(rects.size());
        for (const libliui_rect &rect : rects) {
            output.rects.push_back(from_public_rect(rect));
        }
        output.content_width = public_result.content_width;
        output.content_height = public_result.content_height;
        output.overflow = public_result.overflow;
        return output;
    }
} // namespace detail

inline std::expected<LayoutResult, Error>
flow_layout(core::Rect bounds, std::span<const LayoutItem> items,
            const LayoutFlowOptions &options = {}) {
    if (items.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    std::vector<libliui_ui_layout_item> converted;
    converted.reserve(items.size());
    for (const LayoutItem &item : items) {
        converted.push_back(detail::to_public_item(item));
    }
    libliui_ui_layout_flow_options public_options{};
    public_options.struct_size = sizeof(public_options);
    public_options.direction =
        static_cast<std::uint32_t>(options.direction);
    public_options.wrap = options.wrap;
    public_options.justify = static_cast<std::uint32_t>(options.justify);
    public_options.stretch = options.stretch;
    public_options.align = static_cast<std::uint32_t>(options.align);
    public_options.gap = options.gap;
    public_options.cross_gap = options.cross_gap;
    public_options.padding = detail::to_public_insets(options.padding);
    public_options.pixel_scale = options.pixel_scale;

    std::vector<libliui_rect> rects(items.size());
    libliui_ui_layout_result public_result{};
    public_result.struct_size = sizeof(public_result);
    const libliui_result result = libliui_ui_layout_flow(
        detail::to_public_rect(bounds), converted.empty() ? nullptr
                                                          : converted.data(),
        static_cast<std::uint32_t>(converted.size()), &public_options,
        rects.empty() ? nullptr : rects.data(),
        static_cast<std::uint32_t>(rects.size()), &public_result);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    LayoutResult output;
    output.rects.reserve(rects.size());
    for (const libliui_rect &rect : rects) {
        output.rects.push_back(detail::from_public_rect(rect));
    }
    output.content_width = public_result.content_width;
    output.content_height = public_result.content_height;
    output.overflow = public_result.overflow;
    return output;
}

inline std::expected<LayoutResult, Error>
grid_layout(core::Rect bounds, std::span<const LayoutItem> items,
            const LayoutGridOptions &options = {}) {
    if (items.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    std::vector<libliui_ui_layout_item> converted;
    converted.reserve(items.size());
    for (const LayoutItem &item : items) {
        converted.push_back(detail::to_public_item(item));
    }
    libliui_ui_layout_grid_options public_options{};
    public_options.struct_size = sizeof(public_options);
    public_options.columns = options.columns;
    public_options.min_cell_width = options.min_cell_width;
    public_options.gap = options.gap;
    public_options.row_gap = options.row_gap;
    public_options.row_height = options.row_height;
    public_options.padding = detail::to_public_insets(options.padding);
    public_options.pixel_scale = options.pixel_scale;

    std::vector<libliui_rect> rects(items.size());
    libliui_ui_layout_result public_result{};
    public_result.struct_size = sizeof(public_result);
    const libliui_result result = libliui_ui_layout_grid(
        detail::to_public_rect(bounds), converted.empty() ? nullptr
                                                          : converted.data(),
        static_cast<std::uint32_t>(converted.size()), &public_options,
        rects.empty() ? nullptr : rects.data(),
        static_cast<std::uint32_t>(rects.size()), &public_result);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    LayoutResult output;
    output.rects.reserve(rects.size());
    for (const libliui_rect &rect : rects) {
        output.rects.push_back(detail::from_public_rect(rect));
    }
    output.content_width = public_result.content_width;
    output.content_height = public_result.content_height;
    output.overflow = public_result.overflow;
    return output;
}

inline std::expected<LayoutResult, Error> flow_measured_layout(
    core::Rect bounds, std::span<MeasuredLayoutItem> items,
    const LayoutFlowOptions &options = {}) {
    libliui_ui_layout_flow_options public_options{};
    public_options.struct_size = sizeof(public_options);
    public_options.direction = static_cast<std::uint32_t>(options.direction);
    public_options.wrap = options.wrap;
    public_options.justify = static_cast<std::uint32_t>(options.justify);
    public_options.stretch = options.stretch;
    public_options.align = static_cast<std::uint32_t>(options.align);
    public_options.gap = options.gap;
    public_options.cross_gap = options.cross_gap;
    public_options.padding = detail::to_public_insets(options.padding);
    public_options.pixel_scale = options.pixel_scale;
    return detail::measured_layout(
        bounds, items,
        [&](const libliui_ui_layout_measured_item *public_items,
            std::uint32_t count, libliui_rect *rects, std::uint32_t capacity,
            libliui_ui_layout_result *result) {
            return libliui_ui_layout_flow_measured(
                detail::to_public_rect(bounds), public_items, count,
                &public_options, rects, capacity, result);
        });
}

inline std::expected<LayoutResult, Error> grid_measured_layout(
    core::Rect bounds, std::span<MeasuredLayoutItem> items,
    const LayoutGridOptions &options = {}) {
    libliui_ui_layout_grid_options public_options{};
    public_options.struct_size = sizeof(public_options);
    public_options.columns = options.columns;
    public_options.min_cell_width = options.min_cell_width;
    public_options.gap = options.gap;
    public_options.row_gap = options.row_gap;
    public_options.row_height = options.row_height;
    public_options.padding = detail::to_public_insets(options.padding);
    public_options.pixel_scale = options.pixel_scale;
    return detail::measured_layout(
        bounds, items,
        [&](const libliui_ui_layout_measured_item *public_items,
            std::uint32_t count, libliui_rect *rects, std::uint32_t capacity,
            libliui_ui_layout_result *result) {
            return libliui_ui_layout_grid_measured(
                detail::to_public_rect(bounds), public_items, count,
                &public_options, rects, capacity, result);
        });
}

inline std::expected<LayoutWidthClass, Error>
width_class(float width, const LayoutBreakpoints &breakpoints = {}) {
    libliui_ui_breakpoints public_breakpoints{};
    public_breakpoints.struct_size = sizeof(public_breakpoints);
    public_breakpoints.compact_max = breakpoints.compact_max;
    public_breakpoints.expanded_min = breakpoints.expanded_min;
    libliui_ui_width_class result = LIBLIUI_UI_WIDTH_COMPACT;
    const libliui_result code = libliui_ui_layout_width_class(
        width, &public_breakpoints, &result);
    if (code != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(code));
    }
    return static_cast<LayoutWidthClass>(result);
}

inline std::expected<core::Rect, Error>
place_floating(core::Rect anchor, LayoutSize desired, core::Rect bounds,
               float gap = 8.0f, bool prefer_below = true) {
    libliui_rect result{};
    const libliui_result code = libliui_ui_layout_place_floating(
        detail::to_public_rect(anchor),
        libliui_ui_size{desired.width, desired.height},
        detail::to_public_rect(bounds), gap, prefer_below, &result);
    if (code != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(code));
    }
    return detail::from_public_rect(result);
}

inline std::expected<core::Rect, Error>
snap_to_pixel(core::Rect rect, float scale) {
    libliui_rect result{};
    const libliui_result code = libliui_ui_layout_snap_to_pixel(
        detail::to_public_rect(rect), scale, &result);
    if (code != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(code));
    }
    return detail::from_public_rect(result);
}

inline bool overlaps(core::Rect a, core::Rect b, float epsilon = 0.0001f) {
    return libliui_ui_layout_overlaps(detail::to_public_rect(a),
                                      detail::to_public_rect(b), epsilon);
}

inline std::optional<std::pair<std::size_t, std::size_t>>
find_overlap(std::span<const core::Rect> rects, float epsilon = 0.0001f) {
    for (std::size_t i = 0; i < rects.size(); ++i) {
        for (std::size_t j = i + 1; j < rects.size(); ++j) {
            if (overlaps(rects[i], rects[j], epsilon)) {
                return std::pair{i, j};
            }
        }
    }
    return std::nullopt;
}

} // namespace libliui::ui
