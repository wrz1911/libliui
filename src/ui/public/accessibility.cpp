#include "libliui/ui/accessibility.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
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
        node.role > LIBLIUI_UI_A11Y_ROLE_DIALOG ||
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

extern "C" libliui_result
libliui_ui_a11y_create(const libliui_ui_a11y_desc *desc,
                       libliui_ui_a11y **out_bridge) {
    if (desc == nullptr || out_bridge == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        !valid_text(desc->application_name,
                    desc->application_name_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_bridge = nullptr;
    try {
        auto bridge = std::make_unique<libliui_ui_a11y>();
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
