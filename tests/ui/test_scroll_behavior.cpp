#include "libliui/ui/scroll_behavior.hpp"

#include <cmath>
#include <cstdio>

#include <xkbcommon/xkbcommon-keysyms.h>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL scroll behavior: %s\n", message);
    }
}

bool near(float value, float expected) {
    return std::fabs(value - expected) < 0.01f;
}

libliui::ui::ScrollBehaviorDesc make_desc() {
    libliui::ui::ScrollBehaviorDesc desc;
    desc.viewport = libliui::core::Rect{0.0f, 0.0f, 100.0f, 100.0f};
    desc.viewport_size = 100.0f;
    desc.content_size = 500.0f;
    desc.inertia_enabled = true;
    desc.deceleration = 1000.0f;
    return desc;
}

libliui::ui::ScrollBehaviorResult pointer_reduce(
    const libliui::ui::ScrollBehaviorDesc &desc,
    libliui::ui::ScrollBehaviorState &state, uint32_t type, float x, float y,
    float scroll = 0.0f,
    uint32_t button = LIBLIUI_CORE_POINTER_BUTTON_LEFT,
    bool cancelled = false) {
    libliui_core_pointer_event pointer{};
    pointer.struct_size = sizeof(pointer);
    pointer.type = type;
    pointer.button = button;
    pointer.x = x;
    pointer.y = y;
    pointer.scroll_y = desc.horizontal ? 0.0f : scroll;
    pointer.scroll_x = desc.horizontal ? scroll : 0.0f;
    pointer.cancelled = cancelled;
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_POINTER;
    event.pointer = &pointer;
    auto result = libliui::ui::reduce_scroll_behavior(desc, state, event);
    check(result.has_value(), "pointer scroll reduction succeeds");
    return result.value_or(libliui::ui::ScrollBehaviorResult{});
}

libliui::ui::ScrollBehaviorResult key_reduce(
    const libliui::ui::ScrollBehaviorDesc &desc,
    libliui::ui::ScrollBehaviorState &state, uint32_t keysym) {
    libliui_core_key_event key{};
    key.struct_size = sizeof(key);
    key.keysym = keysym;
    key.pressed = true;
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_KEY;
    event.key = &key;
    auto result = libliui::ui::reduce_scroll_behavior(desc, state, event);
    check(result.has_value(), "key scroll reduction succeeds");
    return result.value_or(libliui::ui::ScrollBehaviorResult{});
}

libliui::ui::ScrollBehaviorResult touch_reduce(
    const libliui::ui::ScrollBehaviorDesc &desc,
    libliui::ui::ScrollBehaviorState &state, uint32_t type, float x, float y,
    uint32_t time) {
    libliui_core_touch_event touch{};
    touch.struct_size = sizeof(touch);
    touch.type = type;
    touch.x = x;
    touch.y = y;
    touch.time = time;
    auto result = libliui::ui::reduce_scroll_behavior(desc, state, touch);
    check(result.has_value(), "touch scroll reduction succeeds");
    return result.value_or(libliui::ui::ScrollBehaviorResult{});
}

} // namespace

int main() {
    {
        auto desc = make_desc();
        libliui::ui::ScrollBehaviorState state;
        auto result = pointer_reduce(desc, state, LIBLIUI_CORE_POINTER_SCROLL,
                                     50.0f, 50.0f, 50.0f);
        check(result.handled && result.offset_changed &&
                  near(result.offset, 50.0f),
              "wheel scroll updates caller-owned offset");
        state.focused = true;
        result = key_reduce(desc, state, XKB_KEY_Page_Down);
        check(result.offset_changed && near(result.offset, 140.0f),
              "PageDown scrolls by 90 percent of viewport");
        result = key_reduce(desc, state, XKB_KEY_End);
        check(near(result.offset, 400.0f),
              "End clamps to maximum content offset");
        result = key_reduce(desc, state, XKB_KEY_Home);
        check(near(result.offset, 0.0f), "Home returns to offset zero");
    }

    {
        auto desc = make_desc();
        desc.scrollbar_enabled = true;
        desc.scrollbar_track = libliui::core::Rect{100.0f, 0.0f, 10.0f,
                                                   100.0f};
        desc.scrollbar_thumb = libliui::core::Rect{100.0f, 20.0f, 10.0f,
                                                   20.0f};
        libliui::ui::ScrollBehaviorState state;
        auto result = pointer_reduce(desc, state, LIBLIUI_CORE_POINTER_PRESS,
                                     105.0f, 30.0f);
        check(result.drag_started && state.scrollbar_dragging &&
                  near(state.drag_grab, 10.0f),
              "thumb press captures scrollbar grab offset");
        result = pointer_reduce(desc, state, LIBLIUI_CORE_POINTER_MOVE,
                                105.0f, 50.0f);
        check(result.offset_changed && near(result.offset, 200.0f),
              "scrollbar drag maps thumb travel to content range");
        result = pointer_reduce(desc, state, LIBLIUI_CORE_POINTER_RELEASE,
                                105.0f, 50.0f);
        check(result.drag_ended && !state.scrollbar_dragging,
              "scrollbar release ends drag");
    }

    {
        auto desc = make_desc();
        libliui::ui::ScrollBehaviorState state;
        auto result = touch_reduce(desc, state, LIBLIUI_CORE_TOUCH_DOWN,
                                   50.0f, 80.0f, 0);
        check(result.drag_started && state.dragging,
              "touch down starts content drag");
        result = touch_reduce(desc, state, LIBLIUI_CORE_TOUCH_MOVE,
                              50.0f, 60.0f, 16);
        check(result.offset_changed && near(result.offset, 20.0f) &&
                  result.velocity > 0.0f,
              "touch move follows finger and records fling velocity");
        result = touch_reduce(desc, state, LIBLIUI_CORE_TOUCH_UP,
                              50.0f, 60.0f, 32);
        check(result.drag_ended && result.inertia_started &&
                  result.request_frame && state.inertia,
              "touch release starts inertial fling");
        bool stopped = false;
        for (int frame = 0; frame < 240 && state.inertia; ++frame) {
            auto advanced = libliui::ui::advance_scroll_behavior(desc, state,
                                                                  1.0f / 60.0f);
            check(advanced.has_value(), "inertial advance succeeds");
            if (advanced) {
                stopped = advanced->inertia_stopped;
                check(advanced->offset >= 0.0f && advanced->offset <= 400.0f,
                      "inertial offset remains clamped");
            }
        }
        check(!state.inertia && stopped,
              "fling decelerates to a stopped frame without overscroll");
    }

    {
        auto desc = make_desc();
        libliui::ui::ScrollBehaviorState state;
        (void)touch_reduce(desc, state, LIBLIUI_CORE_TOUCH_DOWN, 50.0f, 80.0f,
                           0);
        (void)touch_reduce(desc, state, LIBLIUI_CORE_TOUCH_MOVE, 50.0f, 60.0f,
                           16);
        auto result = touch_reduce(desc, state, LIBLIUI_CORE_TOUCH_CANCEL,
                                   50.0f, 60.0f, 32);
        check(result.drag_ended && !state.dragging && !state.inertia &&
                  near(state.velocity, 0.0f),
              "touch cancel clears drag and fling state");
    }

    {
        auto desc = make_desc();
        desc.horizontal = true;
        libliui::ui::ScrollBehaviorState state;
        auto result = pointer_reduce(desc, state, LIBLIUI_CORE_POINTER_SCROLL,
                                     50.0f, 50.0f, 60.0f);
        check(result.offset_changed && near(result.offset, 60.0f),
              "horizontal reducer consumes horizontal wheel distance");
    }

    {
        libliui_ui_scroll_behavior_state state{};
        state.struct_size = sizeof(state);
        state.offset = 10.0f;
        state.dragging = true;
        state.inertia = true;
        check(libliui_ui_scroll_behavior_reset(&state) == LIBLIUI_RESULT_OK &&
                  near(state.offset, 0.0f) && !state.dragging &&
                  !state.inertia,
              "C reset clears scroll state");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d scroll behavior checks failed\n", failures);
        return 1;
    }
    std::printf("public scroll behavior tests passed\n");
    return 0;
}
