#include <array>
#include <cmath>
#include <cstdio>

#include "libliui/ui/menu.hpp"

namespace {

using libliui::core::Rect;
using libliui::ui::MenuDesc;
using libliui::ui::MenuItem;
using libliui::ui::MenuItemFlag;

bool near(float actual, float expected) {
    return std::fabs(actual - expected) < 0.001f;
}

bool check(bool value, const char *message) {
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
    return value;
}

bool check_rect(const Rect &actual, Rect expected, const char *message) {
    return check(near(actual.x, expected.x) &&
                     near(actual.y, expected.y) &&
                     near(actual.width, expected.width) &&
                     near(actual.height, expected.height),
                 message);
}

} // namespace

int main() {
    bool ok = true;
    MenuItem open;
    open.label = "打开";
    MenuItem separator_item;
    separator_item.flags = MenuItemFlag::separator;
    MenuItem checked;
    checked.label = "已选";
    checked.flags = MenuItemFlag::checked;
    MenuItem danger;
    danger.label = "危险";
    danger.flags = MenuItemFlag::danger | MenuItemFlag::disabled;
    const std::array<MenuItem, 4> items{open, separator_item, checked,
                                        danger};
    MenuDesc menu;
    menu.items = items;
    const Rect rect{10.0f, 20.0f, 200.0f, 150.0f};

    const auto first = libliui::ui::menu_item_rect(menu, rect, 0);
    ok &= check(first.has_value() &&
                     check_rect(*first, {16.0f, 26.0f, 182.0f, 34.0f},
                                "first item geometry"),
                 "first item geometry");
    const auto separator = libliui::ui::menu_item_rect(menu, rect, 1);
    ok &= check(separator.has_value() &&
                     check_rect(*separator,
                                {16.0f, 60.0f, 182.0f, 9.0f},
                                "separator band geometry"),
                 "separator band geometry");
    const auto third = libliui::ui::menu_item_rect(menu, rect, 2);
    ok &= check(third.has_value() &&
                     check_rect(*third, {16.0f, 69.0f, 182.0f, 34.0f},
                                "third item geometry"),
                 "third item geometry");
    const auto fourth = libliui::ui::menu_item_rect(menu, rect, 3);
    ok &= check(fourth.has_value() &&
                     check_rect(*fourth, {16.0f, 103.0f, 182.0f, 34.0f},
                                "fourth item geometry"),
                 "fourth item geometry");
    ok &= check(!libliui::ui::menu_item_rect(menu, rect, 4).has_value(),
                "out-of-range item is rejected");

    const auto first_hit =
        libliui::ui::hit_menu(menu, rect, 20.0f, 30.0f);
    ok &= check(first_hit.has_value() && first_hit->hit &&
                     first_hit->index == 0,
                 "first item hit");
    const auto separator_hit =
        libliui::ui::hit_menu(menu, rect, 20.0f, 65.0f);
    ok &= check(separator_hit.has_value() && !separator_hit->hit &&
                     separator_hit->index == -1,
                 "separator is not selectable");
    const auto third_hit =
        libliui::ui::hit_menu(menu, rect, 20.0f, 75.0f);
    ok &= check(third_hit.has_value() && third_hit->hit &&
                     third_hit->index == 2,
                 "third item hit");
    const auto disabled_hit =
        libliui::ui::hit_menu(menu, rect, 20.0f, 110.0f);
    ok &= check(disabled_hit.has_value() && disabled_hit->hit &&
                     disabled_hit->index == 3,
                 "disabled item geometry is still hit-testable");
    const auto padding_hit =
        libliui::ui::hit_menu(menu, rect, 12.0f, 30.0f);
    ok &= check(padding_hit.has_value() && !padding_hit->hit,
                "inner padding is not an item");

    return ok ? 0 : 1;
}
