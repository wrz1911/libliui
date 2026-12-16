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

    check(!click(0.0, 10.0f, 10.0f).double_clicked, "first click is not double");
    check(click(0.2, 12.0f, 11.0f).double_clicked, "second nearby click in time is double");
    check(!click(1.0, 10.0f, 10.0f).double_clicked, "late click is not double");
    check(!click(1.1, 200.0f, 10.0f).double_clicked, "distant click is not double");
    check(!click(1.2, 10.0f, 10.0f, BTN_RIGHT).double_clicked, "right button is not auto-double");
    check(click(3.0, 10.0f, 10.0f, BTN_LEFT, true).double_clicked,
          "platform-supplied double click is preserved");

    if (failures != 0) {
        return 1;
    }
    std::printf("UI input state test passed\n");
    return 0;
}
