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
#include "libliui/ui/menu.h"

namespace libliui::ui {

enum class MenuItemFlag : std::uint32_t {
    none = LIBLIUI_UI_MENU_ITEM_NONE,
    disabled = LIBLIUI_UI_MENU_ITEM_DISABLED,
    checked = LIBLIUI_UI_MENU_ITEM_CHECKED,
    danger = LIBLIUI_UI_MENU_ITEM_DANGER,
    separator = LIBLIUI_UI_MENU_ITEM_SEPARATOR,
};

constexpr MenuItemFlag operator|(MenuItemFlag a, MenuItemFlag b) noexcept {
    return static_cast<MenuItemFlag>(static_cast<std::uint32_t>(a) |
                                     static_cast<std::uint32_t>(b));
}

struct MenuItem {
    std::string_view label;
    std::string_view icon;
    MenuItemFlag flags = MenuItemFlag::none;
};

struct MenuDesc {
    std::span<const MenuItem> items;
    int hovered = -1;
    int focused = -1;
};

struct MenuSize {
    float width = 0.0f;
    float height = 0.0f;
};

struct MenuHit {
    bool hit = false;
    int index = -1;
};

namespace detail {
struct MenuView {
    std::vector<const char *> labels;
    std::vector<std::uint32_t> label_lengths;
    std::vector<const char *> icons;
    std::vector<std::uint32_t> icon_lengths;
    std::vector<std::uint32_t> flags;
};

inline std::expected<MenuView, Error> make_menu_view(const MenuDesc &desc) {
    MenuView view;
    view.labels.reserve(desc.items.size());
    view.label_lengths.reserve(desc.items.size());
    view.icons.reserve(desc.items.size());
    view.icon_lengths.reserve(desc.items.size());
    view.flags.reserve(desc.items.size());
    for (const MenuItem &item : desc.items) {
        if (item.label.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            item.icon.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.labels.push_back(item.label.empty() ? nullptr
                                                 : item.label.data());
        view.label_lengths.push_back(
            static_cast<std::uint32_t>(item.label.size()));
        view.icons.push_back(item.icon.empty() ? nullptr : item.icon.data());
        view.icon_lengths.push_back(
            static_cast<std::uint32_t>(item.icon.size()));
        view.flags.push_back(static_cast<std::uint32_t>(item.flags));
    }
    return view;
}
} // namespace detail

inline std::expected<MenuSize, Error>
measure_menu(const Canvas &canvas, const MenuDesc &desc) {
    auto view = detail::make_menu_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    libliui_ui_menu_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels =
        view->labels.empty() ? nullptr : view->labels.data();
    public_desc.label_lengths =
        view->label_lengths.empty() ? nullptr : view->label_lengths.data();
    public_desc.icons = view->icons.empty() ? nullptr : view->icons.data();
    public_desc.icon_lengths =
        view->icon_lengths.empty() ? nullptr : view->icon_lengths.data();
    public_desc.flags = view->flags.empty() ? nullptr : view->flags.data();
    public_desc.item_count =
        static_cast<std::uint32_t>(view->labels.size());
    public_desc.hovered = desc.hovered;
    public_desc.focused = desc.focused;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_menu_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return MenuSize{width, height};
}

inline std::expected<void, Error>
draw_menu(const Canvas &canvas, core::Rect rect, const MenuDesc &desc) {
    auto view = detail::make_menu_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    libliui_ui_menu_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels =
        view->labels.empty() ? nullptr : view->labels.data();
    public_desc.label_lengths =
        view->label_lengths.empty() ? nullptr : view->label_lengths.data();
    public_desc.icons = view->icons.empty() ? nullptr : view->icons.data();
    public_desc.icon_lengths =
        view->icon_lengths.empty() ? nullptr : view->icon_lengths.data();
    public_desc.flags = view->flags.empty() ? nullptr : view->flags.data();
    public_desc.item_count = static_cast<std::uint32_t>(view->labels.size());
    public_desc.hovered = desc.hovered;
    public_desc.focused = desc.focused;
    return to_expected(libliui_ui_menu_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

/*
 * Stateless flat-menu geometry/hit. Positioning is caller-side and can reuse
 * layout::place_floating with the measured MenuSize.
 */
inline std::expected<core::Rect, Error>
menu_item_rect(const MenuDesc &desc, core::Rect rect, std::uint32_t index) {
    auto view = detail::make_menu_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    libliui_ui_menu_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels =
        view->labels.empty() ? nullptr : view->labels.data();
    public_desc.label_lengths =
        view->label_lengths.empty() ? nullptr : view->label_lengths.data();
    public_desc.icons = view->icons.empty() ? nullptr : view->icons.data();
    public_desc.icon_lengths =
        view->icon_lengths.empty() ? nullptr : view->icon_lengths.data();
    public_desc.flags = view->flags.empty() ? nullptr : view->flags.data();
    public_desc.item_count =
        static_cast<std::uint32_t>(view->labels.size());
    public_desc.hovered = desc.hovered;
    public_desc.focused = desc.focused;
    libliui_rect band{};
    const libliui_result result = libliui_ui_menu_item_rect(
        &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}, index, &band);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return core::Rect{band.x, band.y, band.width, band.height};
}

inline std::expected<MenuHit, Error>
hit_menu(const MenuDesc &desc, core::Rect rect, float x, float y) {
    auto view = detail::make_menu_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    libliui_ui_menu_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels =
        view->labels.empty() ? nullptr : view->labels.data();
    public_desc.label_lengths =
        view->label_lengths.empty() ? nullptr : view->label_lengths.data();
    public_desc.icons = view->icons.empty() ? nullptr : view->icons.data();
    public_desc.icon_lengths =
        view->icon_lengths.empty() ? nullptr : view->icon_lengths.data();
    public_desc.flags = view->flags.empty() ? nullptr : view->flags.data();
    public_desc.item_count =
        static_cast<std::uint32_t>(view->labels.size());
    public_desc.hovered = desc.hovered;
    public_desc.focused = desc.focused;
    bool hit = false;
    std::int32_t index = -1;
    const libliui_result result = libliui_ui_menu_item_at(
        &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}, x, y, &hit,
        &index);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return MenuHit{hit, static_cast<int>(index)};
}

} // namespace libliui::ui
