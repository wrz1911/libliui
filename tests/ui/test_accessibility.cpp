#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/ui.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

const libliui::ui::AccessibleNode *node_by_id(
    const std::vector<libliui::ui::AccessibleNode> &nodes, std::uint64_t id,
    libliui::ui::AccessibleRole role) {
    for (const auto &node : nodes) {
        if (node.id == id && node.role == role) {
            return &node;
        }
    }
    return nullptr;
}

const libliui::ui::AccessibleNode *node_by_name(
    const std::vector<libliui::ui::AccessibleNode> &nodes,
    std::string_view name, libliui::ui::AccessibleRole role) {
    for (const auto &node : nodes) {
        if (node.name == name && node.role == role) {
            return &node;
        }
    }
    return nullptr;
}

const libliui::ui::AccessibleNode *node_by_role(
    const std::vector<libliui::ui::AccessibleNode> &nodes,
    libliui::ui::AccessibleRole role) {
    for (const auto &node : nodes) {
        if (node.role == role) {
            return &node;
        }
    }
    return nullptr;
}

} // namespace

int main() {
    using namespace libliui::ui;

    libliui::text::Fonts fonts{};
    libliui::text::Shaper shaper{fonts};
    Painter painter{shaper, fonts};
    const Theme theme = Theme::light();
    const TextStyle style = theme.style(type::label, theme.text);

    {
        Ui plain_ui;
        FrameInput plain_input;
        painter.begin(1.0f, 0.0f, 0.0f);
        plain_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, plain_input);
        (void)plain_ui.button(plain_ui.id("plain-button"), Rect{0, 0, 120, 36}, "Plain");
        plain_ui.end();
        check(plain_ui.accessibility().empty(),
              "accessibility nodes are opt-in and collected only when enabled");
    }

    {
        Ui window_ui;
        FrameInput window_input;
        window_ui.set_accessibility_enabled(true);
        painter.begin(1.0f, 0.0f, 0.0f);
        window_ui.begin(painter, theme, 320.0f, 240.0f, 0.0, window_input);
        const Id window_id = window_ui.id("a11y-window");
        window_ui.accessibility_window(window_id, {0, 0, 320, 240},
                                       "Window title");
        const Id window_button_id = window_ui.id("a11y-window-button");
        (void)window_ui.button(window_button_id, Rect{0, 0, 120, 36},
                               "Window button");
        window_ui.end();
        const auto &window_nodes = window_ui.accessibility();
        const auto *window_node =
            node_by_id(window_nodes, window_id, AccessibleRole::window);
        check(window_node != nullptr && window_node->name == "Window title" &&
                  window_node->active && window_node->parent == 0,
              "window node exposes role, name, active state, and root parent");
        const auto *window_button =
            node_by_id(window_nodes, window_button_id,
                       AccessibleRole::button);
        check(window_button != nullptr &&
                  window_button->parent == window_id,
              "top-level controls become children of the window node");
    }

    Ui ui;
    FrameInput input;
    ui.set_accessibility_enabled(true);
    std::string name = "Ada";
    std::string password = "s3cret";
    std::string note = "Line one";
    bool enabled = true;
    float amount = 0.5f;
    std::array<std::string_view, 3> tabs_labels{"One", "Two", "Three"};
    int selected_tab = 1;
    std::array<std::string_view, 2> segment_labels{"Left", "Right"};
    int selected_segment = 0;
    Id save_id = 0;
    Id close_id = 0;
    Id text_id = 0;
    Id secret_id = 0;
    Id toggle_id = 0;
    Id slider_id = 0;
    Id chip_id = 0;
    Id link_id = 0;
    Id tabs_id = 0;
    Id area_id = 0;
    Id segment_id = 0;
    Id tip_button_id = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    ui.begin(painter, theme, 480.0f, 360.0f, 0.0, input);
    save_id = ui.id("a11y-save");
    close_id = ui.id("a11y-close");
    text_id = ui.id("a11y-name");
    secret_id = ui.id("a11y-password");
    toggle_id = ui.id("a11y-toggle");
    slider_id = ui.id("a11y-slider");
    chip_id = ui.id("a11y-chip");
    link_id = ui.id("a11y-link");
    tabs_id = ui.id("a11y-tabs");
    area_id = ui.id("a11y-area");
    segment_id = ui.id("a11y-segments");
    tip_button_id = ui.id("a11y-tip-button");
    ui.focus = save_id;
    (void)ui.button(save_id, Rect{0, 0, 120, 36}, "Save");
    (void)ui.button(tip_button_id, Rect{380, 0, 80, 36}, "Run",
                    ButtonKind::secondary, "", "Runs the task");
    (void)ui.icon_button(close_id, Rect{140, 0, 36, 36}, "x", 16, false, "Close");
    (void)ui.label({0, 48, 200, 24}, "Static label", style);
    (void)ui.label({0, 320, 100, 24}, "A\xF0\x9F\x98\x80", style);
    (void)ui.text_box(text_id, Rect{0, 80, 220, 40}, name, "Name", "", "Ctrl K");
    (void)ui.text_box(secret_id, Rect{240, 80, 220, 40}, password, "Password",
                      "", "", true);
    (void)ui.text_area(area_id, Rect{0, 132, 220, 80}, note, "Note", false);
    (void)ui.toggle(toggle_id, Rect{240, 132, 46, 26}, enabled);
    (void)ui.slider(slider_id, Rect{240, 176, 180, 24}, amount);
    (void)ui.chip(chip_id, Rect{240, 208, 110, 32}, "Filter", true);
    (void)ui.link(link_id, Rect{0, 240, 100, 24}, "Docs", style);
    (void)ui.tabs(tabs_id, Rect{0, 272, 300, 38}, tabs_labels, selected_tab);
    (void)ui.segmented(segment_id, Rect{0, 316, 200, 32}, segment_labels,
                       selected_segment);
    ui.end();

    const auto &nodes = ui.accessibility();
    const auto *save = node_by_id(nodes, save_id, AccessibleRole::button);
    check(save != nullptr && save->name == "Save" && save->focused &&
              save->focusable && !save->focus_visible && save->parent == 0,
          "button exposes role, name, and focus state");
    const auto *tip_button =
        node_by_id(nodes, tip_button_id, AccessibleRole::button);
    check(tip_button != nullptr && tip_button->name == "Run" &&
              tip_button->description == "Runs the task",
          "button exposes its tooltip as an accessible description");
    const auto *close = node_by_id(nodes, close_id, AccessibleRole::button);
    check(close != nullptr && close->name == "Close",
          "icon button exposes its tooltip as accessible name");
    const auto *text = node_by_id(nodes, text_id, AccessibleRole::text_field);
    check(text != nullptr && text->name == "Name" && text->value == "Ada" &&
              text->focusable && text->help_text == "Ctrl K" && text->has_text &&
              text->text_caret == 0 && text->text_anchor == 0 &&
              text->text_rects.size() == 3 &&
              text->text_rects[0].w > 0.0f &&
              text->text_rects[0].h > 0.0f &&
              text->text_rects[1].x > text->text_rects[0].x,
          "text box exposes placeholder name, value, caret, and shortcut help text");
    const auto *secret = node_by_id(nodes, secret_id, AccessibleRole::password_text);
    check(secret != nullptr && secret->name == "Password" && secret->value.empty() &&
              !secret->has_text,
          "secret text box does not expose its value or Text interface");
    const auto *area = node_by_id(nodes, area_id, AccessibleRole::text_area);
    check(area != nullptr && area->name == "Note" && area->value == "Line one" &&
              area->has_text && area->text_rects.size() == 8,
          "text area exposes name, value, and text semantics");
    const auto *toggle = node_by_id(nodes, toggle_id, AccessibleRole::switch_control);
    check(toggle != nullptr && toggle->checked,
          "toggle exposes switch checked state");
    const auto *slider = node_by_id(nodes, slider_id, AccessibleRole::slider);
    check(slider != nullptr && slider->value == "50%" && slider->has_numeric &&
              slider->numeric_value == 50.0 && slider->numeric_min == 0.0 &&
              slider->numeric_max == 100.0 && slider->numeric_increment == 1.0,
          "slider exposes percentage text and numeric value semantics");
    const auto *chip = node_by_id(nodes, chip_id, AccessibleRole::toggle_button);
    check(chip != nullptr && chip->name == "Filter" && chip->checked,
          "chip exposes toggle name and checked state");
    const auto *link = node_by_id(nodes, link_id, AccessibleRole::link);
    check(link != nullptr && link->name == "Docs", "link exposes its name");
    const auto *label = node_by_name(nodes, "Static label", AccessibleRole::label);
    check(label != nullptr && !label->focusable && label->has_text &&
              label->text_rects.size() == 12,
          "label exposes text without focus");
    const auto *emoji_label =
        node_by_name(nodes, "A\xF0\x9F\x98\x80", AccessibleRole::label);
    check(emoji_label != nullptr && emoji_label->text_rects.size() == 2,
          "label geometry maps UTF-8 code points");

    Ui clipped_ui;
    FrameInput clipped_input;
    clipped_ui.set_accessibility_enabled(true);
    painter.begin(1.0f, 0.0f, 0.0f);
    clipped_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, clipped_input);
    (void)clipped_ui.label({0, 0, 60, 24}, "Hello world", style);
    (void)clipped_ui.label_block({0, 40, 200, 20}, "First line\nSecond line",
                                 style, {.max_lines = 1, .line_height = 20.0f});
    clipped_ui.end();
    const auto &clipped_nodes = clipped_ui.accessibility();
    const auto *clipped_label =
        node_by_name(clipped_nodes, "Hello world", AccessibleRole::label);
    std::size_t visible_rects = 0;
    if (clipped_label != nullptr) {
        for (const Rect &r : clipped_label->text_rects) {
            if (r.w > 0.0f || r.h > 0.0f) {
                ++visible_rects;
            }
        }
    }
    check(clipped_label != nullptr && clipped_label->text_rects.size() == 11 &&
              visible_rects > 0 && visible_rects < 11,
          "truncated label geometry clears hidden code points");
    const auto *clipped_block = node_by_name(
        clipped_nodes, "First line\nSecond line", AccessibleRole::label);
    visible_rects = 0;
    if (clipped_block != nullptr) {
        for (const Rect &r : clipped_block->text_rects) {
            if (r.w > 0.0f || r.h > 0.0f) {
                ++visible_rects;
            }
        }
    }
    check(clipped_block != nullptr && clipped_block->text_rects.size() == 22 &&
              visible_rects == 10,
          "label_block geometry only includes visible lines");

    const auto *tab_list = node_by_id(nodes, tabs_id, AccessibleRole::page_tab_list);
    const auto *tab_two = node_by_name(nodes, "Two", AccessibleRole::page_tab);
    const auto *tab_one = node_by_name(nodes, "One", AccessibleRole::page_tab);
    check(tab_list != nullptr && tab_two != nullptr && tab_one != nullptr &&
              tab_two->selected && !tab_one->selected && tab_two->parent == tabs_id,
          "tabs expose list and selected tab semantics");
    const auto *segment_group =
        node_by_id(nodes, segment_id, AccessibleRole::grouping);
    const auto *segment_left =
        node_by_name(nodes, "Left", AccessibleRole::radio_button);
    const auto *segment_right =
        node_by_name(nodes, "Right", AccessibleRole::radio_button);
    check(segment_group != nullptr && segment_left != nullptr &&
              segment_right != nullptr && segment_left->selected &&
              !segment_right->selected && segment_left->parent == segment_id,
          "segmented exposes a grouping with radio buttons");
    check(std::string_view{accessible_role_name(AccessibleRole::button)} ==
              "push button" &&
              std::string_view{accessible_role_name(AccessibleRole::switch_control)} ==
                  "toggle button" &&
              std::string_view{accessible_role_name(AccessibleRole::text_field)} ==
                  "entry" &&
              std::string_view{accessible_role_name(AccessibleRole::text_area)} ==
                  "text" &&
              std::string_view{accessible_role_name(AccessibleRole::scroll_pane)} ==
                  "scroll pane",
          "role names map to AT-SPI-style role names");

    Ui scroll_ui;
    FrameInput scroll_input;
    scroll_ui.set_accessibility_enabled(true);
    Id scroll_id = 0;
    Id scroll_button = 0;
    Id outside_button = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    scroll_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, scroll_input);
    scroll_id = scroll_ui.id("a11y-scroll");
    const float scroll_offset =
        scroll_ui.begin_scroll(scroll_id, Rect{0, 0, 240, 80}, 200.0f);
    scroll_button = scroll_ui.id("a11y-scroll-button");
    (void)scroll_ui.button(scroll_button, Rect{0, -scroll_offset, 120, 36}, "Inside");
    scroll_ui.end_scroll();
    outside_button = scroll_ui.id("a11y-outside-scroll");
    (void)scroll_ui.button(outside_button, Rect{0, 100, 120, 36}, "Outside");
    scroll_ui.end();
    const auto &scroll_nodes = scroll_ui.accessibility();
    const auto *scroll_pane =
        node_by_id(scroll_nodes, scroll_id, AccessibleRole::scroll_pane);
    const auto *scroll_inside =
        node_by_id(scroll_nodes, scroll_button, AccessibleRole::button);
    const auto *scroll_outside =
        node_by_id(scroll_nodes, outside_button, AccessibleRole::button);
    check(scroll_pane != nullptr && scroll_inside != nullptr &&
              scroll_inside->parent == scroll_id && scroll_outside != nullptr &&
              scroll_outside->parent == 0,
          "scroll content inherits the scroll pane parent");

    Ui menu_ui;
    FrameInput menu_input;
    menu_ui.set_accessibility_enabled(true);
    std::vector<MenuItem> menu_items;
    menu_items.push_back(MenuItem{.label = "Open", .action = [] {}});
    menu_items.push_back(MenuItem{.label = "Locked", .action = [] {}, .disabled = true});
    menu_items.push_back(MenuItem{.label = "Section"});
    painter.begin(1.0f, 0.0f, 0.0f);
    menu_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, menu_input);
    menu_ui.open_menu(100.0f, 100.0f, std::move(menu_items));
    menu_ui.end();
    const auto &menu_nodes = menu_ui.accessibility();
    const auto *menu_list = node_by_role(menu_nodes, AccessibleRole::menu);
    const auto *menu_open = node_by_name(menu_nodes, "Open", AccessibleRole::menu_item);
    const auto *menu_locked = node_by_name(menu_nodes, "Locked", AccessibleRole::menu_item);
    check(menu_list != nullptr && menu_open != nullptr && menu_locked != nullptr &&
              menu_open->parent == menu_list->id && menu_locked->disabled &&
              menu_locked->parent == menu_list->id,
          "menu items expose names and disabled state");
    const auto *menu_section = node_by_name(menu_nodes, "Section", AccessibleRole::label);
    check(menu_section != nullptr && menu_section->parent == menu_list->id,
          "label-only menu item remains a label");

    Ui nested_menu_ui;
    FrameInput nested_menu_input;
    nested_menu_ui.set_accessibility_enabled(true);
    std::vector<MenuItem> nested_more;
    nested_more.push_back(MenuItem{.label = "Leaf", .action = [] {}});
    std::vector<MenuItem> nested_items;
    nested_items.push_back(MenuItem{.label = "More", .children = std::move(nested_more)});
    painter.begin(1.0f, 0.0f, 0.0f);
    nested_menu_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, nested_menu_input);
    nested_menu_ui.open_menu(100.0f, 100.0f, std::move(nested_items));
    nested_menu_ui.end();
    nested_menu_input = FrameInput{};
    nested_menu_input.keys.push_back(
        libliui::wl::KeyEvent{.keysym = XKB_KEY_Right, .pressed = true});
    painter.begin(1.0f, 0.0f, 0.0f);
    nested_menu_ui.begin(painter, theme, 400.0f, 300.0f, 0.1, nested_menu_input);
    nested_menu_ui.end();
    check(nested_menu_ui.menu_open(), "Right opens the nested menu for inspection");
    const auto &nested_nodes = nested_menu_ui.accessibility();
    const auto *nested_root = node_by_role(nested_nodes, AccessibleRole::menu);
    const auto *nested_more_item =
        node_by_name(nested_nodes, "More", AccessibleRole::menu_item);
    const auto *nested_submenu =
        node_by_name(nested_nodes, "More", AccessibleRole::menu);
    const auto *nested_leaf =
        node_by_name(nested_nodes, "Leaf", AccessibleRole::menu_item);
    check(nested_root != nullptr && nested_more_item != nullptr &&
              nested_submenu != nullptr && nested_leaf != nullptr &&
              nested_more_item->parent == nested_root->id &&
              nested_submenu->parent == nested_more_item->id &&
              nested_leaf->parent == nested_submenu->id,
          "nested menus expose parent menu, submenu node, and child item");

    Ui dialog_ui;
    FrameInput dialog_input;
    dialog_ui.set_accessibility_enabled(true);
    Id dialog_button = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    dialog_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, dialog_input);
    dialog_ui.open_modal(
        320.0f, 180.0f,
        [&dialog_button](Ui &u, Rect r) {
            dialog_button = u.id("dialog-ok");
            (void)u.button(dialog_button, {r.x, r.y, 120, 36}, "OK");
        },
        false, "Dialog title");
    dialog_ui.end();
    const auto &dialog_nodes = dialog_ui.accessibility();
    const auto *dialog = node_by_name(dialog_nodes, "Dialog title", AccessibleRole::dialog);
    const auto *dialog_ok = node_by_id(dialog_nodes, dialog_button, AccessibleRole::button);
    check(dialog != nullptr && dialog_ok != nullptr && dialog_ok->parent == dialog->id,
          "dialog exposes a name and parent for body controls");

    Ui confirm_ui;
    FrameInput confirm_input;
    confirm_ui.set_accessibility_enabled(true);
    painter.begin(1.0f, 0.0f, 0.0f);
    confirm_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, confirm_input);
    confirm_ui.confirm("Confirm title", "Detail", "OK", "", [] {});
    confirm_ui.end();
    check(node_by_name(confirm_ui.accessibility(), "Confirm title",
                       AccessibleRole::dialog) != nullptr,
          "confirm exposes its title as dialog name");
    const auto *confirm_detail =
        node_by_name(confirm_ui.accessibility(), "Detail", AccessibleRole::label);
    check(confirm_detail != nullptr &&
              confirm_detail->text_rects.size() == 6,
          "label_block exposes one geometry box per text code point");

    Ui requested_ui;
    FrameInput requested_input;
    requested_ui.set_accessibility_enabled(true);
    float requested_amount = 0.0f;
    Id request_slider = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    requested_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, requested_input);
    request_slider = requested_ui.id("a11y-request-slider");
    (void)requested_ui.slider(request_slider, Rect{0, 0, 180, 24}, requested_amount);
    requested_ui.end();
    requested_ui.request_value(request_slider, 0.25);
    painter.begin(1.0f, 0.0f, 0.0f);
    requested_ui.begin(painter, theme, 400.0f, 300.0f, 1.0 / 60.0, requested_input);
    const bool request_changed =
        requested_ui.slider(request_slider, Rect{0, 0, 180, 24}, requested_amount);
    requested_ui.end();
    check(request_changed && std::abs(requested_amount - 0.25f) < 0.001f,
          "requested slider value applies on the next frame");
    const auto *requested_node =
        node_by_id(requested_ui.accessibility(), request_slider, AccessibleRole::slider);
    check(requested_node != nullptr && requested_node->has_numeric &&
              std::abs(requested_node->numeric_value - 25.0) < 0.001,
          "requested slider value updates accessible numeric semantics");

    Ui selection_ui;
    FrameInput selection_input;
    selection_ui.set_accessibility_enabled(true);
    std::string selection_text = "Ada";
    Id selection_box = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    selection_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, selection_input);
    selection_box = selection_ui.id("a11y-selection-box");
    (void)selection_ui.text_box(selection_box, Rect{0, 0, 200, 40}, selection_text,
                                "Name");
    selection_ui.end();
    selection_ui.request_text_selection(selection_box, 3, 1);
    painter.begin(1.0f, 0.0f, 0.0f);
    selection_ui.begin(painter, theme, 400.0f, 300.0f, 1.0 / 60.0, selection_input);
    (void)selection_ui.text_box(selection_box, Rect{0, 0, 200, 40}, selection_text,
                                "Name");
    selection_ui.end();
    const auto *selection_node = node_by_id(
        selection_ui.accessibility(), selection_box, AccessibleRole::text_field);
    check(selection_node != nullptr && selection_node->has_text &&
              selection_node->text_caret == 3 &&
              selection_node->text_anchor == 1 &&
              selection_node->text_rects.size() == 3,
          "requested text selection applies to the text box on the next frame");

    Ui text_scroll_ui;
    FrameInput text_scroll_input;
    text_scroll_ui.set_accessibility_enabled(true);
    std::string scroll_text = "abcdefghij";
    Id scroll_box = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    text_scroll_ui.begin(painter, theme, 400.0f, 300.0f, 0.0,
                         text_scroll_input);
    scroll_box = text_scroll_ui.id("a11y-scroll-box");
    (void)text_scroll_ui.text_box(scroll_box, Rect{0, 0, 120, 40},
                                  scroll_text, "Scroll");
    text_scroll_ui.end();
    const auto *before_scroll =
        node_by_id(text_scroll_ui.accessibility(), scroll_box,
                   AccessibleRole::text_field);
    const float scroll_x_before =
        before_scroll != nullptr && before_scroll->text_rects.size() == 10
            ? before_scroll->text_rects[8].x
            : 0.0f;
    text_scroll_ui.request_text_scroll(scroll_box, 8, 10, false,
                                       TextScrollType::left_edge);
    painter.begin(1.0f, 0.0f, 0.0f);
    text_scroll_ui.begin(painter, theme, 400.0f, 300.0f, 1.0 / 60.0,
                         text_scroll_input);
    (void)text_scroll_ui.text_box(scroll_box, Rect{0, 0, 120, 40},
                                  scroll_text, "Scroll");
    text_scroll_ui.end();
    const auto *after_scroll =
        node_by_id(text_scroll_ui.accessibility(), scroll_box,
                   AccessibleRole::text_field);
    check(before_scroll != nullptr && after_scroll != nullptr &&
              after_scroll->text_rects.size() == 10 &&
              after_scroll->text_rects[8].x < scroll_x_before,
          "AT-SPI text scroll request moves the text box viewport");

    Ui area_scroll_ui;
    FrameInput area_scroll_input;
    area_scroll_ui.set_accessibility_enabled(true);
    std::string area_scroll_text = "one\ntwo\nthree\nfour";
    Id area_scroll_box = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    area_scroll_ui.begin(painter, theme, 400.0f, 300.0f, 0.0,
                         area_scroll_input);
    area_scroll_box = area_scroll_ui.id("a11y-area-scroll-box");
    area_scroll_ui.text_area(area_scroll_box, Rect{0, 0, 200, 50},
                             area_scroll_text, "Scroll", false);
    area_scroll_ui.end();
    const auto *before_area_scroll = node_by_id(
        area_scroll_ui.accessibility(), area_scroll_box,
        AccessibleRole::text_area);
    const float area_scroll_y_before =
        before_area_scroll != nullptr &&
                before_area_scroll->text_rects.size() == 18
            ? before_area_scroll->text_rects[8].y
            : 0.0f;
    area_scroll_ui.request_text_scroll(area_scroll_box, 8, 13, false,
                                       TextScrollType::top_edge);
    painter.begin(1.0f, 0.0f, 0.0f);
    area_scroll_ui.begin(painter, theme, 400.0f, 300.0f, 1.0 / 60.0,
                         area_scroll_input);
    area_scroll_ui.text_area(area_scroll_box, Rect{0, 0, 200, 50},
                             area_scroll_text, "Scroll", false);
    area_scroll_ui.end();
    const auto *after_area_scroll = node_by_id(
        area_scroll_ui.accessibility(), area_scroll_box,
        AccessibleRole::text_area);
    check(before_area_scroll != nullptr && after_area_scroll != nullptr &&
              after_area_scroll->text_rects.size() == 18 &&
              after_area_scroll->text_rects[8].y < area_scroll_y_before,
          "AT-SPI text scroll request moves the text area viewport");

    Ui preedit_ui;
    FrameInput preedit_input;
    preedit_ui.set_accessibility_enabled(true);
    std::string preedit_text = "AB";
    Id preedit_box = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    preedit_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, preedit_input);
    preedit_box = preedit_ui.id("a11y-preedit-box");
    (void)preedit_ui.text_box(preedit_box, Rect{0, 0, 240, 40}, preedit_text,
                              "Preedit");
    preedit_ui.end();
    const auto *before_preedit = node_by_id(
        preedit_ui.accessibility(), preedit_box, AccessibleRole::text_field);
    const bool geometry_before_preedit =
        before_preedit != nullptr && before_preedit->text_rects.size() == 2 &&
        before_preedit->text_rects[0].w > 0.0f;
    const float base_x =
        geometry_before_preedit ? before_preedit->text_rects[0].x : 0.0f;
    preedit_ui.focus = preedit_box;
    FrameInput preedit_input2;
    preedit_input2.preedit = std::string("x");
    preedit_input2.preedit_cursor = 1;
    painter.begin(1.0f, 0.0f, 0.0f);
    preedit_ui.begin(painter, theme, 400.0f, 300.0f, 1.0 / 60.0,
                     preedit_input2);
    (void)preedit_ui.text_box(preedit_box, Rect{0, 0, 240, 40}, preedit_text,
                              "Preedit");
    preedit_ui.end();
    const auto *after_preedit = node_by_id(
        preedit_ui.accessibility(), preedit_box, AccessibleRole::text_field);
    check(geometry_before_preedit && after_preedit != nullptr &&
              after_preedit->value == "AB" &&
              after_preedit->text_rects.size() == 2 &&
              after_preedit->text_rects[0].x > base_x &&
              after_preedit->text_rects[1].x >
                  after_preedit->text_rects[0].x,
          "preedit geometry maps underlying code points through rendered text");

    Ui preedit_area_ui;
    FrameInput preedit_area_input;
    preedit_area_ui.set_accessibility_enabled(true);
    std::string preedit_area_text = "AB";
    Id preedit_area = 0;
    painter.begin(1.0f, 0.0f, 0.0f);
    preedit_area_ui.begin(painter, theme, 400.0f, 300.0f, 0.0,
                          preedit_area_input);
    preedit_area = preedit_area_ui.id("a11y-preedit-area");
    preedit_area_ui.text_area(preedit_area, Rect{0, 0, 240, 80},
                              preedit_area_text, "Preedit", false);
    preedit_area_ui.end();
    const auto *before_area_preedit = node_by_id(
        preedit_area_ui.accessibility(), preedit_area,
        AccessibleRole::text_area);
    const bool area_geometry_before =
        before_area_preedit != nullptr &&
        before_area_preedit->text_rects.size() == 2;
    const float area_base_x =
        area_geometry_before ? before_area_preedit->text_rects[0].x : 0.0f;
    preedit_area_ui.focus = preedit_area;
    FrameInput preedit_area_input2;
    preedit_area_input2.preedit = std::string("x");
    preedit_area_input2.preedit_cursor = 1;
    painter.begin(1.0f, 0.0f, 0.0f);
    preedit_area_ui.begin(painter, theme, 400.0f, 300.0f, 1.0 / 60.0,
                          preedit_area_input2);
    preedit_area_ui.text_area(preedit_area, Rect{0, 0, 240, 80},
                              preedit_area_text, "Preedit", false);
    preedit_area_ui.end();
    const auto *after_area_preedit = node_by_id(
        preedit_area_ui.accessibility(), preedit_area,
        AccessibleRole::text_area);
    check(area_geometry_before && after_area_preedit != nullptr &&
              after_area_preedit->value == "AB" &&
              after_area_preedit->text_rects.size() == 2 &&
              after_area_preedit->text_rects[0].x > area_base_x &&
              after_area_preedit->text_rects[1].x >
                  after_area_preedit->text_rects[0].x,
          "text area preedit geometry maps underlying code points");

    // A done batch with empty preedit clears composition. This is the state
    // an IME sends when it switches back to English.
    FrameInput clear_area_input;
    clear_area_input.preedit = std::string();
    clear_area_input.preedit_cursor = -1;
    painter.begin(1.0f, 0.0f, 0.0f);
    preedit_area_ui.begin(painter, theme, 400.0f, 300.0f, 2.0 / 60.0,
                          clear_area_input);
    preedit_area_ui.text_area(preedit_area, Rect{0, 0, 240, 80},
                              preedit_area_text, "Preedit", false);
    preedit_area_ui.end();
    const auto *cleared_area = node_by_id(
        preedit_area_ui.accessibility(), preedit_area,
        AccessibleRole::text_area);
    check(cleared_area != nullptr && cleared_area->value == "AB" &&
              cleared_area->text_rects.size() == 2 &&
              std::abs(cleared_area->text_rects[0].x - area_base_x) <
                  0.01f,
          "empty preedit clears text area composition");

    {
        Ui segmented_ui;
        FrameInput segmented_input;
        segmented_ui.set_accessibility_enabled(true);
        std::array<std::string_view, 2> labels{"Left", "Right"};
        int selected = 0;
        Id id = 0;
        painter.begin(1.0f, 0.0f, 0.0f);
        segmented_ui.begin(painter, theme, 400.0f, 300.0f, 0.0,
                           segmented_input);
        id = segmented_ui.id("a11y-segment-activation");
        segmented_ui.segmented(id, Rect{0, 0, 200, 32}, labels, selected);
        segmented_ui.end();
        segmented_ui.request_activate(sub_id(id, 0x101));
        FrameInput activated_input;
        painter.begin(1.0f, 0.0f, 0.0f);
        segmented_ui.begin(painter, theme, 400.0f, 300.0f, 1.0 / 60.0,
                           activated_input);
        segmented_ui.segmented(id, Rect{0, 0, 200, 32}, labels, selected);
        segmented_ui.end();
        check(selected == 1,
              "segmented accepts accessibility activation");
    }

    if (failures != 0) {
        return 1;
    }
    std::printf("UI accessibility test passed\n");
    return 0;
}
