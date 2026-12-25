#pragma once

// Xun -> public UI interaction bridge. The host owns node lifetime, behavior
// state and semantic values; this header adds no retained widget tree.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "libliui/ui/behavior.hpp"
#include "libliui/ui/interaction.hpp"
#include "libliui/xun.hpp"

namespace libliui::xun {

struct InteractionBinding;

struct InteractionValues {
    bool disabled = false;
    bool checked = false;
    bool open = false;
    std::int32_t selected = -1;
    float value = 0.0f;
};

struct BoundInteraction {
    const SolvedNode *node = nullptr; // borrowed
    InteractionBinding binding;
    InteractionValues values;         // input snapshot, never mutated here
    ui::BehaviorState state;          // caller-owned persistent state
};

struct InteractionAction {
    std::string node;
    std::string event;
    bool emit_event = false;
    ui::BehaviorResult behavior;
};

inline void sync_interaction_state(const ui::InteractionState &source,
                                   ui::BehaviorState &target) noexcept {
    target.hovered = source.hovered;
    target.pressed = source.held;
    target.dragging = source.held && source.dragged;
    target.focused = source.focused;
}

inline std::expected<InteractionAction, ui::Error> reduce_interaction(
    BoundInteraction &target, const libliui_ui_event &event,
    std::int32_t item_index = -1) {
    if (target.node == nullptr || target.binding.event.empty()) {
        return std::unexpected(
            ui::make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    ui::BehaviorDesc desc;
    desc.kind = target.binding.kind;
    desc.bounds = core::Rect{target.node->box.x, target.node->box.y,
                             target.node->box.width, target.node->box.height};
    desc.disabled = target.values.disabled;
    desc.checked = target.values.checked;
    desc.open = target.values.open;
    desc.item_count = effective_interaction_item_count(
        target.binding, interaction_child_count(*target.node));
    desc.selected = target.values.selected;
    desc.value = target.values.value;
    desc.step = target.binding.step;
    std::vector<core::Rect> item_geometry;
    if (interaction_uses_items(target.binding.kind) && item_index < 0) {
        const std::uint32_t count = effective_interaction_item_count(
            target.binding, interaction_child_count(*target.node));
        if (count == target.node->children.size() &&
            interaction_child_count(*target.node) ==
                target.node->children.size()) {
            item_geometry.reserve(count);
            for (const SolvedNode &child : target.node->children) {
                item_geometry.push_back(core::Rect{
                    child.box.x, child.box.y, child.box.width,
                    child.box.height});
            }
            desc.item_rects = std::span<const core::Rect>(item_geometry);
        }
    }
    auto behavior = ui::reduce_behavior(desc, event, target.state, item_index);
    if (!behavior) {
        return std::unexpected(behavior.error());
    }
    return InteractionAction{
        target.node->id,
        target.binding.event,
        behavior->clicked || behavior->value_changed ||
            behavior->open_changed || behavior->selection_changed,
        *behavior,
    };
}

inline std::expected<std::optional<InteractionAction>, ui::Error>
reduce_node_interaction(const SolvedNode &node, InteractionValues values,
                        ui::BehaviorState &state,
                        const libliui_ui_event &event,
                        std::int32_t item_index = -1) {
    if (!node.interaction) return std::optional<InteractionAction>{};
    BoundInteraction target{&node, *node.interaction, values, state};
    auto action = reduce_interaction(target, event, item_index);
    if (!action) return std::unexpected(action.error());
    state = target.state;
    return std::optional<InteractionAction>{std::move(*action)};
}

inline std::expected<std::optional<InteractionAction>, ui::Error>
reduce_item_interaction(const SolvedNode &parent, const SolvedNode &item,
                        InteractionValues values, ui::BehaviorState &state,
                        const libliui_ui_event &event) {
    if (!parent.interaction ||
        item.source_index > static_cast<std::size_t>(
                                std::numeric_limits<std::int32_t>::max()) ||
        item.source_index >= effective_interaction_item_count(
                                 *parent.interaction,
                                 interaction_child_count(parent))) {
        return std::unexpected(
            ui::make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    return reduce_node_interaction(
        parent, values, state, event,
        static_cast<std::int32_t>(item.source_index));
}

// Uses the existing public C event dispatcher in caller-specified target
// order. The returned action is the first handled target, including hover or
// drag actions with emit_event=false. Semantic values are never written back.
inline std::expected<std::optional<InteractionAction>, ui::Error>
dispatch_interaction(std::span<BoundInteraction> interactions,
                     const libliui_ui_event &event,
                     std::int32_t item_index = -1) {
    struct Context {
        BoundInteraction *target = nullptr;
        std::int32_t item_index = -1;
        std::optional<InteractionAction> action;
    };
    if (interactions.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            ui::make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    std::vector<Context> contexts(interactions.size());
    std::vector<libliui_ui_event_target> targets(interactions.size());
    for (std::size_t i = 0; i < interactions.size(); ++i) {
        contexts[i].target = &interactions[i];
        contexts[i].item_index = item_index;
        targets[i].struct_size = sizeof(targets[i]);
        targets[i].userdata = &contexts[i];
        targets[i].handler = [](void *userdata,
                                const libliui_ui_event *incoming,
                                bool *handled) -> libliui_result {
            auto &context = *static_cast<Context *>(userdata);
            try {
                auto action = reduce_interaction(
                    *context.target, *incoming, context.item_index);
                if (!action) return LIBLIUI_RESULT_INTERNAL;
                *handled = action->behavior.handled;
                if (*handled) context.action = std::move(*action);
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INTERNAL;
            }
        };
    }
    bool handled = false;
    const libliui_result result = libliui_ui_event_dispatch(
        targets.empty() ? nullptr : targets.data(),
        static_cast<std::uint32_t>(targets.size()), &event, &handled);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(ui::make_error(result));
    }
    if (!handled) return std::optional<InteractionAction>{};
    for (auto &context : contexts) {
        if (context.action) return std::move(context.action);
    }
    return std::unexpected(ui::make_error(LIBLIUI_RESULT_INTERNAL));
}

} // namespace libliui::xun
