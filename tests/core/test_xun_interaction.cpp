#include "libliui/xun_interaction.hpp"

#include <array>
#include <cstdio>

#include <xkbcommon/xkbcommon-keysyms.h>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL xun interaction: %s\n", message);
    }
}

libliui::xun::BoundInteraction make_target(
    const libliui::xun::SolvedNode &node, libliui::ui::BehaviorKind kind,
    std::string event = "activate") {
    libliui::xun::BoundInteraction target;
    target.node = &node;
    target.binding.kind = kind;
    target.binding.event = std::move(event);
    return target;
}

libliui::xun::InteractionAction pointer_action(
    libliui::xun::BoundInteraction &target, uint32_t type) {
    libliui_core_pointer_event pointer{};
    pointer.struct_size = sizeof(pointer);
    pointer.type = type;
    pointer.button = LIBLIUI_CORE_POINTER_BUTTON_LEFT;
    pointer.x = 20.0f;
    pointer.y = 20.0f;
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_POINTER;
    event.pointer = &pointer;
    auto action = libliui::xun::reduce_interaction(target, event);
    check(action.has_value(), "pointer interaction reduces");
    return action.value_or(libliui::xun::InteractionAction{});
}

} // namespace

int main() {
    libliui::xun::SolvedNode node;
    node.id = "save";
    node.box = libliui::xun::Box{0.0f, 0.0f, 100.0f, 40.0f};
    auto target = make_target(node, libliui::ui::BehaviorKind::button, "save");
    auto action = pointer_action(target, LIBLIUI_CORE_POINTER_PRESS);
    check(!action.emit_event && target.state.pressed,
          "press updates caller state without emitting event");
    action = pointer_action(target, LIBLIUI_CORE_POINTER_RELEASE);
    check(action.emit_event && action.node == "save" &&
              action.event == "save" && action.behavior.clicked &&
              !target.state.pressed,
          "release emits the bound node event");

    target = make_target(node, libliui::ui::BehaviorKind::toggle, "toggle");
    target.state.focused = true;
    libliui_core_key_event key{};
    key.struct_size = sizeof(key);
    key.keysym = XKB_KEY_space;
    key.pressed = true;
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_KEY;
    event.key = &key;
    auto reduced = libliui::xun::reduce_interaction(target, event);
    check(reduced && reduced->behavior.checked && !target.values.checked,
          "semantic value remains host-owned across keyboard reduction");

    libliui::ui::InteractionState interaction;
    interaction.hovered = true;
    interaction.held = true;
    interaction.dragged = true;
    interaction.focused = true;
    libliui::ui::BehaviorState behavior_state;
    libliui::xun::sync_interaction_state(interaction, behavior_state);
    check(behavior_state.hovered && behavior_state.pressed &&
              behavior_state.dragging && behavior_state.focused,
          "InteractionContext frame state synchronizes to public behavior");

    std::array<libliui::xun::BoundInteraction, 1> targets{
        make_target(node, libliui::ui::BehaviorKind::button, "dispatch")};
    libliui_core_pointer_event pointer{};
    pointer.struct_size = sizeof(pointer);
    pointer.button = LIBLIUI_CORE_POINTER_BUTTON_LEFT;
    pointer.x = 10.0f;
    pointer.y = 10.0f;
    event.type = LIBLIUI_UI_EVENT_POINTER;
    event.pointer = &pointer;
    pointer.type = LIBLIUI_CORE_POINTER_PRESS;
    auto dispatched = libliui::xun::dispatch_interaction(targets, event);
    check(dispatched && dispatched->has_value() &&
              !(*dispatched)->emit_event,
          "public event dispatcher routes press to bound node");
    pointer.type = LIBLIUI_CORE_POINTER_RELEASE;
    dispatched = libliui::xun::dispatch_interaction(targets, event);
    check(dispatched && dispatched->has_value() &&
              (*dispatched)->event == "dispatch" &&
              (*dispatched)->behavior.clicked,
          "public event dispatcher returns the activating action");

    node.interaction = libliui::xun::InteractionBinding{};
    node.interaction->kind = libliui::ui::BehaviorKind::button;
    node.interaction->event = "native";
    libliui::ui::BehaviorState native_state;
    pointer.type = LIBLIUI_CORE_POINTER_PRESS;
    auto native = libliui::xun::reduce_node_interaction(
        node, {}, native_state, event);
    check(native && native->has_value() && !(*native)->emit_event,
          "native SolvedNode binding handles pointer press");
    pointer.type = LIBLIUI_CORE_POINTER_RELEASE;
    native = libliui::xun::reduce_node_interaction(
        node, {}, native_state, event);
    check(native && native->has_value() && (*native)->event == "native" &&
              (*native)->behavior.clicked,
          "native SolvedNode binding emits its JSON-compatible event");

    if (failures != 0) {
        std::fprintf(stderr, "%d xun interaction checks failed\n", failures);
        return 1;
    }
    std::printf("xun interaction tests passed\n");
    return 0;
}
