#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/timeline.h"

namespace libliui::ui {

enum class TimelineItemFlag : std::uint32_t {
    none = LIBLIUI_UI_TIMELINE_ITEM_NONE,
    active = LIBLIUI_UI_TIMELINE_ITEM_ACTIVE,
    disabled = LIBLIUI_UI_TIMELINE_ITEM_DISABLED,
};

constexpr TimelineItemFlag operator|(TimelineItemFlag a,
                                     TimelineItemFlag b) noexcept {
    return static_cast<TimelineItemFlag>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct TimelineItem {
    std::string_view time;
    std::string_view title;
    std::string_view body;
    TimelineItemFlag flags = TimelineItemFlag::none;
};

struct TimelineDesc {
    std::span<const TimelineItem> items;
    float width = 0.0f;
};

struct TimelineSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct TimelineView {
    std::vector<const char *> times;
    std::vector<std::uint32_t> time_lengths;
    std::vector<const char *> titles;
    std::vector<std::uint32_t> title_lengths;
    std::vector<const char *> bodies;
    std::vector<std::uint32_t> body_lengths;
    std::vector<std::uint32_t> flags;
};

inline std::expected<TimelineView, Error>
make_timeline_view(const TimelineDesc &desc) {
    if (desc.items.empty()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    TimelineView view;
    view.times.reserve(desc.items.size());
    view.time_lengths.reserve(desc.items.size());
    view.titles.reserve(desc.items.size());
    view.title_lengths.reserve(desc.items.size());
    view.bodies.reserve(desc.items.size());
    view.body_lengths.reserve(desc.items.size());
    view.flags.reserve(desc.items.size());
    for (const TimelineItem &item : desc.items) {
        const auto too_long = [](std::string_view value) {
            return value.size() >
                   std::numeric_limits<std::uint32_t>::max();
        };
        if (item.title.empty() || too_long(item.time) ||
            too_long(item.title) || too_long(item.body)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.times.push_back(item.time.empty() ? nullptr : item.time.data());
        view.time_lengths.push_back(
            static_cast<std::uint32_t>(item.time.size()));
        view.titles.push_back(item.title.data());
        view.title_lengths.push_back(
            static_cast<std::uint32_t>(item.title.size()));
        view.bodies.push_back(item.body.empty() ? nullptr
                                                : item.body.data());
        view.body_lengths.push_back(
            static_cast<std::uint32_t>(item.body.size()));
        view.flags.push_back(static_cast<std::uint32_t>(item.flags));
    }
    return view;
}

inline libliui_ui_timeline_desc public_timeline_desc(
    const TimelineDesc &desc, const TimelineView &view) {
    libliui_ui_timeline_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.times = view.times.data();
    public_desc.time_lengths = view.time_lengths.data();
    public_desc.titles = view.titles.data();
    public_desc.title_lengths = view.title_lengths.data();
    public_desc.bodies = view.bodies.data();
    public_desc.body_lengths = view.body_lengths.data();
    public_desc.flags = view.flags.data();
    public_desc.item_count =
        static_cast<std::uint32_t>(view.titles.size());
    public_desc.width = desc.width;
    return public_desc;
}
} // namespace detail

inline std::expected<TimelineSize, Error>
measure_timeline(const Canvas &canvas, const TimelineDesc &desc) {
    auto view = detail::make_timeline_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_timeline_desc public_desc =
        detail::public_timeline_desc(desc, *view);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_timeline_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TimelineSize{width, height};
}

inline std::expected<void, Error>
draw_timeline(const Canvas &canvas, core::Rect rect,
              const TimelineDesc &desc) {
    auto view = detail::make_timeline_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_timeline_desc public_desc =
        detail::public_timeline_desc(desc, *view);
    return to_expected(libliui_ui_timeline_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
