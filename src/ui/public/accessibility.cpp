#include "libliui/ui/accessibility.h"
#include "libliui/ui/behavior.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "a11y/atspi_bridge.hpp"
#include "ui/accessibility.hpp"

namespace libliui::ui {

const char *accessible_role_name(AccessibleRole role) {
    switch (role) {
    case AccessibleRole::generic:
        return "generic";
    case AccessibleRole::window:
        return "window";
    case AccessibleRole::label:
        return "label";
    case AccessibleRole::button:
        return "push button";
    case AccessibleRole::link:
        return "link";
    case AccessibleRole::toggle_button:
        return "toggle button";
    case AccessibleRole::check_box:
        return "check box";
    case AccessibleRole::switch_control:
        return "toggle button";
    case AccessibleRole::slider:
        return "slider";
    case AccessibleRole::text_field:
        return "entry";
    case AccessibleRole::text_area:
        return "text";
    case AccessibleRole::password_text:
        return "password text";
    case AccessibleRole::page_tab_list:
        return "page tab list";
    case AccessibleRole::page_tab:
        return "page tab";
    case AccessibleRole::radio_button:
        return "radio button";
    case AccessibleRole::grouping:
        return "grouping";
    case AccessibleRole::scroll_pane:
        return "scroll pane";
    case AccessibleRole::menu:
        return "menu";
    case AccessibleRole::menu_item:
        return "menu item";
    case AccessibleRole::dialog:
        return "dialog";
    case AccessibleRole::terminal:
        return "terminal";
    }
    return "generic";
}

} // namespace libliui::ui

struct libliui_ui_a11y {
    libliui::ui::a11y::AtspiBridge bridge;
    std::string application_name;
};

namespace {

constexpr std::uint32_t known_flags =
    LIBLIUI_UI_A11Y_FLAG_FOCUSED | LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE |
    LIBLIUI_UI_A11Y_FLAG_DISABLED | LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
    LIBLIUI_UI_A11Y_FLAG_CHECKED | LIBLIUI_UI_A11Y_FLAG_SELECTED |
    LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC | LIBLIUI_UI_A11Y_FLAG_HAS_TEXT |
    LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE | LIBLIUI_UI_A11Y_FLAG_ACTIVE |
    LIBLIUI_UI_A11Y_FLAG_HOST_ONLY;

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return length == 0 || text != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height);
}

bool valid_node(const libliui_ui_a11y_node &node) noexcept {
    if (node.struct_size < sizeof(node) ||
        node.role > LIBLIUI_UI_A11Y_ROLE_TERMINAL ||
        (node.flags & ~known_flags) != 0u ||
        !valid_text(node.name, node.name_length) ||
        !valid_text(node.value, node.value_length) ||
        !valid_text(node.description, node.description_length) ||
        !valid_text(node.help_text, node.help_text_length) ||
        !valid_rect(node.rect) ||
        !std::isfinite(node.numeric_value) ||
        !std::isfinite(node.numeric_min) ||
        !std::isfinite(node.numeric_max) ||
        !std::isfinite(node.numeric_increment) ||
        (node.text_rect_count != 0 && node.text_rects == nullptr) ||
        (node.action_count != 0 && node.actions == nullptr)) {
        return false;
    }
    if (node.text_rects != nullptr) {
        for (std::uint32_t i = 0; i < node.text_rect_count; ++i) {
            if (!valid_rect(node.text_rects[i])) {
                return false;
            }
        }
    }
    if (node.actions != nullptr) {
        for (std::uint32_t i = 0; i < node.action_count; ++i) {
            if (node.actions[i] == nullptr || node.actions[i][0] == '\0') {
                return false;
            }
        }
    }
    return true;
}

} // namespace

namespace {

bool control_text_valid(const char *text, std::uint32_t length) {
    return length == 0 || text != nullptr;
}

bool control_rect_valid(libliui_rect rect) {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width >= 0.0f && rect.height >= 0.0f;
}

std::uint32_t control_base_flags(const libliui_ui_a11y_control_desc &desc,
                                 bool focusable) {
    std::uint32_t flags = LIBLIUI_UI_A11Y_FLAG_NONE;
    if (desc.focused) flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSED;
    if (desc.focus_visible) flags |= LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE;
    if (desc.disabled) flags |= LIBLIUI_UI_A11Y_FLAG_DISABLED;
    if (focusable && !desc.disabled) flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSABLE;
    if (desc.host_only) flags |= LIBLIUI_UI_A11Y_FLAG_HOST_ONLY;
    return flags;
}

libliui_ui_a11y_node control_node(const libliui_ui_a11y_control_desc &desc,
                                  std::uint64_t id, std::uint64_t parent,
                                  std::uint32_t role, bool focusable) {
    libliui_ui_a11y_node node{};
    node.struct_size = sizeof(node);
    node.id = id;
    node.parent = parent;
    node.role = role;
    node.name = desc.name;
    node.name_length = desc.name_length;
    node.description = desc.description;
    node.description_length = desc.description_length;
    node.help_text = desc.help_text;
    node.help_text_length = desc.help_text_length;
    node.rect = desc.bounds;
    node.flags = control_base_flags(desc, focusable);
    return node;
}

libliui_rect control_item_rect(const libliui_ui_a11y_control_desc &desc,
                               std::uint32_t index) {
    if (desc.item_rects != nullptr) {
        return desc.item_rects[index];
    }
    if (desc.item_count > 1 &&
        (desc.geometry_flags &
         LIBLIUI_UI_A11Y_CONTROL_GEOMETRY_EQUAL_WIDTH) == 0) {
        return libliui_rect{};
    }
    if (desc.kind == LIBLIUI_UI_BEHAVIOR_SELECT) {
        const float height = desc.item_count == 0
                                 ? 0.0f
                                 : desc.popup_bounds.height / desc.item_count;
        return libliui_rect{desc.popup_bounds.x,
                            desc.popup_bounds.y + height * index,
                            desc.popup_bounds.width, height};
    }
    const float width = desc.item_count == 0
                            ? 0.0f
                            : desc.bounds.width / desc.item_count;
    return libliui_rect{desc.bounds.x + width * index, desc.bounds.y,
                        width, desc.bounds.height};
}

const char *const click_actions[] = {"click"};
const char *const toggle_actions[] = {"toggle"};
const char *const slider_actions[] = {"set_value", "increment", "decrement"};
const char *const select_actions[] = {"select"};

} // namespace

extern "C" libliui_result libliui_ui_a11y_make_control_nodes(
    const libliui_ui_a11y_control_desc *desc,
    libliui_ui_a11y_node *out_nodes, std::uint32_t out_capacity,
    std::uint32_t *out_count) {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        out_count == nullptr || desc->id == 0 ||
        desc->kind < LIBLIUI_UI_BEHAVIOR_BUTTON ||
        desc->kind > LIBLIUI_UI_BEHAVIOR_SEGMENTED ||
        !control_text_valid(desc->name, desc->name_length) ||
        !control_text_valid(desc->description, desc->description_length) ||
        !control_text_valid(desc->help_text, desc->help_text_length) ||
        !control_rect_valid(desc->bounds) ||
        !std::isfinite(desc->value) || !std::isfinite(desc->step) ||
        desc->step < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool emits_items = desc->kind == LIBLIUI_UI_BEHAVIOR_TABS ||
        desc->kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED ||
        (desc->kind == LIBLIUI_UI_BEHAVIOR_SELECT && desc->open);
    if (emits_items && desc->item_count > 1 &&
        desc->item_rects == nullptr &&
        (desc->geometry_flags &
         LIBLIUI_UI_A11Y_CONTROL_GEOMETRY_EQUAL_WIDTH) == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool indexed = desc->kind == LIBLIUI_UI_BEHAVIOR_SELECT ||
                         desc->kind == LIBLIUI_UI_BEHAVIOR_TABS ||
                         desc->kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED;
    if (!indexed && desc->item_count != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if ((desc->kind == LIBLIUI_UI_BEHAVIOR_TABS ||
         desc->kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED) &&
        desc->item_count == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (indexed && desc->selected >= 0 &&
        static_cast<std::uint32_t>(desc->selected) >= desc->item_count) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->item_count != 0 &&
        (desc->item_ids == nullptr || desc->item_names == nullptr ||
         desc->item_name_lengths == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->kind == LIBLIUI_UI_BEHAVIOR_SELECT && desc->open &&
        (desc->popup_id == 0 || desc->popup_id == desc->id ||
         !control_rect_valid(desc->popup_bounds))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (std::uint32_t i = 0; i < desc->item_count; ++i) {
        if (desc->item_ids[i] == 0 || desc->item_ids[i] == desc->id ||
            (desc->kind == LIBLIUI_UI_BEHAVIOR_SELECT && desc->open &&
             desc->item_ids[i] == desc->popup_id) ||
            !control_text_valid(desc->item_names[i],
                                desc->item_name_lengths[i]) ||
            (desc->item_rects != nullptr &&
             !control_rect_valid(desc->item_rects[i]))) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        for (std::uint32_t j = 0; j < i; ++j) {
            if (desc->item_ids[i] == desc->item_ids[j]) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
    }
    std::uint32_t required = 1;
    if (desc->kind == LIBLIUI_UI_BEHAVIOR_TABS ||
        desc->kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED) {
        required += desc->item_count;
    } else if (desc->kind == LIBLIUI_UI_BEHAVIOR_SELECT && desc->open) {
        required += 1 + desc->item_count;
    }
    *out_count = required;
    if (out_capacity < required) {
        return out_nodes == nullptr && out_capacity == 0
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (required != 0 && out_nodes == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::uint32_t written = 0;
    if (desc->kind == LIBLIUI_UI_BEHAVIOR_BUTTON ||
        desc->kind == LIBLIUI_UI_BEHAVIOR_TOGGLE ||
        desc->kind == LIBLIUI_UI_BEHAVIOR_SLIDER) {
        std::uint32_t role = LIBLIUI_UI_A11Y_ROLE_BUTTON;
        if (desc->kind == LIBLIUI_UI_BEHAVIOR_TOGGLE) {
            role = LIBLIUI_UI_A11Y_ROLE_TOGGLE_BUTTON;
        } else if (desc->kind == LIBLIUI_UI_BEHAVIOR_SLIDER) {
            role = LIBLIUI_UI_A11Y_ROLE_SLIDER;
        }
        auto node = control_node(*desc, desc->id, desc->parent, role, true);
        if (desc->kind == LIBLIUI_UI_BEHAVIOR_BUTTON) {
            node.actions = click_actions;
            node.action_count = 1;
        } else if (desc->kind == LIBLIUI_UI_BEHAVIOR_TOGGLE) {
            node.actions = toggle_actions;
            node.action_count = 1;
            if (desc->checked) node.flags |= LIBLIUI_UI_A11Y_FLAG_CHECKED;
        } else {
            node.actions = slider_actions;
            node.action_count = 3;
            node.flags |= LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC;
            node.numeric_value = std::clamp(desc->value, 0.0f, 1.0f);
            node.numeric_min = 0.0;
            node.numeric_max = 1.0;
            node.numeric_increment = desc->step > 0.0f ? desc->step : 0.01;
        }
        out_nodes[written++] = node;
    } else if (desc->kind == LIBLIUI_UI_BEHAVIOR_SELECT) {
        auto trigger = control_node(*desc, desc->id, desc->parent,
                                    LIBLIUI_UI_A11Y_ROLE_BUTTON, true);
        trigger.actions = toggle_actions;
        trigger.action_count = 1;
        if (desc->selected >= 0) {
            trigger.value = desc->item_names[desc->selected];
            trigger.value_length = desc->item_name_lengths[desc->selected];
        }
        out_nodes[written++] = trigger;
        if (desc->open) {
            libliui_ui_a11y_node menu{};
            menu.struct_size = sizeof(menu);
            menu.id = desc->popup_id;
            menu.parent = desc->id;
            menu.role = LIBLIUI_UI_A11Y_ROLE_MENU;
            menu.rect = desc->popup_bounds;
            if (desc->host_only) menu.flags |= LIBLIUI_UI_A11Y_FLAG_HOST_ONLY;
            out_nodes[written++] = menu;
            for (std::uint32_t i = 0; i < desc->item_count; ++i) {
                libliui_ui_a11y_node item{};
                item.struct_size = sizeof(item);
                item.id = desc->item_ids[i];
                item.parent = desc->popup_id;
                item.role = LIBLIUI_UI_A11Y_ROLE_MENU_ITEM;
                item.name = desc->item_names[i];
                item.name_length = desc->item_name_lengths[i];
                item.rect = control_item_rect(*desc, i);
                item.flags = control_base_flags(*desc, true);
                item.flags &= ~(LIBLIUI_UI_A11Y_FLAG_FOCUSED |
                                LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE);
                if (static_cast<std::int32_t>(i) == desc->selected) {
                    item.flags |= LIBLIUI_UI_A11Y_FLAG_SELECTED;
                }
                item.actions = select_actions;
                item.action_count = 1;
                out_nodes[written++] = item;
            }
        }
    } else {
        const bool tabs = desc->kind == LIBLIUI_UI_BEHAVIOR_TABS;
        auto group = control_node(
            *desc, desc->id, desc->parent,
            tabs ? LIBLIUI_UI_A11Y_ROLE_PAGE_TAB_LIST
                 : LIBLIUI_UI_A11Y_ROLE_GROUPING,
            false);
        out_nodes[written++] = group;
        for (std::uint32_t i = 0; i < desc->item_count; ++i) {
            libliui_ui_a11y_node item{};
            item.struct_size = sizeof(item);
            item.id = desc->item_ids[i];
            item.parent = desc->id;
            item.role = tabs ? LIBLIUI_UI_A11Y_ROLE_PAGE_TAB
                             : LIBLIUI_UI_A11Y_ROLE_RADIO_BUTTON;
            item.name = desc->item_names[i];
            item.name_length = desc->item_name_lengths[i];
            item.rect = control_item_rect(*desc, i);
            item.flags = control_base_flags(*desc, true);
            item.flags &= ~(LIBLIUI_UI_A11Y_FLAG_FOCUSED |
                            LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE);
            if (static_cast<std::int32_t>(i) == desc->selected) {
                item.flags |= LIBLIUI_UI_A11Y_FLAG_SELECTED;
                if (!tabs) item.flags |= LIBLIUI_UI_A11Y_FLAG_CHECKED;
                if (desc->focused) item.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSED;
            }
            item.actions = select_actions;
            item.action_count = 1;
            out_nodes[written++] = item;
        }
    }
    return written == required ? LIBLIUI_RESULT_OK : LIBLIUI_RESULT_INTERNAL;
}

extern "C" libliui_result
libliui_ui_a11y_create(const libliui_ui_a11y_desc *desc,
                       libliui_ui_a11y **out_bridge) {
    if (desc == nullptr || out_bridge == nullptr ||
        desc->struct_size <
            offsetof(libliui_ui_a11y_desc, announce_window_ms) ||
        !valid_text(desc->application_name,
                    desc->application_name_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_bridge = nullptr;
    std::uint32_t announce_window_ms = 100;
    if (desc->struct_size >=
        offsetof(libliui_ui_a11y_desc, announce_window_ms) +
            sizeof(desc->announce_window_ms)) {
        if (desc->announce_window_ms > 60000) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (desc->announce_window_ms != 0) {
            announce_window_ms = desc->announce_window_ms;
        }
    }
    try {
        auto bridge = std::make_unique<libliui_ui_a11y>();
        bridge->bridge.set_announce_window_ms(announce_window_ms);
        if (desc->application_name_length != 0) {
            bridge->application_name.assign(
                desc->application_name,
                desc->application_name_length);
        }
        *out_bridge = bridge.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_ui_a11y_destroy(libliui_ui_a11y *bridge) {
    delete bridge;
}

extern "C" libliui_result
libliui_ui_a11y_start(libliui_ui_a11y *bridge) {
    if (bridge == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return bridge->bridge.start(nullptr, bridge->application_name)
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_INVALID_STATE;
}

extern "C" void libliui_ui_a11y_stop(libliui_ui_a11y *bridge) {
    if (bridge != nullptr) {
        bridge->bridge.stop();
    }
}

extern "C" libliui_result
libliui_ui_a11y_announce(libliui_ui_a11y *bridge, std::uint64_t node_id,
                         const char *message, std::uint32_t message_length,
                         std::uint32_t priority) {
    if (bridge == nullptr || message == nullptr || message_length == 0 ||
        (priority != LIBLIUI_UI_A11Y_ANNOUNCE_POLITE &&
         priority != LIBLIUI_UI_A11Y_ANNOUNCE_ASSERTIVE)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return bridge->bridge.request_announcement(
            node_id, std::string_view(message, message_length), priority);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_a11y_update(libliui_ui_a11y *bridge,
                       const libliui_ui_a11y_node *nodes,
                       std::uint32_t node_count) {
    if (bridge == nullptr || (node_count != 0 && nodes == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (std::uint32_t i = 0; i < node_count; ++i) {
        if (!valid_node(nodes[i])) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    try {
        std::vector<libliui::ui::AccessibleNode> converted;
        converted.reserve(node_count);
        for (std::uint32_t i = 0; i < node_count; ++i) {
            const libliui_ui_a11y_node &source = nodes[i];
            libliui::ui::AccessibleNode node;
            node.id = source.id;
            node.parent = source.parent;
            node.role =
                static_cast<libliui::ui::AccessibleRole>(source.role);
            if (source.name_length != 0) {
                node.name.assign(source.name, source.name_length);
            }
            if (source.value_length != 0) {
                node.value.assign(source.value, source.value_length);
            }
            node.rect = libliui::ui::Rect{
                source.rect.x, source.rect.y, source.rect.width,
                source.rect.height};
            node.focused = (source.flags & LIBLIUI_UI_A11Y_FLAG_FOCUSED) != 0;
            node.focus_visible =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE) != 0;
            node.disabled =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_DISABLED) != 0;
            node.focusable =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_FOCUSABLE) != 0;
            node.checked =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_CHECKED) != 0;
            node.selected =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_SELECTED) != 0;
            node.has_numeric =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC) != 0;
            node.numeric_value = source.numeric_value;
            node.numeric_min = source.numeric_min;
            node.numeric_max = source.numeric_max;
            node.numeric_increment = source.numeric_increment;
            if (source.description_length != 0) {
                node.description.assign(source.description,
                                        source.description_length);
            }
            if (source.help_text_length != 0) {
                node.help_text.assign(source.help_text,
                                      source.help_text_length);
            }
            node.has_text =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_HAS_TEXT) != 0;
            node.text_editable =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE) != 0;
            node.text_caret = source.text_caret;
            node.text_anchor = source.text_anchor;
            node.text_rects.reserve(source.text_rect_count);
            for (std::uint32_t r = 0; r < source.text_rect_count; ++r) {
                const libliui_rect &rect = source.text_rects[r];
                node.text_rects.push_back(libliui::ui::Rect{
                    rect.x, rect.y, rect.width, rect.height});
            }
            node.actions.reserve(source.action_count);
            for (std::uint32_t a = 0; a < source.action_count; ++a) {
                node.actions.emplace_back(source.actions[a]);
            }
            node.active =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_ACTIVE) != 0;
            node.host_only =
                (source.flags & LIBLIUI_UI_A11Y_FLAG_HOST_ONLY) != 0;
            converted.push_back(std::move(node));
        }
        bridge->bridge.update(converted);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_ui_a11y_take_activation_requests(
    libliui_ui_a11y *bridge, libliui_ui_a11y_activation_fn callback,
    void *userdata) {
    if (bridge == nullptr || callback == nullptr) {
        return;
    }
    const std::vector<std::uint64_t> ids =
        bridge->bridge.take_activation_requests();
    for (const std::uint64_t id : ids) {
        callback(userdata, id);
    }
}

extern "C" void
libliui_ui_a11y_take_action_requests(
    libliui_ui_a11y *bridge, libliui_ui_a11y_action_fn callback,
    void *userdata) {
    if (bridge == nullptr || callback == nullptr) {
        return;
    }
    const std::vector<libliui::ui::a11y::ActionRequest> requests =
        bridge->bridge.take_action_requests();
    for (const auto &request : requests) {
        callback(userdata, request.id,
                 static_cast<std::uint32_t>(request.index),
                 request.name.c_str());
    }
}

extern "C" void
libliui_ui_a11y_take_value_requests(
    libliui_ui_a11y *bridge, libliui_ui_a11y_value_fn callback,
    void *userdata) {
    if (bridge == nullptr || callback == nullptr) {
        return;
    }
    const std::vector<libliui::ui::a11y::ValueRequest> requests =
        bridge->bridge.take_value_requests();
    for (const auto &request : requests) {
        callback(userdata, request.id, request.value);
    }
}

extern "C" void
libliui_ui_a11y_take_text_selection_requests(
    libliui_ui_a11y *bridge, libliui_ui_a11y_text_selection_fn callback,
    void *userdata) {
    if (bridge == nullptr || callback == nullptr) {
        return;
    }
    const std::vector<libliui::ui::a11y::TextSelectionRequest> requests =
        bridge->bridge.take_text_selection_requests();
    for (const auto &request : requests) {
        callback(userdata, request.id,
                 static_cast<std::uint32_t>(request.caret),
                 static_cast<std::uint32_t>(request.anchor));
    }
}

extern "C" void
libliui_ui_a11y_take_text_scroll_requests(
    libliui_ui_a11y *bridge, libliui_ui_a11y_text_scroll_fn callback,
    void *userdata) {
    if (bridge == nullptr || callback == nullptr) {
        return;
    }
    const std::vector<libliui::ui::a11y::TextScrollRequest> requests =
        bridge->bridge.take_text_scroll_requests();
    for (const auto &request : requests) {
        callback(userdata, request.id,
                 static_cast<std::uint32_t>(request.start),
                 static_cast<std::uint32_t>(request.end), request.type,
                 request.to_point ? 1u : 0u, request.x, request.y);
    }
}
