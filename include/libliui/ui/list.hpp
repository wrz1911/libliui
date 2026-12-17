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
#include "libliui/ui/list.h"

namespace libliui::ui {

enum class ListItemFlag : std::uint32_t {
    none = LIBLIUI_UI_LIST_ITEM_NONE,
    selected = LIBLIUI_UI_LIST_ITEM_SELECTED,
    disabled = LIBLIUI_UI_LIST_ITEM_DISABLED,
};

constexpr ListItemFlag operator|(ListItemFlag a,
                                 ListItemFlag b) noexcept {
    return static_cast<ListItemFlag>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct ListItem {
    std::string_view label;
    std::string_view detail;
    std::string_view icon;
    ListItemFlag flags = ListItemFlag::none;
};

struct ListDesc {
    std::span<const ListItem> items;
    int hovered = -1;
    int focused = -1;
};

struct ListSize {
    float width = 0.0f;
    float height = 0.0f;
};

struct ListHit {
    bool hit = false;
    int index = -1;
};

namespace detail {
struct ListView {
    std::vector<const char *> labels;
    std::vector<std::uint32_t> label_lengths;
    std::vector<const char *> details;
    std::vector<std::uint32_t> detail_lengths;
    std::vector<const char *> icons;
    std::vector<std::uint32_t> icon_lengths;
    std::vector<std::uint32_t> flags;
};

inline std::expected<ListView, Error> make_list_view(const ListDesc &desc) {
    ListView view;
    view.labels.reserve(desc.items.size());
    view.label_lengths.reserve(desc.items.size());
    view.details.reserve(desc.items.size());
    view.detail_lengths.reserve(desc.items.size());
    view.icons.reserve(desc.items.size());
    view.icon_lengths.reserve(desc.items.size());
    view.flags.reserve(desc.items.size());
    for (const ListItem &item : desc.items) {
        if (item.label.empty() ||
            item.label.size() > std::numeric_limits<std::uint32_t>::max() ||
            item.detail.size() > std::numeric_limits<std::uint32_t>::max() ||
            item.icon.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.labels.push_back(item.label.data());
        view.label_lengths.push_back(
            static_cast<std::uint32_t>(item.label.size()));
        view.details.push_back(item.detail.empty() ? nullptr
                                                    : item.detail.data());
        view.detail_lengths.push_back(
            static_cast<std::uint32_t>(item.detail.size()));
        view.icons.push_back(item.icon.empty() ? nullptr : item.icon.data());
        view.icon_lengths.push_back(
            static_cast<std::uint32_t>(item.icon.size()));
        view.flags.push_back(static_cast<std::uint32_t>(item.flags));
    }
    return view;
}

inline libliui_ui_list_desc public_list_desc(const ListDesc &desc,
                                             const ListView &view) {
    libliui_ui_list_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels =
        view.labels.empty() ? nullptr : view.labels.data();
    public_desc.label_lengths =
        view.label_lengths.empty() ? nullptr : view.label_lengths.data();
    public_desc.details =
        view.details.empty() ? nullptr : view.details.data();
    public_desc.detail_lengths =
        view.detail_lengths.empty() ? nullptr : view.detail_lengths.data();
    public_desc.icons = view.icons.empty() ? nullptr : view.icons.data();
    public_desc.icon_lengths =
        view.icon_lengths.empty() ? nullptr : view.icon_lengths.data();
    public_desc.flags = view.flags.empty() ? nullptr : view.flags.data();
    public_desc.item_count =
        static_cast<std::uint32_t>(view.labels.size());
    public_desc.hovered = desc.hovered;
    public_desc.focused = desc.focused;
    return public_desc;
}
} // namespace detail

inline std::expected<ListSize, Error>
measure_list(const Canvas &canvas, const ListDesc &desc) {
    auto view = detail::make_list_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_list_desc public_desc =
        detail::public_list_desc(desc, *view);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_list_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ListSize{width, height};
}

inline std::expected<void, Error>
draw_list(const Canvas &canvas, core::Rect rect, const ListDesc &desc) {
    auto view = detail::make_list_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_list_desc public_desc =
        detail::public_list_desc(desc, *view);
    return to_expected(libliui_ui_list_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

inline std::expected<ListHit, Error>
hit_list(const ListDesc &desc, core::Rect rect, float x, float y) {
    auto view = detail::make_list_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_list_desc public_desc =
        detail::public_list_desc(desc, *view);
    bool hit = false;
    std::int32_t index = -1;
    const libliui_result result = libliui_ui_list_item_at(
        &public_desc, libliui_rect{rect.x, rect.y, rect.width, rect.height}, x,
        y, &hit, &index);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ListHit{hit, index};
}

} // namespace libliui::ui
