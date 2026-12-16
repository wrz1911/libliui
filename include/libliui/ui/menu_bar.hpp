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
#include "libliui/ui/menu_bar.h"

namespace libliui::ui {

enum class MenuBarItemFlag : std::uint32_t {
    none = LIBLIUI_UI_MENU_BAR_ITEM_NONE,
    disabled = LIBLIUI_UI_MENU_BAR_ITEM_DISABLED,
};

struct MenuBarItem {
    std::string_view label;
    MenuBarItemFlag flags = MenuBarItemFlag::none;
};

struct MenuBarDesc {
    std::span<const MenuBarItem> items;
    int selected = -1;
    int hovered = -1;
    int focused = -1;
};

struct MenuBarSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct MenuBarView {
    std::vector<const char *> labels;
    std::vector<std::uint32_t> label_lengths;
    std::vector<std::uint32_t> flags;
};

inline std::expected<MenuBarView, Error>
make_menu_bar_view(const MenuBarDesc &desc) {
    if (desc.items.empty()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    MenuBarView view;
    view.labels.reserve(desc.items.size());
    view.label_lengths.reserve(desc.items.size());
    view.flags.reserve(desc.items.size());
    for (const MenuBarItem &item : desc.items) {
        if (item.label.empty() ||
            item.label.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.labels.push_back(item.label.data());
        view.label_lengths.push_back(
            static_cast<std::uint32_t>(item.label.size()));
        view.flags.push_back(static_cast<std::uint32_t>(item.flags));
    }
    return view;
}

inline libliui_ui_menu_bar_desc public_menu_bar_desc(
    const MenuBarDesc &desc, const MenuBarView &view) {
    libliui_ui_menu_bar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels = view.labels.data();
    public_desc.label_lengths = view.label_lengths.data();
    public_desc.flags = view.flags.data();
    public_desc.item_count =
        static_cast<std::uint32_t>(view.labels.size());
    public_desc.selected = desc.selected;
    public_desc.hovered = desc.hovered;
    public_desc.focused = desc.focused;
    return public_desc;
}
} // namespace detail

inline std::expected<MenuBarSize, Error>
measure_menu_bar(const Canvas &canvas, const MenuBarDesc &desc) {
    auto view = detail::make_menu_bar_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_menu_bar_desc public_desc =
        detail::public_menu_bar_desc(desc, *view);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_menu_bar_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return MenuBarSize{width, height};
}

inline std::expected<void, Error>
draw_menu_bar(const Canvas &canvas, core::Rect rect,
              const MenuBarDesc &desc) {
    auto view = detail::make_menu_bar_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_menu_bar_desc public_desc =
        detail::public_menu_bar_desc(desc, *view);
    return to_expected(libliui_ui_menu_bar_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
