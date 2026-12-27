#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "libliui/ui/accessibility.h"
#include "ui/painter.hpp"

namespace libliui::ui {

enum class AccessibleRole : std::uint8_t {
    generic,
    window,
    label,
    button,
    link,
    toggle_button,
    check_box,
    switch_control,
    slider,
    text_field,
    text_area,
    password_text,
    page_tab_list,
    page_tab,
    radio_button,
    grouping,
    scroll_pane,
    menu,
    menu_item,
    dialog,
    terminal,
};

struct AccessibleNode {
    std::uint64_t id = 0;
    std::uint64_t parent = 0;
    AccessibleRole role = AccessibleRole::generic;
    std::string name;
    std::string value;
    Rect rect;
    bool focused = false;
    bool focus_visible = false;
    bool disabled = false;
    bool focusable = false;
    bool checked = false;
    bool selected = false;
    bool has_numeric = false;
    double numeric_value = 0.0;
    double numeric_min = 0.0;
    double numeric_max = 1.0;
    double numeric_increment = 0.01;
    std::string description;
    std::string help_text;
    bool has_text = false;
    bool text_editable = false;
    std::size_t text_caret = 0;
    std::size_t text_anchor = 0;
    // One window-coordinate box per Unicode code point of the node text.
    std::vector<Rect> text_rects;
    // Explicit action names; empty keeps the legacy role-derived action.
    std::vector<std::string> actions;
    // Window nodes only: the top-level window currently claims active focus.
    bool active = false;
    // Host-only UI is projected to AT-SPI but not to external Agent Sessions.
    bool host_only = false;
};

const char *accessible_role_name(AccessibleRole role);

// Converts the internal per-frame accessibility tree into the public snapshot
// shape used by the UI accessibility bridge and the UI->Agency adapter.
// String and text-rect pointers borrow from `nodes` and from the returned
// snapshot respectively; keep both alive while the public nodes are in use.
struct PublicAccessibility {
    std::vector<libliui_ui_a11y_node> nodes;
    std::vector<libliui_rect> text_rects;
};

PublicAccessibility export_public_accessibility(
    const std::vector<AccessibleNode> &nodes);

} // namespace libliui::ui
