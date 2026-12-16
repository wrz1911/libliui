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
#include "libliui/ui/tree_view.h"

namespace libliui::ui {

enum class TreeItemFlag : std::uint32_t {
    none = LIBLIUI_UI_TREE_ITEM_NONE,
    selected = LIBLIUI_UI_TREE_ITEM_SELECTED,
    disabled = LIBLIUI_UI_TREE_ITEM_DISABLED,
    has_children = LIBLIUI_UI_TREE_ITEM_HAS_CHILDREN,
    expanded = LIBLIUI_UI_TREE_ITEM_EXPANDED,
};

constexpr TreeItemFlag operator|(TreeItemFlag a, TreeItemFlag b) noexcept {
    return static_cast<TreeItemFlag>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct TreeItem {
    std::string_view label;
    std::string_view detail;
    std::string_view icon;
    std::uint32_t depth = 0;
    TreeItemFlag flags = TreeItemFlag::none;
};

struct TreeViewDesc {
    std::span<const TreeItem> items;
    int hovered = -1;
    int focused = -1;
};

struct TreeViewSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct TreeViewData {
    std::vector<const char *> labels;
    std::vector<std::uint32_t> label_lengths;
    std::vector<const char *> details;
    std::vector<std::uint32_t> detail_lengths;
    std::vector<const char *> icons;
    std::vector<std::uint32_t> icon_lengths;
    std::vector<std::uint32_t> depths;
    std::vector<std::uint32_t> flags;
};

inline std::expected<TreeViewData, Error>
make_tree_view_data(const TreeViewDesc &desc) {
    TreeViewData view;
    view.labels.reserve(desc.items.size());
    view.label_lengths.reserve(desc.items.size());
    view.details.reserve(desc.items.size());
    view.detail_lengths.reserve(desc.items.size());
    view.icons.reserve(desc.items.size());
    view.icon_lengths.reserve(desc.items.size());
    view.depths.reserve(desc.items.size());
    view.flags.reserve(desc.items.size());
    for (const TreeItem &item : desc.items) {
        if (item.label.empty() || item.depth > 8 ||
            item.label.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            item.detail.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            item.icon.size() >
                std::numeric_limits<std::uint32_t>::max()) {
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
        view.depths.push_back(item.depth);
        view.flags.push_back(static_cast<std::uint32_t>(item.flags));
    }
    return view;
}

inline libliui_ui_tree_view_desc public_tree_view_desc(
    const TreeViewDesc &desc, const TreeViewData &view) {
    libliui_ui_tree_view_desc public_desc{};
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
    public_desc.depths =
        view.depths.empty() ? nullptr : view.depths.data();
    public_desc.flags = view.flags.empty() ? nullptr : view.flags.data();
    public_desc.item_count =
        static_cast<std::uint32_t>(view.labels.size());
    public_desc.hovered = desc.hovered;
    public_desc.focused = desc.focused;
    return public_desc;
}
} // namespace detail

inline std::expected<TreeViewSize, Error>
measure_tree_view(const Canvas &canvas, const TreeViewDesc &desc) {
    auto data = detail::make_tree_view_data(desc);
    if (!data) {
        return std::unexpected(data.error());
    }
    const libliui_ui_tree_view_desc public_desc =
        detail::public_tree_view_desc(desc, *data);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_tree_view_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TreeViewSize{width, height};
}

inline std::expected<void, Error>
draw_tree_view(const Canvas &canvas, core::Rect rect,
               const TreeViewDesc &desc) {
    auto data = detail::make_tree_view_data(desc);
    if (!data) {
        return std::unexpected(data.error());
    }
    const libliui_ui_tree_view_desc public_desc =
        detail::public_tree_view_desc(desc, *data);
    return to_expected(libliui_ui_tree_view_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
