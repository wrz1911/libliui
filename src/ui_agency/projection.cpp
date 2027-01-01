#include "libliui/ui_agency/projection.h"
#include "../core/detail/agency/action_schema.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

    constexpr std::uint32_t kKnownA11yFlags =
        LIBLIUI_UI_A11Y_FLAG_FOCUSED |
        LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE |
        LIBLIUI_UI_A11Y_FLAG_DISABLED |
        LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
        LIBLIUI_UI_A11Y_FLAG_CHECKED |
        LIBLIUI_UI_A11Y_FLAG_SELECTED |
        LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC |
        LIBLIUI_UI_A11Y_FLAG_HAS_TEXT |
        LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE |
        LIBLIUI_UI_A11Y_FLAG_ACTIVE |
        LIBLIUI_UI_A11Y_FLAG_HOST_ONLY;

    bool valid_text(const char *text, std::uint32_t length) noexcept {
        return length == 0 || text != nullptr;
    }

    bool valid_rect(const libliui_rect &rect) noexcept {
        return std::isfinite(rect.x) && std::isfinite(rect.y) &&
               std::isfinite(rect.width) && std::isfinite(rect.height);
    }

    bool valid_node(const libliui_ui_a11y_node &node) noexcept {
        if (node.struct_size < sizeof(node) ||
            node.role > LIBLIUI_UI_A11Y_ROLE_TERMINAL ||
            (node.flags & ~kKnownA11yFlags) != 0u ||
            !valid_text(node.name, node.name_length) ||
            !valid_text(node.value, node.value_length) ||
            !valid_text(node.description, node.description_length) ||
            !valid_text(node.help_text, node.help_text_length) ||
            !valid_rect(node.rect) ||
            !std::isfinite(node.numeric_value) ||
            !std::isfinite(node.numeric_min) ||
            !std::isfinite(node.numeric_max) ||
            !std::isfinite(node.numeric_increment) ||
            (node.text_rect_count != 0 && node.text_rects == nullptr)) {
            return false;
        }
        if (node.text_rects != nullptr) {
            for (std::uint32_t i = 0; i < node.text_rect_count; ++i) {
                if (!valid_rect(node.text_rects[i])) {
                    return false;
                }
            }
        }
        if ((node.flags & LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC) != 0u &&
            (node.numeric_min > node.numeric_max ||
             node.numeric_increment < 0.0)) {
            return false;
        }
        return true;
    }

    const char *role_name(std::uint32_t role) {
        switch (role) {
            case LIBLIUI_UI_A11Y_ROLE_GENERIC:
                return "generic";
            case LIBLIUI_UI_A11Y_ROLE_WINDOW:
                return "window";
            case LIBLIUI_UI_A11Y_ROLE_LABEL:
                return "label";
            case LIBLIUI_UI_A11Y_ROLE_BUTTON:
                return "button";
            case LIBLIUI_UI_A11Y_ROLE_LINK:
                return "link";
            case LIBLIUI_UI_A11Y_ROLE_TOGGLE_BUTTON:
                return "toggle_button";
            case LIBLIUI_UI_A11Y_ROLE_CHECK_BOX:
                return "check_box";
            case LIBLIUI_UI_A11Y_ROLE_SWITCH:
                return "switch";
            case LIBLIUI_UI_A11Y_ROLE_SLIDER:
                return "slider";
            case LIBLIUI_UI_A11Y_ROLE_TEXT_FIELD:
                return "text_field";
            case LIBLIUI_UI_A11Y_ROLE_TEXT_AREA:
                return "text_area";
            case LIBLIUI_UI_A11Y_ROLE_PASSWORD_TEXT:
                return "password_text";
            case LIBLIUI_UI_A11Y_ROLE_PAGE_TAB_LIST:
                return "tab_list";
            case LIBLIUI_UI_A11Y_ROLE_PAGE_TAB:
                return "tab";
            case LIBLIUI_UI_A11Y_ROLE_RADIO_BUTTON:
                return "radio_button";
            case LIBLIUI_UI_A11Y_ROLE_GROUPING:
                return "grouping";
            case LIBLIUI_UI_A11Y_ROLE_SCROLL_PANE:
                return "scroll_pane";
            case LIBLIUI_UI_A11Y_ROLE_MENU:
                return "menu";
            case LIBLIUI_UI_A11Y_ROLE_MENU_ITEM:
                return "menu_item";
            case LIBLIUI_UI_A11Y_ROLE_DIALOG:
                return "dialog";
            case LIBLIUI_UI_A11Y_ROLE_TERMINAL:
                return "terminal";
        }
        return "generic";
    }

    std::uint64_t fnv1a(std::string_view text) noexcept {
        std::uint64_t hash = 1469598103934665603ull;
        for (const unsigned char byte : text) {
            hash ^= byte;
            hash *= 1099511628211ull;
        }
        return hash;
    }

    std::string hex64(std::uint64_t value) {
        std::array<char, 17> buffer{};
        std::snprintf(buffer.data(), buffer.size(), "%016llx",
                      static_cast<unsigned long long>(value));
        return std::string(buffer.data());
    }

    std::string borrowed(const char *text, std::uint32_t length) {
        return text == nullptr || length == 0
                   ? std::string{}
                   : std::string(text, static_cast<std::size_t>(length));
    }

    struct MappedNode {
        std::string key;
        std::string parent;
        std::string role;
        std::string name;
        std::string value;
        std::string description;
        std::string help_text;
        std::array<double, 4> bounds{};
        std::uint32_t flags = 0;
        std::uint64_t caret = 0;
        std::uint64_t anchor = 0;
        double numeric_value = 0.0;
        double numeric_min = 0.0;
        double numeric_max = 1.0;
        double numeric_increment = 0.01;
        std::vector<std::string> actions;
    };

    std::uint32_t public_flags(std::uint32_t flags) noexcept {
        std::uint32_t out = 0;
        if ((flags & LIBLIUI_UI_A11Y_FLAG_FOCUSED) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_FOCUSED;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_DISABLED) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_DISABLED;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_FOCUSABLE) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_FOCUSABLE;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_CHECKED) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_CHECKED;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_SELECTED) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_SELECTED;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_HAS_TEXT) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_HAS_TEXT;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_EDITABLE;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_ACTIVE) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_ACTIVE;
        }
        if ((flags & LIBLIUI_UI_A11Y_FLAG_HOST_ONLY) != 0u) {
            out |= LIBLIUI_AGENCY_NODE_HOST_ONLY;
        }
        return out;
    }

    struct ActionBinding {
        std::uint64_t ui_id = 0;
        std::vector<std::string> actions;
    };

    std::vector<std::string> actions_for(std::uint64_t id,
                                         std::uint32_t role,
                                         bool focusable, bool focus_actions,
                                         bool text_selection_scroll,
                                         libliui_ui_agency_focus_filter_fn focus_filter,
                                         void *focus_filter_userdata) {
        if (id == 0) {
            return {};
        }
        std::vector<std::string> actions;
        bool wants_focus = focus_actions && focusable &&
                           role != LIBLIUI_UI_A11Y_ROLE_WINDOW;
        if (wants_focus && focus_filter != nullptr) {
            try {
                wants_focus = focus_filter(focus_filter_userdata, id, role);
            } catch (...) {
                wants_focus = false;
            }
        }
        if (wants_focus) {
            actions.push_back("focus");
        }
        switch (role) {
            case LIBLIUI_UI_A11Y_ROLE_BUTTON:
            case LIBLIUI_UI_A11Y_ROLE_LINK:
            case LIBLIUI_UI_A11Y_ROLE_RADIO_BUTTON:
            case LIBLIUI_UI_A11Y_ROLE_PAGE_TAB:
            case LIBLIUI_UI_A11Y_ROLE_MENU_ITEM:
                actions.push_back("click");
                break;
            case LIBLIUI_UI_A11Y_ROLE_TOGGLE_BUTTON:
            case LIBLIUI_UI_A11Y_ROLE_CHECK_BOX:
            case LIBLIUI_UI_A11Y_ROLE_SWITCH:
                actions.push_back("toggle");
                break;
            case LIBLIUI_UI_A11Y_ROLE_SLIDER:
                actions.push_back("set_value");
                break;
            case LIBLIUI_UI_A11Y_ROLE_TEXT_FIELD:
            case LIBLIUI_UI_A11Y_ROLE_TEXT_AREA:
            case LIBLIUI_UI_A11Y_ROLE_PASSWORD_TEXT:
                if (text_selection_scroll) {
                    actions.push_back("set_text_selection");
                    actions.push_back("scroll");
                }
                actions.push_back("set_text");
                break;
            default:
                break;
        }
        return actions;
    }

} // namespace

struct libliui_ui_agency {
    libliui_agency_world *world = nullptr;
    std::string prefix;
    std::set<std::string> mirrored;
    std::unordered_map<std::string, ActionBinding> actions;
    bool focus_actions = false;
    bool text_selection_scroll = true;
    libliui_ui_agency_focus_filter_fn focus_filter = nullptr;
    void *focus_filter_userdata = nullptr;
};

extern "C" libliui_result
libliui_ui_agency_create(libliui_agency_world *world,
                         const libliui_ui_agency_desc *desc,
                         libliui_ui_agency **out_projection) {
    if (out_projection == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_projection = nullptr;
    if (world == nullptr ||
        (desc != nullptr &&
         desc->struct_size <
             offsetof(libliui_ui_agency_desc, flags))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::string prefix = "ui";
    std::uint32_t flags = 0;
    if (desc != nullptr && desc->id_prefix != nullptr) {
        prefix = desc->id_prefix;
        if (prefix.empty()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    if (desc != nullptr &&
        desc->struct_size >=
            offsetof(libliui_ui_agency_desc, flags) +
                sizeof(desc->flags)) {
        flags = desc->flags;
    }
    if ((flags & ~(LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS |
                   LIBLIUI_UI_AGENCY_DESC_NO_TEXT_SELECTION_SCROLL)) != 0u) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        auto projection = std::make_unique<libliui_ui_agency>();
        projection->world = world;
        projection->prefix = std::move(prefix);
        projection->focus_actions =
            (flags & LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS) != 0u;
        projection->text_selection_scroll =
            (flags & LIBLIUI_UI_AGENCY_DESC_NO_TEXT_SELECTION_SCROLL) == 0u;
        if (desc != nullptr &&
            desc->struct_size >=
                offsetof(libliui_ui_agency_desc, focus_filter) +
                    sizeof(desc->focus_filter)) {
            projection->focus_filter = desc->focus_filter;
            projection->focus_filter_userdata = desc->focus_filter_userdata;
        }
        *out_projection = projection.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_ui_agency_destroy(libliui_ui_agency *projection) {
    delete projection;
}

extern "C" libliui_result
libliui_ui_agency_sync(libliui_ui_agency *projection,
                       const libliui_ui_a11y_node *nodes,
                       std::uint32_t node_count) {
    if (projection == nullptr || projection->world == nullptr ||
        (node_count != 0 && nodes == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        for (std::uint32_t i = 0; i < node_count; ++i) {
            if (!valid_node(nodes[i])) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }

        std::vector<MappedNode> mapped;
        mapped.reserve(node_count);
        std::set<std::string> next;
        std::unordered_set<std::uint64_t> explicit_ids;
        std::unordered_map<std::string, std::uint32_t> anonymous_occurrence;
        std::unordered_map<std::string, ActionBinding> next_actions;

        for (std::uint32_t i = 0; i < node_count; ++i) {
            const libliui_ui_a11y_node &node = nodes[i];
            if (node.id != 0 && !explicit_ids.insert(node.id).second) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }

            MappedNode out;
            if (node.id != 0) {
                out.key = projection->prefix + ":p:" + std::to_string(node.id);
            } else {
                std::string base = projection->prefix + ":a:" +
                                   std::to_string(node.parent) + ":" +
                                   std::to_string(node.role) + ":" +
                                   hex64(fnv1a(borrowed(node.name, node.name_length)));
                const std::uint32_t occurrence = ++anonymous_occurrence[base];
                out.key = base + ":" + std::to_string(occurrence);
            }
            out.parent =
                node.parent == 0
                    ? std::string{}
                    : projection->prefix + ":p:" + std::to_string(node.parent);
            out.role = role_name(node.role);
            out.name = borrowed(node.name, node.name_length);
            out.value = borrowed(node.value, node.value_length);
            out.description =
                borrowed(node.description, node.description_length);
            out.help_text = borrowed(node.help_text, node.help_text_length);
            out.bounds = {node.rect.x, node.rect.y, node.rect.width,
                          node.rect.height};
            out.flags = public_flags(node.flags);
            out.caret = node.text_caret;
            out.anchor = node.text_anchor;
            out.numeric_value = node.numeric_value;
            out.numeric_min = node.numeric_min;
            out.numeric_max = node.numeric_max;
            out.numeric_increment = node.numeric_increment;
            out.actions = actions_for(
                node.id, node.role,
                (node.flags & LIBLIUI_UI_A11Y_FLAG_FOCUSABLE) != 0u,
                projection->focus_actions, projection->text_selection_scroll,
                projection->focus_filter, projection->focus_filter_userdata);
            if (!out.actions.empty()) {
                next_actions[out.key] =
                    ActionBinding{node.id, out.actions};
            }
            next.insert(out.key);
            mapped.push_back(std::move(out));
        }

        for (const MappedNode &node : mapped) {
            libliui_agency_node_desc desc{};
            desc.struct_size = sizeof(desc);
            desc.id = node.key.c_str();
            desc.parent = node.parent.empty() ? nullptr : node.parent.c_str();
            desc.role = node.role.c_str();
            desc.name = node.name.empty() ? nullptr : node.name.c_str();
            desc.description =
                node.description.empty() ? nullptr : node.description.c_str();
            desc.value = node.value.empty() ? nullptr : node.value.c_str();
            desc.bounds[0] = node.bounds[0];
            desc.bounds[1] = node.bounds[1];
            desc.bounds[2] = node.bounds[2];
            desc.bounds[3] = node.bounds[3];
            desc.flags = node.flags;
            desc.caret = node.caret;
            desc.anchor = node.anchor;
            desc.help_text =
                node.help_text.empty() ? nullptr : node.help_text.c_str();
            desc.numeric_value = node.numeric_value;
            desc.numeric_min = node.numeric_min;
            desc.numeric_max = node.numeric_max;
            desc.numeric_increment = node.numeric_increment;
            std::vector<const char *> action_ptrs;
            action_ptrs.reserve(node.actions.size());
            for (const std::string &action : node.actions) {
                action_ptrs.push_back(action.c_str());
            }
            if (!action_ptrs.empty()) {
                desc.actions = action_ptrs.data();
                desc.action_count =
                    static_cast<std::uint32_t>(action_ptrs.size());
            }
            libliui::agency::detail::ActionDetailsPack action_details_pack;
            if (!node.actions.empty()) {
                action_details_pack.build_from_vector(node.actions);
                if (!action_details_pack.descs.empty()) {
                    desc.action_details = action_details_pack.descs.data();
                    desc.action_detail_count = static_cast<std::uint32_t>(
                        action_details_pack.descs.size());
                }
            }
            const libliui_result result =
                libliui_agency_world_set_node(projection->world, &desc);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }

        for (const std::string &old_key : projection->mirrored) {
            if (!next.contains(old_key)) {
                (void)libliui_agency_world_remove_node(projection->world,
                                                       old_key.c_str());
            }
        }
        projection->mirrored = std::move(next);
        projection->actions = std::move(next_actions);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_agency_dispatch_action(libliui_ui_agency *projection,
                                  const char *node_id, const char *action,
                                  libliui_ui_agency_action_fn callback,
                                  void *userdata) {
    if (projection == nullptr || node_id == nullptr || node_id[0] == '\0' ||
        action == nullptr || action[0] == '\0' || callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto found = projection->actions.find(node_id);
    if (found == projection->actions.end() ||
        std::find(found->second.actions.begin(), found->second.actions.end(),
                  action) == found->second.actions.end()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    try {
        return callback(userdata, found->second.ui_id, action);
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_agency_dispatch_action_args(
    libliui_ui_agency *projection, const char *node_id, const char *action,
    const char *args_json, libliui_ui_agency_action_args_fn callback,
    void *userdata) {
    if (projection == nullptr || node_id == nullptr || node_id[0] == '\0' ||
        action == nullptr || action[0] == '\0' || callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto found = projection->actions.find(node_id);
    if (found == projection->actions.end() ||
        std::find(found->second.actions.begin(), found->second.actions.end(),
                  action) == found->second.actions.end()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    try {
        return callback(userdata, found->second.ui_id, action,
                        args_json != nullptr ? args_json : "{}");
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
