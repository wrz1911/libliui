#include <cmath>
#include <cstdio>

#include <linux/input-event-codes.h>

#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/ui.hpp"

namespace {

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

    if (failures != 0) {
        return 1;
    }
    std::printf("UI input state test passed\n");
    return 0;
}
