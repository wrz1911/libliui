#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "libliui/ui/accessibility.hpp"
#include "libliui/xun.hpp"

namespace libliui::xun {

struct XunAccessibilityState {
    bool focused = false;
    bool focus_visible = false;
    bool disabled = false;
    bool checked = false;
    bool selected = false;
    bool open = false;
    std::int32_t selected_index = -1;
    float value = 0.0f;
};

using XunAccessibilityStates =
    std::unordered_map<std::string, XunAccessibilityState>;

struct XunAccessibilityOptions {
    std::string application_name = "xun";
    const XunAccessibilityStates *states = nullptr;
    bool host_only = false;
};

struct XunAccessibilitySnapshot {
    std::vector<libliui_ui_a11y_node> nodes;
    std::vector<std::pair<std::uint64_t, std::string>> ids;
    std::deque<std::unique_ptr<std::string>> strings;

    [[nodiscard]] std::optional<std::uint64_t>
    id_for(std::string_view node_id) const {
        for (const auto &[id, name] : ids) {
            if (name == node_id) return id;
        }
        return std::nullopt;
    }
};

namespace detail {

inline std::uint64_t xun_a11y_hash(std::string_view text) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    return hash <= 1 ? hash + 2 : hash;
}

inline const char *const xun_click_actions[] = {"click"};
inline const char *const xun_toggle_actions[] = {"toggle"};
inline const char *const xun_slider_actions[] = {
    "set_value", "increment", "decrement"};
inline const char *const xun_select_actions[] = {"select"};

class XunAccessibilityBuilder {
public:
    XunAccessibilityBuilder(const Plan &plan,
                            const XunAccessibilityOptions &options)
        : plan_(plan), options_(options) {}

    std::expected<XunAccessibilitySnapshot, ui::Error> build() {
        try {
            libliui_ui_a11y_node window{};
            window.struct_size = sizeof(window);
            window.id = 1;
            window.role = LIBLIUI_UI_A11Y_ROLE_WINDOW;
            window.rect = libliui_rect{plan_.root.box.x, plan_.root.box.y,
                                       plan_.root.box.width,
                                       plan_.root.box.height};
            window.flags = LIBLIUI_UI_A11Y_FLAG_ACTIVE;
            if (options_.host_only) {
                window.flags |= LIBLIUI_UI_A11Y_FLAG_HOST_ONLY;
            }
            set_text(window.name, window.name_length,
                     options_.application_name);
            snapshot_.nodes.push_back(window);
            used_ids_.insert(1);
            add(plan_.root, 1, plan_.root.id, nullptr, false);
            return std::move(snapshot_);
        } catch (const std::bad_alloc &) {
            return std::unexpected(
                ui::make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
    }

private:
    XunAccessibilityState state_for(const SolvedNode &node) const {
        if (options_.states == nullptr) return {};
        const auto found = options_.states->find(node.id);
        return found == options_.states->end() ? XunAccessibilityState{}
                                               : found->second;
    }

    void set_text(const char *&pointer, std::uint32_t &length,
                  std::string_view text) {
        if (text.empty()) {
            pointer = nullptr;
            length = 0;
            return;
        }
        auto owned = std::make_unique<std::string>(text);
        pointer = owned->data();
        length = static_cast<std::uint32_t>(owned->size());
        snapshot_.strings.push_back(std::move(owned));
    }

    std::uint64_t register_node(const SolvedNode &node,
                                std::string_view path) {
        if (seen_nodes_.contains(node.id)) {
            throw std::invalid_argument("duplicate Xun node id");
        }
        const std::uint64_t id = xun_a11y_hash(path);
        if (!used_ids_.insert(id).second) {
            throw std::invalid_argument("Xun accessibility id collision");
        }
        seen_nodes_.insert(node.id);
        snapshot_.ids.push_back({id, node.id});
        return id;
    }

    static std::uint32_t role_for(const SolvedNode &node,
                                  const InteractionBinding *parent) {
        if (parent != nullptr) {
            if (parent->kind == ui::BehaviorKind::tabs) {
                return LIBLIUI_UI_A11Y_ROLE_PAGE_TAB;
            }
            if (parent->kind == ui::BehaviorKind::segmented) {
                return LIBLIUI_UI_A11Y_ROLE_RADIO_BUTTON;
            }
            if (parent->kind == ui::BehaviorKind::select) {
                return LIBLIUI_UI_A11Y_ROLE_MENU_ITEM;
            }
        }
        if (node.interaction) {
            switch (node.interaction->kind) {
                case ui::BehaviorKind::button:
                    return LIBLIUI_UI_A11Y_ROLE_BUTTON;
                case ui::BehaviorKind::toggle:
                    return LIBLIUI_UI_A11Y_ROLE_TOGGLE_BUTTON;
                case ui::BehaviorKind::slider:
                    return LIBLIUI_UI_A11Y_ROLE_SLIDER;
                case ui::BehaviorKind::select:
                    return LIBLIUI_UI_A11Y_ROLE_BUTTON;
                case ui::BehaviorKind::tabs:
                    return LIBLIUI_UI_A11Y_ROLE_PAGE_TAB_LIST;
                case ui::BehaviorKind::segmented:
                    return LIBLIUI_UI_A11Y_ROLE_GROUPING;
            }
        }
        if (node.kind == Kind::text) return LIBLIUI_UI_A11Y_ROLE_LABEL;
        if (node.kind == Kind::scroll) {
            return LIBLIUI_UI_A11Y_ROLE_SCROLL_PANE;
        }
        if (node.kind == Kind::row || node.kind == Kind::column ||
            node.kind == Kind::grid || node.kind == Kind::overlay) {
            return LIBLIUI_UI_A11Y_ROLE_GROUPING;
        }
        return LIBLIUI_UI_A11Y_ROLE_GENERIC;
    }

    void add(const SolvedNode &node, std::uint64_t parent,
             std::string_view path, const InteractionBinding *parent_binding,
             bool selected_by_parent) {
        const std::uint64_t id = register_node(node, path);
        const XunAccessibilityState state = state_for(node);
        libliui_ui_a11y_node out{};
        out.struct_size = sizeof(out);
        out.id = id;
        out.parent = parent;
        out.role = role_for(node, parent_binding);
        out.rect = libliui_rect{node.box.x, node.box.y, node.box.width,
                                node.box.height};
        const bool focusable = node.interaction.has_value() ||
                               parent_binding != nullptr;
        if (state.focused) out.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSED;
        if (state.focus_visible) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE;
        }
        if (state.disabled) out.flags |= LIBLIUI_UI_A11Y_FLAG_DISABLED;
        if (focusable && !state.disabled) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSABLE;
        }
        if (state.checked || selected_by_parent) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_CHECKED;
        }
        if (state.selected || selected_by_parent) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_SELECTED;
        }
        if (options_.host_only) out.flags |= LIBLIUI_UI_A11Y_FLAG_HOST_ONLY;
        const std::string_view name = node.text_content.empty()
                                          ? std::string_view(node.id)
                                          : std::string_view(node.text_content);
        set_text(out.name, out.name_length, name);
        if (node.kind == Kind::text && !node.text_content.empty() &&
            !node.interaction) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_HAS_TEXT;
            set_text(out.value, out.value_length, node.text_content);
        }
        if (node.interaction) {
            switch (node.interaction->kind) {
                case ui::BehaviorKind::button:
                    out.actions = xun_click_actions;
                    out.action_count = 1;
                    break;
                case ui::BehaviorKind::toggle:
                    out.actions = xun_toggle_actions;
                    out.action_count = 1;
                    break;
                case ui::BehaviorKind::slider:
                    out.actions = xun_slider_actions;
                    out.action_count = 3;
                    out.flags |= LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC;
                    out.numeric_value = std::clamp(state.value, 0.0f, 1.0f);
                    out.numeric_min = 0.0;
                    out.numeric_max = 1.0;
                    out.numeric_increment = node.interaction->step > 0.0f
                                                ? node.interaction->step
                                                : 0.01;
                    break;
                case ui::BehaviorKind::select:
                    out.actions = xun_toggle_actions;
                    out.action_count = 1;
                    break;
                case ui::BehaviorKind::tabs:
                case ui::BehaviorKind::segmented:
                    break;
            }
        } else if (parent_binding != nullptr) {
            out.actions = xun_select_actions;
            out.action_count = 1;
        }
        snapshot_.nodes.push_back(out);
        if (node.interaction &&
            node.interaction->kind == ui::BehaviorKind::select && !state.open) {
            return;
        }
        std::uint64_t child_parent = id;
        if (node.interaction &&
            node.interaction->kind == ui::BehaviorKind::select) {
            child_parent = xun_a11y_hash(std::string(path) + "/popup");
            if (!used_ids_.insert(child_parent).second) {
                throw std::invalid_argument("Xun popup id collision");
            }
            libliui_ui_a11y_node menu{};
            menu.struct_size = sizeof(menu);
            menu.id = child_parent;
            menu.parent = id;
            menu.role = LIBLIUI_UI_A11Y_ROLE_MENU;
            menu.rect = out.rect;
            if (options_.host_only) {
                menu.flags |= LIBLIUI_UI_A11Y_FLAG_HOST_ONLY;
            }
            snapshot_.nodes.push_back(menu);
        }
        const std::uint32_t item_count = node.interaction
            ? effective_interaction_item_count(
                  *node.interaction, interaction_child_count(node))
            : 0;
        const bool has_source_map =
            node.source_child_count > node.children.size();
        for (std::size_t index = 0; index < node.children.size(); ++index) {
            const SolvedNode &child = node.children[index];
            const std::size_t source_index = has_source_map
                                                 ? child.source_index
                                                 : index;
            const bool selected = source_index < item_count &&
                node.interaction &&
                static_cast<std::int32_t>(source_index) ==
                    state.selected_index;
            add(child, child_parent,
                std::string(path) + "/" + child.id,
                node.interaction ? &*node.interaction : nullptr, selected);
        }
    }

    const Plan &plan_;
    const XunAccessibilityOptions &options_;
    XunAccessibilitySnapshot snapshot_;
    std::unordered_set<std::string> seen_nodes_;
    std::unordered_set<std::uint64_t> used_ids_;
};

} // namespace detail

inline std::expected<XunAccessibilitySnapshot, ui::Error>
make_xun_accessibility(const Plan &plan,
                       const XunAccessibilityOptions &options = {}) {
    try {
        return detail::XunAccessibilityBuilder(plan, options).build();
    } catch (const std::invalid_argument &) {
        return std::unexpected(
            ui::make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    } catch (const std::bad_alloc &) {
        return std::unexpected(ui::make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
    }
}

inline libliui_result sync_xun_accessibility(
    libliui_ui_a11y *bridge, const XunAccessibilitySnapshot &snapshot) {
    return libliui_ui_a11y_update(
        bridge, snapshot.nodes.empty() ? nullptr : snapshot.nodes.data(),
        static_cast<std::uint32_t>(snapshot.nodes.size()));
}

} // namespace libliui::xun
