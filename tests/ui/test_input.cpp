#include <cmath>
#include <cstdio>
#include <initializer_list>

#include <linux/input-event-codes.h>

#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/pointer_input.hpp"
#include "ui/tablet_pointer.hpp"
#include "ui/touch_pointer.hpp"
#include "ui/ui.hpp"

namespace {

using libliui::wl::TouchEvent;
using libliui::wl::PointerEvent;
using libliui::wl::TabletEvent;

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool near(float a, float b) {
    return std::abs(a - b) < 0.001f;
}

} // namespace

int main() {
    using namespace libliui::ui;

    libliui::text::Fonts fonts{};
    libliui::text::Shaper shaper{fonts};
    Painter painter{shaper, fonts};
    const Theme theme = Theme::light();
    Ui ui;
    const Rect target{0, 0, 100, 100};

    auto click = [&](double now, float x, float y, uint32_t button = BTN_LEFT,
                     bool supplied_double = false) {
        FrameInput input;
        input.inside = true;
        input.x = x;
        input.y = y;
        input.actions.push_back(PointerAction{
            .x = x,
            .y = y,
            .button = button,
            .press = true,
            .double_click = supplied_double,
        });
        painter.begin(1.0f, 0.0f, 0.0f);
        ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        Interaction result = ui.interact(1, target);
        ui.end();
        return result;
    };

    const Interaction first = click(0.0, 10.0f, 10.0f);
    check(!first.double_clicked && first.click_count == 1, "first click is single");
    const Interaction second = click(0.2, 12.0f, 11.0f);
    check(second.double_clicked && second.click_count == 2, "second nearby click in time is double");
    const Interaction third = click(0.3, 11.0f, 10.0f);
    check(third.double_clicked && third.click_count == 3, "third nearby click in time is triple");
    const Interaction fourth = click(0.4, 10.0f, 10.0f);
    check(fourth.double_clicked && fourth.click_count == 4, "fourth nearby click in time is quadruple");
    const Interaction late = click(1.0, 10.0f, 10.0f);
    check(!late.double_clicked && late.click_count == 1, "late click is not double");
    const Interaction distant = click(1.1, 90.0f, 90.0f);
    check(!distant.double_clicked && distant.click_count == 1, "distant click is not double");
    check(!click(1.2, 10.0f, 10.0f, BTN_RIGHT).double_clicked, "right button is not auto-double");
    const Interaction supplied = click(3.0, 10.0f, 10.0f, BTN_LEFT, true);
    check(supplied.double_clicked && supplied.click_count == 2,
          "platform-supplied double click is preserved");

    // Default render-state transition: first call takes the target, later
    // changes interpolate from the current value; reduced motion is instant.
    Ui transition_ui;
    const auto appearance_frame = [&](double now, float target) {
        FrameInput input;
        painter.begin(1.0f, 0.0f, 0.0f);
        transition_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        const float value = transition_ui.appearance(77, target);
        transition_ui.end();
        return value;
    };
    const float appearance_initial = appearance_frame(0.0, 0.0f);
    const float appearance_start = appearance_frame(0.0, 1.0f);
    const float appearance_mid = appearance_frame(0.0875, 1.0f);
    const float appearance_end = appearance_frame(0.175, 1.0f);
    check(near(appearance_initial, 0.0f) && near(appearance_start, 0.0f) &&
              appearance_mid > 0.0f && appearance_mid < 1.0f &&
              near(appearance_end, 1.0f),
          "appearance transitions animate from the current value and settle");

    Ui instant_ui;
    Theme instant_theme = theme;
    instant_theme.motion = 0;
    auto instant_frame = [&](float target) {
        FrameInput input;
        painter.begin(1.0f, 0.0f, 0.0f);
        instant_ui.begin(painter, instant_theme, 400.0f, 300.0f, 0.0, input);
        (void)instant_ui.appearance(78, 0.0f);
        const float value = instant_ui.appearance(78, target);
        instant_ui.end();
        return value;
    };
    check(near(instant_frame(0.0f), 0.0f) && near(instant_frame(1.0f), 1.0f),
          "reduced motion makes appearance transitions instant");

    Ui drag_ui;
    auto drag_frame = [&](double now, float x, float y, bool left_down, bool press, bool release) {
        FrameInput input;
        input.inside = true;
        input.x = x;
        input.y = y;
        input.left_down = left_down;
        if (press) {
            input.actions.push_back(PointerAction{
                .x = x, .y = y, .button = BTN_LEFT, .press = true,
            });
        }
        if (release) {
            input.actions.push_back(PointerAction{
                .x = x, .y = y, .button = BTN_LEFT, .press = false,
            });
        }
        painter.begin(1.0f, 0.0f, 0.0f);
        drag_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        Interaction result = drag_ui.interact(1, target);
        drag_ui.end();
        return result;
    };

    const Interaction drag_press = drag_frame(0.0, 10.0f, 10.0f, true, true, false);
    check(drag_press.pressed && !drag_press.dragged, "drag press starts capture");
    const Interaction drag_move = drag_frame(0.1, 100.0f, 100.0f, true, false, false);
    check(drag_move.held && drag_move.dragged, "captured pointer reports drag while held");
    const Interaction drag_release = drag_frame(0.2, 11.0f, 11.0f, false, false, true);
    check(drag_release.released && drag_release.dragged && !drag_release.clicked,
          "drag beyond threshold suppresses click even after returning");

    const Interaction small_press = drag_frame(0.3, 20.0f, 20.0f, true, true, false);
    check(small_press.pressed, "small click starts");
    const Interaction small_release = drag_frame(0.4, 22.0f, 21.0f, false, false, true);
    check(small_release.released && !small_release.dragged && small_release.clicked,
          "small movement still produces a click");

    Ui scroll_ui;
    const Rect outer_view{0, 0, 200, 100};
    const Rect inner_view{20, 20, 160, 60};
    auto scroll_frame = [&](double now, float x, float y, float delta, bool wheel) {
        FrameInput input;
        input.inside = true;
        input.x = x;
        input.y = y;
        input.scroll_y = delta;
        input.wheel = wheel;
        painter.begin(1.0f, 0.0f, 0.0f);
        scroll_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        (void)scroll_ui.begin_scroll(1, outer_view, 1000.0f);
        (void)scroll_ui.begin_scroll(2, inner_view, 80.0f);
        scroll_ui.end_scroll();
        scroll_ui.end_scroll();
        scroll_ui.end();
    };
    scroll_frame(0.0, 100.0f, 50.0f, 0.0f, false);
    scroll_frame(0.1, 100.0f, 50.0f, 20.0f, true);
    check(scroll_ui.scroll_offset(2) > 0.0f && near(scroll_ui.scroll_offset(1), 0.0f),
          "nested wheel scrolls the innermost container first");
    scroll_frame(0.2, 100.0f, 50.0f, 20.0f, true);
    check(scroll_ui.scroll_offset(1) > 0.0f, "wheel bubbles to the parent at inner edge");
    scroll_frame(0.3, 10.0f, 50.0f, 20.0f, true);
    check(scroll_ui.scroll_offset(1) > 0.0f, "wheel over outer content scrolls outer");

    Ui touch_ui;
    TouchPointer touch_pointer;
    const Rect touch_target{0, 0, 100, 100};
    auto touch_event = [](TouchEvent::Type type, std::uint32_t id, float x,
                          float y) {
        return TouchEvent{.type = type, .id = id, .x = x, .y = y};
    };
    auto touch_frame = [&](double now, std::initializer_list<TouchEvent> events) {
        for (const TouchEvent &event : events) {
            touch_pointer.on_touch(event);
        }
        FrameInput input;
        touch_pointer.apply(input);
        painter.begin(1.0f, 0.0f, 0.0f);
        touch_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        const auto result = touch_ui.interact(1, touch_target);
        touch_ui.end();
        return result;
    };

    const auto tap_down =
        touch_frame(0.0, {touch_event(TouchEvent::down, 1, 10.0f, 10.0f)});
    check(tap_down.pressed, "touch down presses the primary touch target");
    const auto tap_up =
        touch_frame(0.1, {touch_event(TouchEvent::up, 1, 10.0f, 10.0f)});
    check(tap_up.released && tap_up.clicked, "touch up clicks the primary touch target");
    const auto cancel_down =
        touch_frame(0.2, {touch_event(TouchEvent::down, 2, 10.0f, 10.0f)});
    check(cancel_down.pressed, "touch cancel test starts with a press");
    const auto cancelled =
        touch_frame(0.3, {touch_event(TouchEvent::cancel, 2, 10.0f, 10.0f)});
    check(!cancelled.released && !cancelled.clicked && !touch_ui.has_active(),
          "touch cancel drops the press without synthesizing a click");
    const auto touch_drag_down =
        touch_frame(0.4, {touch_event(TouchEvent::down, 3, 10.0f, 10.0f)});
    check(touch_drag_down.pressed, "touch drag starts with a press");
    const auto touch_drag_move =
        touch_frame(0.5, {touch_event(TouchEvent::move, 3, 100.0f, 100.0f)});
    check(touch_drag_move.held && touch_drag_move.dragged, "touch movement becomes a drag");
    const auto touch_drag_up =
        touch_frame(0.6, {touch_event(TouchEvent::up, 3, 100.0f, 100.0f)});
    check(touch_drag_up.released && touch_drag_up.dragged && !touch_drag_up.clicked,
          "touch drag release does not click");
    const auto fast_tap = touch_frame(
        0.7, {touch_event(TouchEvent::down, 4, 10.0f, 10.0f),
              touch_event(TouchEvent::up, 4, 10.0f, 10.0f)});
    check(fast_tap.pressed && fast_tap.released && fast_tap.clicked,
          "a touch down/up pair in one frame still clicks");

    Ui multi_ui;
    TouchPointer multi_touch;
    auto multi_frame = [&](double now, std::initializer_list<TouchEvent> events) {
        for (const TouchEvent &event : events) {
            multi_touch.on_touch(event);
        }
        FrameInput input;
        multi_touch.apply(input);
        painter.begin(1.0f, 0.0f, 0.0f);
        multi_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        const auto result = multi_ui.interact(1, touch_target);
        multi_ui.end();
        return result;
    };
    const auto multi_first =
        multi_frame(0.0, {touch_event(TouchEvent::down, 5, 10.0f, 10.0f)});
    check(multi_first.pressed, "second-finger test starts with a primary press");
    const auto multi_second =
        multi_frame(0.1, {touch_event(TouchEvent::down, 6, 50.0f, 50.0f)});
    check(!multi_second.clicked && !multi_ui.has_active(),
          "second finger cancels the active pointer press");

    Ui touch_scroll_ui;
    TouchPointer scroll_touch;
    const Rect touch_outer_view{0, 0, 200, 100};
    const Rect touch_inner_view{20, 20, 160, 60};
    auto touch_scroll_frame = [&](double now,
                                  std::initializer_list<TouchEvent> events) {
        for (const TouchEvent &event : events) {
            scroll_touch.on_touch(event);
        }
        FrameInput input;
        scroll_touch.apply(input);
        painter.begin(1.0f, 0.0f, 0.0f);
        touch_scroll_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        (void)touch_scroll_ui.begin_scroll(1, touch_outer_view, 1000.0f);
        (void)touch_scroll_ui.begin_scroll(2, touch_inner_view, 80.0f);
        touch_scroll_ui.end_scroll();
        touch_scroll_ui.end_scroll();
        touch_scroll_ui.end();
    };
    touch_scroll_frame(0.0, {touch_event(TouchEvent::down, 11, 80.0f, 60.0f)});
    touch_scroll_frame(0.1, {touch_event(TouchEvent::down, 12, 120.0f, 60.0f)});
    touch_scroll_frame(0.2, {touch_event(TouchEvent::move, 11, 80.0f, 30.0f),
                             touch_event(TouchEvent::move, 12, 120.0f, 30.0f)});
    check(touch_scroll_ui.scroll_offset(2) > 0.0f,
          "two-finger touch movement scrolls the deepest container");
    touch_scroll_frame(0.3, {touch_event(TouchEvent::up, 11, 80.0f, 30.0f),
                             touch_event(TouchEvent::up, 12, 120.0f, 30.0f)});
    check(touch_scroll_ui.scroll_offset(2) > 0.0f,
          "touch scroll offset survives finger release");

    Ui pointer_ui;
    PointerInput pointer_input;
    auto pointer_frame = [&](double now, std::initializer_list<PointerEvent> events) {
        for (const PointerEvent &event : events) {
            pointer_input.on_pointer(event);
        }
        FrameInput input;
        pointer_input.apply(input);
        painter.begin(1.0f, 0.0f, 0.0f);
        pointer_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        const auto result = pointer_ui.interact(1, touch_target);
        pointer_ui.end();
        return result;
    };

    const auto pointer_hover = pointer_frame(0.0, {
        PointerEvent{.type = PointerEvent::enter, .x = 10.0f, .y = 10.0f},
    });
    check(pointer_hover.hovered, "pointer enter enters hover state");
    const auto pointer_pressed = pointer_frame(0.1, {
        PointerEvent{.type = PointerEvent::press, .x = 10.0f, .y = 10.0f,
                     .button = BTN_LEFT},
    });
    check(pointer_pressed.pressed, "pointer press maps to a left press action");
    const auto pointer_dragged = pointer_frame(0.2, {
        PointerEvent{.type = PointerEvent::motion, .x = 100.0f, .y = 100.0f},
    });
    check(pointer_dragged.held && pointer_dragged.dragged,
          "pointer motion while pressed drags");
    const auto pointer_released = pointer_frame(0.3, {
        PointerEvent{.type = PointerEvent::release, .x = 100.0f, .y = 100.0f,
                     .button = BTN_LEFT},
    });
    check(pointer_released.released && pointer_released.dragged &&
              !pointer_released.clicked,
          "pointer release after a drag does not click");
    (void)pointer_frame(0.4, {
        PointerEvent{.type = PointerEvent::press, .x = 10.0f, .y = 10.0f,
                     .button = BTN_LEFT},
    });
    const auto pointer_cancelled = pointer_frame(0.5, {
        PointerEvent{.type = PointerEvent::release, .x = 10.0f, .y = 10.0f,
                     .button = BTN_LEFT, .cancelled = true},
        PointerEvent{.type = PointerEvent::leave},
    });
    check(!pointer_cancelled.released && !pointer_cancelled.clicked,
          "cancelled pointer release clears the press without clicking");
    const auto pointer_cancelled_same_frame = pointer_frame(0.6, {
        PointerEvent{.type = PointerEvent::enter, .x = 10.0f, .y = 10.0f},
        PointerEvent{.type = PointerEvent::press, .x = 10.0f, .y = 10.0f,
                     .button = BTN_LEFT},
        PointerEvent{.type = PointerEvent::release, .x = 10.0f, .y = 10.0f,
                     .button = BTN_LEFT, .cancelled = true},
    });
    check(!pointer_cancelled_same_frame.pressed &&
              !pointer_cancelled_same_frame.released &&
              !pointer_cancelled_same_frame.clicked,
          "cancelled release drops a same-frame pending press");
    const auto pointer_supplied = pointer_frame(0.7, {
        PointerEvent{.type = PointerEvent::press, .x = 10.0f, .y = 10.0f,
                     .button = BTN_LEFT, .mods = libliui::wl::mod_ctrl,
                     .click_count = 2, .double_click = true},
    });
    check(pointer_supplied.double_clicked &&
              pointer_supplied.click_count == 2 &&
              pointer_supplied.mods == libliui::wl::mod_ctrl,
          "platform-supplied pointer click/modifier fields reach UI");
    (void)pointer_frame(0.8, {
        PointerEvent{.type = PointerEvent::release, .x = 10.0f, .y = 10.0f,
                     .button = BTN_LEFT},
    });

    Ui pointer_scroll_ui;
    PointerInput pointer_scroll;
    auto pointer_scroll_frame = [&](double now, std::initializer_list<PointerEvent> events) {
        for (const PointerEvent &event : events) {
            pointer_scroll.on_pointer(event);
        }
        FrameInput input;
        pointer_scroll.apply(input);
        painter.begin(1.0f, 0.0f, 0.0f);
        pointer_scroll_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        (void)pointer_scroll_ui.begin_scroll(1, touch_target, 1000.0f);
        pointer_scroll_ui.end_scroll();
        pointer_scroll_ui.end();
    };
    pointer_scroll_frame(0.0, {
        PointerEvent{.type = PointerEvent::enter, .x = 50.0f, .y = 50.0f},
    });
    pointer_scroll_frame(0.1, {
        PointerEvent{.type = PointerEvent::scroll, .x = 50.0f, .y = 50.0f,
                     .dy = 20.0f, .wheel = true},
    });
    check(pointer_scroll_ui.scroll_offset(1) > 0.0f,
          "pointer wheel events scroll the hovered container");

    Ui tablet_ui;
    TabletPointer tablet_input;
    auto tablet_frame = [&](double now, std::initializer_list<TabletEvent> events) {
        for (const TabletEvent &event : events) {
            tablet_input.on_tablet(event);
        }
        FrameInput input;
        tablet_input.apply(input);
        painter.begin(1.0f, 0.0f, 0.0f);
        tablet_ui.begin(painter, theme, 400.0f, 300.0f, now, input);
        const auto result = tablet_ui.interact(1, touch_target);
        tablet_ui.end();
        return result;
    };
    const auto tablet_hover = tablet_frame(0.0, {
        TabletEvent{.type = TabletEvent::Type::proximity_in, .tool = 7,
                    .x = 10.0f, .y = 10.0f},
        TabletEvent{.type = TabletEvent::Type::motion, .tool = 7,
                    .x = 10.0f, .y = 10.0f},
    });
    check(tablet_hover.hovered, "tablet proximity enters hover state");
    const auto tablet_pressed = tablet_frame(0.1, {
        TabletEvent{.type = TabletEvent::Type::down, .tool = 7,
                    .x = 10.0f, .y = 10.0f},
    });
    check(tablet_pressed.pressed, "tablet tip contact presses");
    const auto tablet_dragged = tablet_frame(0.2, {
        TabletEvent{.type = TabletEvent::Type::motion, .tool = 7,
                    .x = 100.0f, .y = 100.0f},
    });
    check(tablet_dragged.held && tablet_dragged.dragged,
          "tablet motion while pressed drags");
    const auto tablet_released = tablet_frame(0.3, {
        TabletEvent{.type = TabletEvent::Type::up, .tool = 7,
                    .x = 100.0f, .y = 100.0f},
    });
    check(tablet_released.released && tablet_released.dragged &&
              !tablet_released.clicked,
          "tablet tip release after a drag does not click");
    const auto tablet_cancelled = tablet_frame(0.4, {
        TabletEvent{.type = TabletEvent::Type::down, .tool = 7,
                    .x = 10.0f, .y = 10.0f},
        TabletEvent{.type = TabletEvent::Type::proximity_out, .tool = 7},
    });
    check(!tablet_cancelled.pressed && !tablet_cancelled.released,
          "tablet proximity out cancels a pending tip press");

    FrameInput pressure_input;
    TabletPointer pressure_pointer;
    pressure_pointer.on_tablet(TabletEvent{.type = TabletEvent::Type::proximity_in,
                                           .tool = 8, .x = 20.0f, .y = 30.0f});
    pressure_pointer.on_tablet(TabletEvent{.type = TabletEvent::Type::pressure,
                                           .tool = 8, .pressure = 0.75f});
    pressure_pointer.apply(pressure_input);
    check(pressure_input.inside && near(pressure_input.x, 20.0f) &&
              near(pressure_input.y, 30.0f) &&
              near(pressure_input.pressure, 0.75f),
          "tablet pressure and hover coordinates are forwarded");

    // Idle touch/tablet adapters must not clobber the mouse state that
    // PointerInput has already placed in the frame. Without this, an idle
    // touchscreen or pen makes every mouse press read left_down=false.
    FrameInput arbitration_input;
    PointerInput arbitration_pointer;
    arbitration_pointer.on_pointer(PointerEvent{
        .type = PointerEvent::enter, .x = 40.0f, .y = 18.0f});
    arbitration_pointer.on_pointer(PointerEvent{
        .type = PointerEvent::press, .x = 40.0f, .y = 18.0f,
        .button = BTN_LEFT});
    arbitration_pointer.apply(arbitration_input);
    check(arbitration_input.left_down && arbitration_input.inside,
          "pointer press owns the frame while touch and tablet are idle");
    TouchPointer idle_touch;
    idle_touch.apply(arbitration_input);
    check(arbitration_input.left_down && arbitration_input.inside &&
              near(arbitration_input.x, 40.0f) &&
              near(arbitration_input.y, 18.0f),
          "idle touch adapter leaves mouse press and hover intact");
    TabletPointer idle_tablet;
    idle_tablet.apply(arbitration_input);
    check(arbitration_input.left_down && arbitration_input.inside &&
              near(arbitration_input.x, 40.0f) &&
              near(arbitration_input.y, 18.0f),
          "idle tablet adapter leaves mouse press and hover intact");

    // End-to-end version of the same rule: an idle touch/tablet adapter must
    // not clear Ui's active button between the press and release frames.
    Ui arbitration_ui;
    PointerInput click_pointer;
    TouchPointer click_touch;
    TabletPointer click_tablet;
    auto click_frame = [&](const PointerEvent &event) {
        click_pointer.on_pointer(event);
        FrameInput input;
        click_pointer.apply(input);
        click_touch.apply(input);
        click_tablet.apply(input);
        painter.begin(1.0f, 0.0f, 0.0f);
        arbitration_ui.begin(painter, theme, 200.0f, 100.0f, 0.0, input);
        const auto result =
            arbitration_ui.interact(1, Rect{0, 0, 100, 100}, true, true);
        arbitration_ui.end();
        return result;
    };
    click_frame(PointerEvent{
        .type = PointerEvent::enter, .x = 10.0f, .y = 10.0f});
    const auto click_press = click_frame(PointerEvent{
        .type = PointerEvent::press, .x = 10.0f, .y = 10.0f,
        .button = BTN_LEFT});
    const auto click_release = click_frame(PointerEvent{
        .type = PointerEvent::release, .x = 10.0f, .y = 10.0f,
        .button = BTN_LEFT});
    check(click_press.pressed && click_release.clicked,
          "mouse button click survives idle touch/tablet adapters");

    if (failures != 0) {
        return 1;
    }
    std::printf("UI input state test passed\n");
    return 0;
}
