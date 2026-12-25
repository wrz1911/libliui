#include "libliui/ui/behavior.hpp"

#include <cmath>
#include <array>
#include <cstdint>
#include <cstdio>

#include <xkbcommon/xkbcommon-keysyms.h>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL behavior: %s\n", message);
    }
}

bool near(float value, float expected) {
    return std::fabs(value - expected) < 0.0001f;
}

libliui::ui::BehaviorResult pointer_reduce(
    const libliui::ui::BehaviorDesc &desc,
    libliui::ui::BehaviorState &state, std::uint32_t type, float x, float y,
    std::uint32_t button = LIBLIUI_CORE_POINTER_BUTTON_LEFT,
    bool cancelled = false, std::int32_t item_index = -1) {
    libliui_core_pointer_event pointer{};
    pointer.struct_size = sizeof(pointer);
    pointer.type = type;
    pointer.button = button;
    pointer.x = x;
    pointer.y = y;
    pointer.cancelled = cancelled;
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_POINTER;
    event.pointer = &pointer;
    auto result = libliui::ui::reduce_behavior(desc, event, state, item_index);
    check(result.has_value(), "pointer behavior reduction succeeds");
    return result.value_or(libliui::ui::BehaviorResult{});
}

libliui::ui::BehaviorResult key_reduce(
    const libliui::ui::BehaviorDesc &desc,
    libliui::ui::BehaviorState &state, std::uint32_t keysym,
    bool pressed = true, bool repeat = false) {
    libliui_core_key_event key{};
    key.struct_size = sizeof(key);
    key.keysym = keysym;
    key.pressed = pressed;
    key.repeat = repeat;
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_KEY;
    event.key = &key;
    auto result = libliui::ui::reduce_behavior(desc, event, state);
    check(result.has_value(), "key behavior reduction succeeds");
    return result.value_or(libliui::ui::BehaviorResult{});
}

libliui::ui::BehaviorDesc desc(libliui::ui::BehaviorKind kind) {
    libliui::ui::BehaviorDesc value;
    value.kind = kind;
    value.bounds = libliui::core::Rect{0.0f, 0.0f, 100.0f, 40.0f};
    return value;
}

} // namespace

int main() {
    using libliui::ui::BehaviorKind;
    using libliui::ui::BehaviorState;

    {
        auto control = desc(BehaviorKind::button);
        BehaviorState state;
        auto result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_MOVE,
                                     20.0f, 20.0f);
        check(result.handled && state.hovered, "button hover is public state");
        result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS,
                                20.0f, 20.0f);
        check(result.handled && state.pressed && state.focused,
              "button press is captured by caller state");
        result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_RELEASE,
                                20.0f, 20.0f);
        check(result.clicked && !state.pressed && !state.dragging &&
                  state.active_index == -1,
              "button release activates and clears capture");
        (void)pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS, 1.0f,
                             1.0f);
        result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_RELEASE,
                                150.0f, 20.0f);
        check(!result.clicked && !state.pressed,
              "button release outside does not click");
    }

    {
        auto control = desc(BehaviorKind::toggle);
        BehaviorState state;
        state.focused = true;
        auto result = key_reduce(control, state, XKB_KEY_space);
        check(result.clicked && result.checked,
              "toggle keyboard action proposes checked=true");
        control.checked = result.checked;
        result = key_reduce(control, state, XKB_KEY_Return);
        check(result.clicked && !result.checked,
              "toggle caller-owned value can toggle back");
    }

    {
        auto control = desc(BehaviorKind::slider);
        control.bounds.width = 200.0f;
        control.step = 0.05f;
        BehaviorState state;
        auto result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS,
                                     150.0f, 20.0f);
        check(result.drag_started && result.value_changed &&
                  near(result.value, 0.75f) && state.dragging,
              "slider press starts drag and proposes a stepped value");
        control.value = result.value;
        result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_MOVE,
                                100.0f, 20.0f);
        check(result.value_changed && near(result.value, 0.5f),
              "slider drag updates value outside drawing descriptor");
        control.value = result.value;
        result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_RELEASE,
                                50.0f, 20.0f);
        check(result.drag_ended && near(result.value, 0.25f) &&
                  !state.dragging && !state.pressed,
              "slider release ends drag and returns final value");
        control.value = result.value;
        state.focused = true;
        result = key_reduce(control, state, XKB_KEY_Right);
        check(result.value_changed && near(result.value, 0.3f),
              "slider keyboard step uses the public step value");
        (void)pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS, 50.0f,
                             20.0f);
        result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_RELEASE,
                                50.0f, 20.0f, LIBLIUI_CORE_POINTER_BUTTON_LEFT,
                                true);
        check(result.drag_ended && !result.value_changed && !state.dragging,
              "cancelled slider release clears capture without another value");
    }

    {
        auto control = desc(BehaviorKind::select);
        control.item_count = 3;
        control.selected = 0;
        BehaviorState state;
        (void)pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS, 10.0f,
                             10.0f);
        auto result = pointer_reduce(control, state,
                                     LIBLIUI_CORE_POINTER_RELEASE, 10.0f,
                                     10.0f);
        check(result.clicked && result.open_changed && result.open,
              "select trigger proposes open=true");
        control.open = true;
        (void)pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS, 10.0f,
                             100.0f, LIBLIUI_CORE_POINTER_BUTTON_LEFT, false,
                             2);
        result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_RELEASE,
                                10.0f, 100.0f,
                                LIBLIUI_CORE_POINTER_BUTTON_LEFT, false, 2);
        check(result.selection_changed && result.selected == 2 &&
                  result.open_changed && !result.open,
              "select popup item returns selection and closes popup");
        control.open = true;
        control.selected = 2;
        state.focused = true;
        result = key_reduce(control, state, XKB_KEY_Escape);
        check(result.open_changed && !result.open,
              "select Escape closes without changing selection");
    }

    {
        auto control = desc(BehaviorKind::tabs);
        control.bounds.width = 200.0f;
        control.item_count = 2;
        control.geometry_flags =
            LIBLIUI_UI_BEHAVIOR_GEOMETRY_EQUAL_WIDTH;
        control.selected = 0;
        BehaviorState state;
        (void)pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS, 150.0f,
                             20.0f);
        auto result = pointer_reduce(control, state,
                                     LIBLIUI_CORE_POINTER_RELEASE, 150.0f,
                                     20.0f);
        check(result.selection_changed && result.selected == 1,
              "tabs use public equal-width hit testing");
        control.kind = BehaviorKind::segmented;
        control.selected = 1;
        state.focused = true;
        result = key_reduce(control, state, XKB_KEY_Left);
        check(result.selection_changed && result.selected == 0,
              "segmented keyboard navigation returns selection");
    }

    {
        auto control = desc(BehaviorKind::tabs);
        control.bounds.width = 200.0f;
        control.item_count = 2;
        control.selected = 0;
        BehaviorState state;
        (void)pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS,
                             150.0f, 20.0f);
        auto result = pointer_reduce(control, state,
                                     LIBLIUI_CORE_POINTER_RELEASE,
                                     150.0f, 20.0f);
        check(!result.selection_changed,
              "multi-item pointer input does not guess missing geometry");
        state = {};
        (void)pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS,
                             150.0f, 20.0f,
                             LIBLIUI_CORE_POINTER_BUTTON_LEFT, false, 1);
        result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_RELEASE,
                                150.0f, 20.0f,
                                LIBLIUI_CORE_POINTER_BUTTON_LEFT, false, 1);
        check(result.selection_changed && result.selected == 1,
              "explicit item_index remains valid without default geometry");
    }

    {
        auto control = desc(BehaviorKind::tabs);
        control.bounds.width = 200.0f;
        control.item_count = 2;
        control.selected = 0;
        const std::array<libliui::core::Rect, 2> rects{{
            {0.0f, 0.0f, 30.0f, 40.0f},
            {40.0f, 0.0f, 160.0f, 40.0f},
        }};
        control.item_rects = rects;
        BehaviorState state;
        (void)pointer_reduce(control, state, LIBLIUI_CORE_POINTER_PRESS,
                             50.0f, 20.0f);
        const auto result = pointer_reduce(
            control, state, LIBLIUI_CORE_POINTER_RELEASE, 50.0f, 20.0f);
        check(result.selection_changed && result.selected == 1,
              "non-uniform item_rects drive pointer hit testing");
    }

    {
        auto control = desc(BehaviorKind::button);
        control.disabled = true;
        BehaviorState state;
        state.hovered = true;
        state.pressed = true;
        state.dragging = true;
        state.active_index = 3;
        auto result = pointer_reduce(control, state, LIBLIUI_CORE_POINTER_MOVE,
                                     1.0f, 1.0f);
        check(!result.handled && !result.clicked && !state.hovered &&
                  !state.pressed && !state.dragging &&
                  state.active_index == -1,
              "disabled controls clear transient state without activation");
    }

    {
        auto control = desc(BehaviorKind::button);
        BehaviorState state;
        state.focused = true;
        auto result = key_reduce(control, state, XKB_KEY_space, true, false);
        check(result.clicked, "button accepts the initial activation key");
        result = key_reduce(control, state, XKB_KEY_space, true, true);
        check(!result.handled && !result.clicked,
              "button ignores repeated activation keys");
        control.kind = BehaviorKind::toggle;
        result = key_reduce(control, state, XKB_KEY_Return, true, true);
        check(!result.handled && !result.clicked && !result.checked,
              "toggle ignores repeated activation keys");
    }

    {
        auto control = desc(BehaviorKind::slider);
        control.value = 0.5f;
        control.step = 0.1f;
        BehaviorState state;
        state.focused = true;
        const auto result = key_reduce(control, state, XKB_KEY_Right,
                                       true, true);
        check(result.value_changed && near(result.value, 0.6f),
              "slider keeps directional auto-repeat");
        control = desc(BehaviorKind::tabs);
        control.item_count = 2;
        control.selected = 0;
        const auto tab_result = key_reduce(control, state, XKB_KEY_Right,
                                           true, true);
        check(tab_result.selection_changed && tab_result.selected == 1,
              "tabs keep directional auto-repeat navigation");
    }

    {
        libliui_ui_behavior_state state{};
        state.struct_size = sizeof(state);
        state.hovered = true;
        state.pressed = true;
        state.focused = true;
        state.active_index = 4;
        check(libliui_ui_behavior_reset(&state) == LIBLIUI_RESULT_OK &&
                  !state.hovered && !state.pressed && !state.focused &&
                  state.active_index == -1,
              "C behavior reset preserves ABI and clears state");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d behavior checks failed\n", failures);
        return 1;
    }
    std::printf("public UI behavior tests passed\n");
    return 0;
}
