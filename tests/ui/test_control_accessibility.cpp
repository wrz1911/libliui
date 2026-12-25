#include "libliui/ui/accessibility.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL control accessibility: %s\n", message);
    }
}

libliui::ui::AccessibleControlDesc base(libliui::ui::BehaviorKind kind) {
    libliui::ui::AccessibleControlDesc desc;
    desc.kind = kind;
    desc.id = 10;
    desc.name = "Control";
    desc.bounds = libliui::core::Rect{0.0f, 0.0f, 100.0f, 40.0f};
    desc.geometry_flags =
        LIBLIUI_UI_A11Y_CONTROL_GEOMETRY_EQUAL_WIDTH;
    return desc;
}

} // namespace

int main() {
    {
        auto desc = base(libliui::ui::BehaviorKind::button);
        desc.name = "Save";
        auto nodes = libliui::ui::make_control_accessibility_nodes(desc);
        check(nodes && nodes->size() == 1 &&
                  (*nodes)[0].role == LIBLIUI_UI_A11Y_ROLE_BUTTON &&
                  ((*nodes)[0].flags & LIBLIUI_UI_A11Y_FLAG_FOCUSABLE) != 0 &&
                  (*nodes)[0].action_count == 1 &&
                  std::string_view((*nodes)[0].actions[0]) == "click",
              "button generates a focusable actionable public node");
    }

    {
        auto desc = base(libliui::ui::BehaviorKind::toggle);
        desc.checked = true;
        auto nodes = libliui::ui::make_control_accessibility_nodes(desc);
        check(nodes && nodes->size() == 1 &&
                  (*nodes)[0].role == LIBLIUI_UI_A11Y_ROLE_TOGGLE_BUTTON &&
                  ((*nodes)[0].flags & LIBLIUI_UI_A11Y_FLAG_CHECKED) != 0 &&
                  std::string_view((*nodes)[0].actions[0]) == "toggle",
              "toggle maps checked state and explicit action");
    }

    {
        auto desc = base(libliui::ui::BehaviorKind::slider);
        desc.value = 0.4f;
        desc.step = 0.05f;
        auto nodes = libliui::ui::make_control_accessibility_nodes(desc);
        check(nodes && nodes->size() == 1 &&
                  (*nodes)[0].role == LIBLIUI_UI_A11Y_ROLE_SLIDER &&
                  ((*nodes)[0].flags & LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC) != 0 &&
                  std::fabs((*nodes)[0].numeric_value - 0.4) < 0.000001 &&
                  (*nodes)[0].numeric_min == 0.0 &&
                  (*nodes)[0].numeric_max == 1.0 &&
                  std::fabs((*nodes)[0].numeric_increment - 0.05) < 0.000001 &&
                  (*nodes)[0].action_count == 3,
              "slider generates numeric value and range metadata");
    }

    {
        const std::array<std::uint64_t, 2> ids{20, 21};
        const std::array<std::string_view, 2> names{"One", "Two"};
        auto desc = base(libliui::ui::BehaviorKind::tabs);
        desc.item_ids = ids;
        desc.item_names = names;
        desc.selected = 1;
        desc.focused = true;
        auto nodes = libliui::ui::make_control_accessibility_nodes(desc);
        check(nodes && nodes->size() == 3 &&
                  (*nodes)[0].role == LIBLIUI_UI_A11Y_ROLE_PAGE_TAB_LIST &&
                  (*nodes)[1].role == LIBLIUI_UI_A11Y_ROLE_PAGE_TAB &&
                  (*nodes)[1].parent == desc.id &&
                  ((*nodes)[2].flags & LIBLIUI_UI_A11Y_FLAG_SELECTED) != 0 &&
                  ((*nodes)[2].flags & LIBLIUI_UI_A11Y_FLAG_FOCUSED) != 0 &&
                  std::string_view((*nodes)[2].name,
                                   (*nodes)[2].name_length) == "Two",
              "tabs generate parent and selected page-tab children");
    }

    {
        const std::array<std::uint64_t, 2> ids{30, 31};
        const std::array<std::string_view, 2> names{"A", "B"};
        auto desc = base(libliui::ui::BehaviorKind::segmented);
        desc.item_ids = ids;
        desc.item_names = names;
        desc.selected = 0;
        auto nodes = libliui::ui::make_control_accessibility_nodes(desc);
        check(nodes && nodes->size() == 3 &&
                  (*nodes)[0].role == LIBLIUI_UI_A11Y_ROLE_GROUPING &&
                  (*nodes)[1].role == LIBLIUI_UI_A11Y_ROLE_RADIO_BUTTON &&
                  ((*nodes)[1].flags & LIBLIUI_UI_A11Y_FLAG_SELECTED) != 0 &&
                  ((*nodes)[1].flags & LIBLIUI_UI_A11Y_FLAG_CHECKED) != 0,
              "segmented generates grouping and checked radio children");
    }

    {
        const std::array<std::uint64_t, 2> ids{40, 41};
        const std::array<std::string_view, 2> names{"Alpha", "Beta"};
        auto desc = base(libliui::ui::BehaviorKind::select);
        desc.item_ids = ids;
        desc.item_names = names;
        desc.selected = 1;
        desc.open = true;
        desc.popup_id = 50;
        desc.popup_bounds = libliui::core::Rect{0.0f, 40.0f, 100.0f, 60.0f};
        auto nodes = libliui::ui::make_control_accessibility_nodes(desc);
        check(nodes && nodes->size() == 4 &&
                  (*nodes)[0].role == LIBLIUI_UI_A11Y_ROLE_BUTTON &&
                  std::string_view((*nodes)[0].value,
                                   (*nodes)[0].value_length) == "Beta" &&
                  (*nodes)[1].role == LIBLIUI_UI_A11Y_ROLE_MENU &&
                  (*nodes)[1].parent == desc.id &&
                  (*nodes)[2].role == LIBLIUI_UI_A11Y_ROLE_MENU_ITEM &&
                  (*nodes)[2].parent == desc.popup_id &&
                  (*nodes)[2].rect.height == 30.0f &&
                  ((*nodes)[3].flags & LIBLIUI_UI_A11Y_FLAG_SELECTED) != 0,
              "open select generates trigger, menu and option nodes");
    }

    {
        libliui_ui_a11y_control_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.kind = LIBLIUI_UI_BEHAVIOR_BUTTON;
        desc.id = 60;
        desc.name = "C";
        desc.name_length = 1;
        desc.bounds = libliui_rect{0.0f, 0.0f, 10.0f, 10.0f};
        std::uint32_t count = 0;
        check(libliui_ui_a11y_make_control_nodes(
                  &desc, nullptr, 0, &count) == LIBLIUI_RESULT_OK &&
                  count == 1,
              "C capacity query returns required node count");
        libliui_ui_a11y_node node{};
        check(libliui_ui_a11y_make_control_nodes(
                  &desc, &node, 1, &count) == LIBLIUI_RESULT_OK &&
                  node.struct_size == sizeof(node) && node.id == 60,
              "C generation writes an initialized public node");
    }

    {
        const std::array<std::uint64_t, 2> ids{65, 66};
        const std::array<std::string_view, 2> names{"Narrow", "Wide"};
        const std::array<libliui::core::Rect, 2> rects{{
            {0.0f, 0.0f, 20.0f, 40.0f},
            {30.0f, 0.0f, 70.0f, 40.0f},
        }};
        auto desc = base(libliui::ui::BehaviorKind::tabs);
        desc.item_ids = ids;
        desc.item_names = names;
        desc.geometry_flags = 0;
        auto missing = libliui::ui::make_control_accessibility_nodes(desc);
        check(!missing.has_value(),
              "multi-item a11y generation rejects missing geometry");
        desc.item_rects = rects;
        auto nodes = libliui::ui::make_control_accessibility_nodes(desc);
        check(nodes && nodes->size() == 3 &&
                  (*nodes)[1].rect.width == 20.0f &&
                  (*nodes)[2].rect.x == 30.0f &&
                  (*nodes)[2].rect.width == 70.0f,
              "a11y item_rects preserve non-uniform geometry");
    }

    {
        const std::array<std::uint64_t, 2> ids{70, 70};
        const std::array<std::string_view, 2> names{"A", "B"};
        auto desc = base(libliui::ui::BehaviorKind::tabs);
        desc.item_ids = ids;
        desc.item_names = names;
        auto nodes = libliui::ui::make_control_accessibility_nodes(desc);
        check(!nodes.has_value(),
              "duplicate stable child ids are rejected before projection");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d control accessibility checks failed\n",
                     failures);
        return 1;
    }
    std::printf("public control accessibility tests passed\n");
    return 0;
}
