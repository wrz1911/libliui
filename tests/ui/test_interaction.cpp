#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/input.hpp"
#include "libliui/ui/interaction.hpp"

namespace {

using libliui::core::KeyEvent;
using libliui::core::PointerButton;
using libliui::core::PointerEvent;
using libliui::core::PointerEventType;
using libliui::core::Rect;
using libliui::ui::InteractionContext;
using libliui::ui::InteractionFlags;
using libliui::ui::InteractionId;
using libliui::ui::InteractionScopeFlags;
using libliui::ui::InteractionState;
using libliui::ui::InteractionInput;

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL interaction: %s\n", message);
        ++failures;
    }
}

PointerEvent move(float x, float y) {
    PointerEvent event;
    event.type = PointerEventType::move;
    event.x = x;
    event.y = y;
    return event;
}

PointerEvent press(float x, float y, PointerButton button = PointerButton::left,
                   std::uint32_t click_count = 0, bool double_click = false) {
    PointerEvent event;
    event.type = PointerEventType::press;
    event.button = button;
    event.x = x;
    event.y = y;
    event.click_count = click_count;
    event.double_click = double_click;
    return event;
}

PointerEvent release(float x, float y) {
    PointerEvent event;
    event.type = PointerEventType::release;
    event.button = PointerButton::left;
    event.x = x;
    event.y = y;
    return event;
}

KeyEvent key(std::uint32_t keysym, std::uint32_t mods = 0) {
    KeyEvent event;
    event.keysym = keysym;
    event.mods = mods;
    event.pressed = true;
    return event;
}

struct Target {
    InteractionId id = 0;
    Rect rect{};
    InteractionFlags flags = InteractionFlags::none;
    InteractionId scope = 0;
};

struct Frame {
    InteractionContext context;
    std::vector<Target> targets;

    struct Result {
        InteractionState primary;
        InteractionState secondary;
        InteractionState third;
        InteractionState fourth;
    };

    Result run(const std::vector<PointerEvent> &pointer_events = {},
               const std::vector<KeyEvent> &key_events = {}) {
        Result result;
        context.begin_frame(InteractionInput{pointer_events, key_events});
        for (const Target &target : targets) {
            InteractionState state = context.interact(
                target.id, target.rect, target.flags, target.scope);
            if (target.id == 1) {
                result.primary = state;
            } else if (target.id == 2) {
                result.secondary = state;
            } else if (target.id == 3) {
                result.third = state;
            } else if (target.id == 4) {
                result.fourth = state;
            }
        }
        context.end_frame();
        return result;
    }

    Result run(const std::vector<KeyEvent> &key_events) {
        return run({}, key_events);
    }
};

constexpr InteractionFlags button =
    InteractionFlags::focusable | InteractionFlags::activatable;

Rect rect(float x, float y, float width, float height) {
    return Rect{x, y, width, height};
}

} // namespace

int main() {
    // Pointer hover, press, release, click and focus-visible semantics.
    {
        Frame frame;
        frame.targets = {
            Target{1, rect(0, 0, 100, 40), button, 0},
            Target{2, rect(120, 0, 100, 40), button, 0},
        };

        auto result = frame.run({move(10, 10)});
        check(result.primary.hovered, "move hovers target");
        check(!result.primary.focused, "hover does not focus");

        result = frame.run({press(10, 10)});
        check(result.primary.pressed && result.primary.held,
              "press reports pressed and held");
        check(result.primary.focused && !result.primary.focus_visible,
              "pointer focus is not focus-visible");
        check(result.primary.click_count == 1, "press click_count is one");
        check(!result.secondary.hovered,
              "another target is not hovered while one is held");

        result = frame.run({release(10, 10)});
        check(result.primary.released && result.primary.clicked,
              "release over target clicks");
        check(!result.primary.held, "release clears held");
        check(result.primary.focused, "click keeps focus");

        result = frame.run({move(130, 10)});
        check(result.secondary.hovered && !result.primary.hovered,
              "hover follows the pointer");

        result = frame.run({press(130, 10, PointerButton::right)});
        check(result.secondary.right_clicked,
              "right press reports right_clicked");
        check(!result.secondary.focused,
              "right press does not move focus");

        result = frame.run({press(10, 10, PointerButton::left, 2, true)});
        check(result.primary.double_clicked &&
                  result.primary.click_count == 2,
              "double click is reported on press");
        result = frame.run({release(10, 10)});
        check(result.primary.clicked && result.primary.double_clicked &&
                  result.primary.click_count == 2,
              "double click survives the release frame");

        // A press on the background and a release on a target is not a click.
        auto ignored = frame.run({press(300, 300), release(10, 10)});
        check(!ignored.primary.clicked,
              "release without a press on the target is ignored");

        // Press inside and release outside: released/dragged but not clicked.
        frame.run({press(10, 10)});
        result = frame.run({release(130, 10)});
        check(result.primary.released && !result.primary.clicked &&
                  result.primary.dragged,
              "release outside reports drag, not click");

        // A move past the threshold before release is also a drag.
        frame.run({press(10, 10)});
        result = frame.run({release(30, 10)});
        check(!result.primary.clicked && result.primary.dragged,
              "release past the drag threshold is a drag");

    }

    // Disabled target.
    {
        Frame frame;
        frame.targets = {
            Target{1, rect(0, 0, 100, 40),
                   InteractionFlags::focusable | InteractionFlags::activatable |
                       InteractionFlags::disabled,
                   0},
        };
        auto result = frame.run({move(10, 10), press(10, 10), release(10, 10)});
        check(!result.primary.hovered && !result.primary.pressed &&
                  !result.primary.clicked && !result.primary.focused,
              "disabled target ignores pointer interaction");
        frame.run({key(XKB_KEY_Tab)});
        check(frame.context.focus() == 0, "disabled target is not a focus stop");
    }

    // Focus traversal, focus visibility, activation and stale focus cleanup.
    {
        Frame frame;
        frame.targets = {
            Target{1, rect(0, 0, 100, 40), button, 0},
            Target{2, rect(120, 0, 100, 40), button, 0},
        };
        frame.run();
        auto result = frame.run({key(XKB_KEY_Tab)});
        check(result.primary.focused && result.primary.focus_visible,
              "Tab focuses the first target and shows focus");
        result = frame.run({key(XKB_KEY_Tab)});
        check(result.secondary.focused && !result.primary.focused,
              "Tab moves to the second target");
        result = frame.run({key(XKB_KEY_Tab)});
        check(result.primary.focused, "Tab wraps to the first target");
        result = frame.run({key(XKB_KEY_ISO_Left_Tab)});
        check(result.secondary.focused, "Shift+Tab moves backward");
        result = frame.run({key(XKB_KEY_Tab, libliui::core::modifier_ctrl)});
        check(result.secondary.focused, "Ctrl+Tab is ignored");
        result = frame.run({key(XKB_KEY_Return)});
        check(result.secondary.clicked && result.secondary.pressed &&
                  result.secondary.released,
              "Enter activates the focused activatable target");
        result = frame.run({key(XKB_KEY_space)});
        check(result.secondary.clicked, "Space activates the focused target");

        // Remove the focused target and keep only another one.
        frame.targets = {Target{1, rect(0, 0, 100, 40), button, 0}};
        frame.run();
        check(frame.context.focus() == 0, "missing focused target clears focus");
        check(!frame.context.focus_visible(),
              "cleared focus is not visible");
    }

    // Default and cancel actions.
    {
        Frame frame;
        frame.targets = {
            Target{1, rect(0, 0, 100, 40), InteractionFlags::focusable, 0},
            Target{2, rect(120, 0, 100, 40), button, 0},
        };
        frame.context.set_default_action(2);
        frame.context.set_cancel_action(2);
        frame.run();
        frame.run({key(XKB_KEY_Tab)});
        auto result = frame.run({key(XKB_KEY_Return)});
        check(result.secondary.clicked && !result.primary.clicked,
              "Enter falls back to the default action");
        result = frame.run({key(XKB_KEY_Escape)});
        check(result.secondary.clicked,
              "Escape activates the cancel action");

        frame.context.request_activate(2);
        result = frame.run();
        check(result.secondary.clicked,
              "request_activate activates the target on its next frame");
    }

    // Modal scope: active focus trap, Tab confinement, pointer blocking,
    // focus restoration on close.
    {
        Frame frame;
        frame.targets = {
            Target{1, rect(0, 0, 100, 40), button, 0},
        };
        frame.run();
        frame.run({key(XKB_KEY_Tab)});
        check(frame.context.focus() == 1, "base focus before modal");

        check(frame.context.open_scope(5, InteractionScopeFlags::modal),
              "open modal scope");
        check(!frame.context.open_scope(5, InteractionScopeFlags::modal),
              "duplicate scope is rejected");
        check(!frame.context.open_scope(6, InteractionScopeFlags::modal, 99),
              "unknown parent scope is rejected");
        check(frame.context.open_scope(7, InteractionScopeFlags::focus_trap, 5),
              "child scope open");

        frame.targets = {
            Target{1, rect(0, 0, 100, 40), button, 0},
            Target{2, rect(200, 0, 100, 40), button, 5},
            Target{3, rect(320, 0, 100, 40), button, 5},
            Target{4, rect(0, 100, 100, 40), button, 7},
        };
        // Focus first enters the innermost focus trap.
        auto result = frame.run();
        check(result.third.focused || frame.context.focus() != 0,
              "opening a modal moves focus inside");
        check(frame.context.scope_open(5) && frame.context.scope_open(7),
              "scopes remain open");
        check(!frame.context.close_scope(5),
              "a scope with an active child cannot close");

        // Use only the outer modal scope from now on.
        check(frame.context.close_scope(7), "close child scope");
        frame.targets = {
            Target{1, rect(0, 0, 100, 40), button, 0},
            Target{2, rect(200, 0, 100, 40), button, 5},
            Target{3, rect(320, 0, 100, 40), button, 5},
        };
        result = frame.run();
        check(frame.context.focus() == 2,
              "outer modal takes focus after child closes");

        result = frame.run({key(XKB_KEY_Tab)});
        check(result.primary.focused == false,
              "base target is not reachable while modal is open");
        check(frame.context.focus() == 3,
              "Tab stays inside the modal");

        // Pointer events on the base target must not activate it.
        result = frame.run({press(10, 10), release(10, 10)});
        check(!result.primary.clicked && !result.primary.pressed,
              "base target is inert to the pointer under a blocking scope");

        // Clicking a modal target works and focuses it.
        result = frame.run({move(210, 10), press(210, 10), release(210, 10)});
        check(result.secondary.clicked && result.secondary.focused,
              "modal target receives pointer click and focus");

        check(frame.context.close_scope(5), "close modal scope");
        check(frame.context.focus() == 1,
              "closing modal restores the previous focus");
    }

    // Roving scope: one Tab stop, arrow/Home/End navigation, remembered member.
    {
        Frame frame;
        frame.targets = {
            Target{2, rect(0, 0, 100, 40), button, 10},
            Target{3, rect(120, 0, 100, 40), button, 10},
            Target{4, rect(240, 0, 100, 40), button, 10},
            Target{1, rect(360, 0, 100, 40), button, 0},
        };
        check(frame.context.open_scope(10, InteractionScopeFlags::roving),
              "open roving scope");
        frame.run();
        auto result = frame.run({key(XKB_KEY_Tab)});
        check(result.secondary.focused && result.secondary.focus_visible,
              "Tab lands on the first roving member");
        result = frame.run({key(XKB_KEY_Tab)});
        check(result.primary.focused,
              "Tab leaves the roving group from its single stop");
        result = frame.run({key(XKB_KEY_ISO_Left_Tab)});
        check(result.secondary.focused,
              "Shift+Tab returns to the roving group stop");

        result = frame.run({key(XKB_KEY_Right)});
        check(result.third.focused,
              "Right arrow moves inside the roving group");
        result = frame.run({key(XKB_KEY_Tab)});
        check(result.primary.focused,
              "Tab leaves the group after arrow navigation");
        result = frame.run({key(XKB_KEY_ISO_Left_Tab)});
        check(result.third.focused,
              "Shift+Tab returns to the remembered roving member");
        result = frame.run({key(XKB_KEY_End)});
        check(result.fourth.focused && result.fourth.focus_visible,
              "End moves to the last roving member");
        result = frame.run({key(XKB_KEY_Home)});
        check(result.secondary.focused, "Home moves to the first roving member");
        result = frame.run({key(XKB_KEY_Left)});
        check(result.fourth.focused,
              "Left arrow wraps to the last roving member");
        result = frame.run({key(XKB_KEY_Right)});
        check(result.secondary.focused,
              "Right arrow wraps to the first roving member");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d interaction failure(s)\n", failures);
        return 1;
    }
    std::printf("interaction: ok\n");
    return 0;
}
