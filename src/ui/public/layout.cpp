#include "libliui/ui/layout.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <new>
#include <span>
#include <vector>

#include "ui/layout.hpp"

namespace {

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width >= 0.0f && rect.height >= 0.0f;
}

bool valid_insets(libliui_ui_insets insets) noexcept {
    return std::isfinite(insets.left) && std::isfinite(insets.top) &&
           std::isfinite(insets.right) && std::isfinite(insets.bottom);
}

bool valid_flow_options(const libliui_ui_layout_flow_options &options) noexcept {
    return options.struct_size >= sizeof(options) &&
           options.direction <= LIBLIUI_UI_LAYOUT_COLUMN &&
           options.justify <= LIBLIUI_UI_LAYOUT_JUSTIFY_SPACE_BETWEEN &&
           options.align <= LIBLIUI_UI_LAYOUT_ALIGN_END &&
           std::isfinite(options.gap) && std::isfinite(options.cross_gap) &&
           std::isfinite(options.pixel_scale) &&
           valid_insets(options.padding);
}

bool valid_grid_options(const libliui_ui_layout_grid_options &options) noexcept {
    return options.struct_size >= sizeof(options) &&
           std::isfinite(options.min_cell_width) &&
           std::isfinite(options.gap) && std::isfinite(options.row_gap) &&
           std::isfinite(options.row_height) &&
           std::isfinite(options.pixel_scale) &&
           valid_insets(options.padding);
}

libliui::ui::layout::Item to_layout_item(
    const libliui_ui_layout_item &item) {
    if (item.struct_size < sizeof(item)) {
        return {};
    }
    return libliui::ui::layout::Item{
        .width = item.width,
        .height = item.height,
        .grow = item.grow,
        .shrink = item.shrink,
        .min_width = item.min_width,
        .max_width = item.max_width,
        .min_height = item.min_height,
        .max_height = item.max_height,
        .hit_target = item.hit_target,
    };
}

libliui::ui::layout::Insets to_layout_insets(libliui_ui_insets insets) {
    return libliui::ui::layout::Insets{
        .left = insets.left,
        .top = insets.top,
        .right = insets.right,
        .bottom = insets.bottom,
    };
}

libliui_rect to_public_rect(const libliui::ui::Rect &rect) noexcept {
    return libliui_rect{rect.x, rect.y, rect.w, rect.h};
}

libliui_ui_layout_flow_options default_flow_options() noexcept {
    libliui_ui_layout_flow_options options{};
    libliui_ui_layout_flow_options_init(&options);
    return options;
}

libliui_ui_layout_grid_options default_grid_options() noexcept {
    libliui_ui_layout_grid_options options{};
    libliui_ui_layout_grid_options_init(&options);
    return options;
}

} // namespace

extern "C" float libliui_ui_layout_minimum_hit_target(void) {
    return 28.0f;
}

extern "C" void
libliui_ui_layout_item_init(libliui_ui_layout_item *item) {
    if (item == nullptr) {
        return;
    }
    *item = libliui_ui_layout_item{};
    item->struct_size = sizeof(*item);
    item->max_width = std::numeric_limits<float>::infinity();
    item->max_height = std::numeric_limits<float>::infinity();
}

extern "C" void
libliui_ui_layout_flow_options_init(
    libliui_ui_layout_flow_options *options) {
    if (options == nullptr) {
        return;
    }
    *options = libliui_ui_layout_flow_options{};
    options->struct_size = sizeof(*options);
    options->direction = LIBLIUI_UI_LAYOUT_ROW;
    options->wrap = true;
    options->justify = LIBLIUI_UI_LAYOUT_JUSTIFY_START;
    options->stretch = false;
    options->align = LIBLIUI_UI_LAYOUT_ALIGN_START;
    options->gap = 8.0f;
    options->cross_gap = 8.0f;
}

extern "C" void
libliui_ui_layout_grid_options_init(
    libliui_ui_layout_grid_options *options) {
    if (options == nullptr) {
        return;
    }
    *options = libliui_ui_layout_grid_options{};
    options->struct_size = sizeof(*options);
    options->gap = 8.0f;
    options->row_gap = 8.0f;
}

extern "C" void
libliui_ui_layout_breakpoints_init(libliui_ui_breakpoints *breakpoints) {
    if (breakpoints == nullptr) {
        return;
    }
    *breakpoints = libliui_ui_breakpoints{};
    breakpoints->struct_size = sizeof(*breakpoints);
    breakpoints->compact_max = 600.0f;
    breakpoints->expanded_min = 960.0f;
}

extern "C" libliui_result
libliui_ui_layout_flow(libliui_rect bounds,
                       const libliui_ui_layout_item *items,
                       uint32_t item_count,
                       const libliui_ui_layout_flow_options *options,
                       libliui_rect *out_rects,
                       uint32_t out_rect_capacity,
                       libliui_ui_layout_result *out_result) {
    if (!valid_rect(bounds) || out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result) ||
        (items == nullptr && item_count != 0) ||
        out_rect_capacity < item_count ||
        (out_rects == nullptr && item_count != 0)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_ui_layout_flow_options defaults = default_flow_options();
    const libliui_ui_layout_flow_options &actual =
        options != nullptr ? *options : defaults;
    if (!valid_flow_options(actual)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (uint32_t i = 0; i < item_count; ++i) {
        if (items[i].struct_size < sizeof(items[i])) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    try {
        std::vector<libliui::ui::layout::Item> converted;
        converted.reserve(item_count);
        for (uint32_t i = 0; i < item_count; ++i) {
            converted.push_back(to_layout_item(items[i]));
        }
        libliui::ui::layout::FlowOptions internal{};
        internal.direction =
            static_cast<libliui::ui::layout::Direction>(actual.direction);
        internal.wrap = actual.wrap;
        internal.justify =
            static_cast<libliui::ui::layout::Justify>(actual.justify);
        internal.stretch = actual.stretch;
        internal.align =
            static_cast<libliui::ui::layout::CrossAlign>(actual.align);
        internal.gap = actual.gap;
        internal.cross_gap = actual.cross_gap;
        internal.padding = to_layout_insets(actual.padding);
        internal.pixel_scale = actual.pixel_scale;

        const libliui::ui::layout::Result result =
            libliui::ui::layout::flow(
                libliui::ui::Rect{bounds.x, bounds.y, bounds.width,
                                  bounds.height},
                std::span<const libliui::ui::layout::Item>(converted),
                internal);
        if (result.rects.size() != item_count) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        for (uint32_t i = 0; i < item_count; ++i) {
            out_rects[i] = to_public_rect(result.rects[i]);
        }
        out_result->count = item_count;
        out_result->content_width = result.content_width;
        out_result->content_height = result.content_height;
        out_result->overflow = result.overflow;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_layout_grid(libliui_rect bounds,
                       const libliui_ui_layout_item *items,
                       uint32_t item_count,
                       const libliui_ui_layout_grid_options *options,
                       libliui_rect *out_rects,
                       uint32_t out_rect_capacity,
                       libliui_ui_layout_result *out_result) {
    if (!valid_rect(bounds) || out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result) ||
        (items == nullptr && item_count != 0) ||
        out_rect_capacity < item_count ||
        (out_rects == nullptr && item_count != 0)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_ui_layout_grid_options defaults = default_grid_options();
    const libliui_ui_layout_grid_options &actual =
        options != nullptr ? *options : defaults;
    if (!valid_grid_options(actual)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (uint32_t i = 0; i < item_count; ++i) {
        if (items[i].struct_size < sizeof(items[i])) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    try {
        std::vector<libliui::ui::layout::Item> converted;
        converted.reserve(item_count);
        for (uint32_t i = 0; i < item_count; ++i) {
            converted.push_back(to_layout_item(items[i]));
        }
        libliui::ui::layout::GridOptions internal{};
        internal.columns = actual.columns;
        internal.min_cell_width = actual.min_cell_width;
        internal.gap = actual.gap;
        internal.row_gap = actual.row_gap;
        internal.row_height = actual.row_height;
        internal.padding = to_layout_insets(actual.padding);
        internal.pixel_scale = actual.pixel_scale;

        const libliui::ui::layout::Result result =
            libliui::ui::layout::grid(
                libliui::ui::Rect{bounds.x, bounds.y, bounds.width,
                                  bounds.height},
                std::span<const libliui::ui::layout::Item>(converted),
                internal);
        if (result.rects.size() != item_count) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        for (uint32_t i = 0; i < item_count; ++i) {
            out_rects[i] = to_public_rect(result.rects[i]);
        }
        out_result->count = item_count;
        out_result->content_width = result.content_width;
        out_result->content_height = result.content_height;
        out_result->overflow = result.overflow;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_ui_layout_measured_item_init(
    libliui_ui_layout_measured_item *item) {
    if (item == nullptr) {
        return;
    }
    item->struct_size = sizeof(*item);
    libliui_ui_layout_item_init(&item->item);
    item->measure = nullptr;
    item->userdata = nullptr;
}

extern "C" libliui_result libliui_ui_layout_flow_measured(
    libliui_rect bounds, const libliui_ui_layout_measured_item *items,
    uint32_t item_count, const libliui_ui_layout_flow_options *options,
    libliui_rect *out_rects, uint32_t out_rect_capacity,
    libliui_ui_layout_result *out_result) {
    libliui_ui_layout_flow_options defaults{};
    libliui_ui_layout_flow_options_init(&defaults);
    const libliui_ui_layout_flow_options &actual =
        options != nullptr ? *options : defaults;
    if (!valid_rect(bounds) || !valid_flow_options(actual) ||
        (item_count != 0 && (items == nullptr || out_rects == nullptr)) ||
        out_rect_capacity < item_count || out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    bool callback_valid = true;
    try {
        std::vector<libliui::ui::layout::MeasuredItem> converted;
        converted.reserve(item_count);
        for (uint32_t i = 0; i < item_count; ++i) {
            if (items[i].struct_size < sizeof(items[i]) ||
                items[i].item.struct_size < sizeof(items[i].item)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            libliui::ui::layout::MeasuredItem item;
            item.item = to_layout_item(items[i].item);
            if (items[i].measure != nullptr) {
                const auto measure = items[i].measure;
                void *userdata = items[i].userdata;
                item.measure = [measure, userdata, &callback_valid,
                                i](libliui::ui::layout::MeasureContext context)
                    -> libliui::ui::Size {
                    const libliui_ui_size size = measure(
                        userdata, i,
                        libliui_ui_layout_measure_context{
                            sizeof(libliui_ui_layout_measure_context),
                            context.max_width, context.max_height});
                    if (!std::isfinite(size.width) ||
                        !std::isfinite(size.height) || size.width < 0.0f ||
                        size.height < 0.0f) {
                        callback_valid = false;
                        return libliui::ui::Size{0.0f, 0.0f};
                    }
                    return libliui::ui::Size{size.width, size.height};
                };
            }
            converted.push_back(std::move(item));
        }
        libliui::ui::layout::FlowOptions internal{};
        internal.direction =
            static_cast<libliui::ui::layout::Direction>(actual.direction);
        internal.wrap = actual.wrap;
        internal.justify =
            static_cast<libliui::ui::layout::Justify>(actual.justify);
        internal.stretch = actual.stretch;
        internal.align =
            static_cast<libliui::ui::layout::CrossAlign>(actual.align);
        internal.gap = actual.gap;
        internal.cross_gap = actual.cross_gap;
        internal.padding = to_layout_insets(actual.padding);
        internal.pixel_scale = actual.pixel_scale;
        const auto result = libliui::ui::layout::flow_measured(
            libliui::ui::Rect{bounds.x, bounds.y, bounds.width, bounds.height},
            converted, internal);
        if (!callback_valid) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (result.rects.size() != item_count) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        for (uint32_t i = 0; i < item_count; ++i) {
            out_rects[i] = to_public_rect(result.rects[i]);
        }
        out_result->count = item_count;
        out_result->content_width = result.content_width;
        out_result->content_height = result.content_height;
        out_result->overflow = result.overflow;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result libliui_ui_layout_grid_measured(
    libliui_rect bounds, const libliui_ui_layout_measured_item *items,
    uint32_t item_count, const libliui_ui_layout_grid_options *options,
    libliui_rect *out_rects, uint32_t out_rect_capacity,
    libliui_ui_layout_result *out_result) {
    libliui_ui_layout_grid_options defaults{};
    libliui_ui_layout_grid_options_init(&defaults);
    const libliui_ui_layout_grid_options &actual =
        options != nullptr ? *options : defaults;
    if (!valid_rect(bounds) || !valid_grid_options(actual) ||
        (item_count != 0 && (items == nullptr || out_rects == nullptr)) ||
        out_rect_capacity < item_count || out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    bool callback_valid = true;
    try {
        std::vector<libliui::ui::layout::MeasuredItem> converted;
        converted.reserve(item_count);
        for (uint32_t i = 0; i < item_count; ++i) {
            if (items[i].struct_size < sizeof(items[i]) ||
                items[i].item.struct_size < sizeof(items[i].item)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            libliui::ui::layout::MeasuredItem item;
            item.item = to_layout_item(items[i].item);
            if (items[i].measure != nullptr) {
                const auto measure = items[i].measure;
                void *userdata = items[i].userdata;
                item.measure = [measure, userdata, &callback_valid,
                                i](libliui::ui::layout::MeasureContext context)
                    -> libliui::ui::Size {
                    const libliui_ui_size size = measure(
                        userdata, i,
                        libliui_ui_layout_measure_context{
                            sizeof(libliui_ui_layout_measure_context),
                            context.max_width, context.max_height});
                    if (!std::isfinite(size.width) ||
                        !std::isfinite(size.height) || size.width < 0.0f ||
                        size.height < 0.0f) {
                        callback_valid = false;
                        return libliui::ui::Size{0.0f, 0.0f};
                    }
                    return libliui::ui::Size{size.width, size.height};
                };
            }
            converted.push_back(std::move(item));
        }
        libliui::ui::layout::GridOptions internal{};
        internal.columns = actual.columns;
        internal.min_cell_width = actual.min_cell_width;
        internal.gap = actual.gap;
        internal.row_gap = actual.row_gap;
        internal.row_height = actual.row_height;
        internal.padding = to_layout_insets(actual.padding);
        internal.pixel_scale = actual.pixel_scale;
        const auto result = libliui::ui::layout::grid_measured(
            libliui::ui::Rect{bounds.x, bounds.y, bounds.width, bounds.height},
            converted, internal);
        if (!callback_valid) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (result.rects.size() != item_count) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        for (uint32_t i = 0; i < item_count; ++i) {
            out_rects[i] = to_public_rect(result.rects[i]);
        }
        out_result->count = item_count;
        out_result->content_width = result.content_width;
        out_result->content_height = result.content_height;
        out_result->overflow = result.overflow;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_layout_width_class(float width,
                              const libliui_ui_breakpoints *breakpoints,
                              libliui_ui_width_class *out_class) {
    if (out_class == nullptr ||
        (breakpoints != nullptr &&
         breakpoints->struct_size < sizeof(*breakpoints))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::ui::layout::Breakpoints internal{};
    if (breakpoints != nullptr) {
        internal.compact_max = breakpoints->compact_max;
        internal.expanded_min = breakpoints->expanded_min;
    }
    const libliui::ui::layout::WidthClass result =
        libliui::ui::layout::width_class(width, internal);
    *out_class = static_cast<libliui_ui_width_class>(result);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_layout_place_floating(libliui_rect anchor,
                                 libliui_ui_size desired,
                                 libliui_rect bounds,
                                 float gap,
                                 bool prefer_below,
                                 libliui_rect *out_rect) {
    if (out_rect == nullptr || !valid_rect(anchor) || !valid_rect(bounds) ||
        !std::isfinite(desired.width) || !std::isfinite(desired.height) ||
        desired.width < 0.0f || desired.height < 0.0f ||
        !std::isfinite(gap)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui::ui::Rect result = libliui::ui::layout::place_floating(
        libliui::ui::Rect{anchor.x, anchor.y, anchor.width, anchor.height},
        libliui::ui::Size{desired.width, desired.height},
        libliui::ui::Rect{bounds.x, bounds.y, bounds.width, bounds.height},
        gap, prefer_below);
    *out_rect = to_public_rect(result);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_layout_snap_to_pixel(libliui_rect rect,
                               float scale,
                               libliui_rect *out_rect) {
    if (out_rect == nullptr || !valid_rect(rect) || !std::isfinite(scale) ||
        scale <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui::ui::Rect result = libliui::ui::layout::snap_to_pixel(
        libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height}, scale);
    *out_rect = to_public_rect(result);
    return LIBLIUI_RESULT_OK;
}

extern "C" bool
libliui_ui_layout_overlaps(libliui_rect a, libliui_rect b, float epsilon) {
    return libliui::ui::layout::overlaps(
        libliui::ui::Rect{a.x, a.y, a.width, a.height},
        libliui::ui::Rect{b.x, b.y, b.width, b.height}, epsilon);
}
