#include <cstdio>

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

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
    FrameInput input;

    const Rect first{0, 0, 100, 30};
    const Rect second{120, 0, 100, 30};
    const Rect field{0, 50, 100, 30};
    auto key = [](std::uint32_t keysym, std::uint32_t mods = 0) {
        return libliui::wl::KeyEvent{.keysym = keysym, .mods = mods, .pressed = true};
    };
    auto begin = [&] {
        painter.begin(1.0f, 0.0f, 0.0f);
        ui.begin(painter, theme, 400.0f, 300.0f, 0.0, input);
    };
    auto register_stops = [&] {
        (void)ui.interact(1, first, true, true);
        (void)ui.interact(2, second, true, true);
        (void)ui.interact(3, field, true, false, false);
    };

    begin();
    register_stops();
    ui.end();
    check(ui.focus == 0, "no focus before navigation");

    input = FrameInput{};
    input.keys.push_back(key(XKB_KEY_Tab));
    begin();
    check(ui.focus == 1, "tab focuses first stop");
    check(input.keys.empty(), "tab key consumed");
    register_stops();
    ui.end();

    input = FrameInput{};
    input.keys.push_back(key(XKB_KEY_Tab));
    begin();
    check(ui.focus == 2, "tab advances focus");
    register_stops();
    ui.end();

    input = FrameInput{};
    input.keys.push_back(key(XKB_KEY_Tab, libliui::wl::mod_shift));
    begin();
    check(ui.focus == 1, "shift-tab moves focus back");
    register_stops();
    ui.end();

    input = FrameInput{};
    input.keys.push_back(key(XKB_KEY_Return));
    begin();
    check(input.keys.empty(), "activation key consumed");
    bool clicked_first = ui.interact(1, first, true, true).clicked;
    (void)ui.interact(2, second, true, true);
    (void)ui.interact(3, field, true, false, false);
    check(clicked_first, "enter activates focused control");
    ui.end();

    input = FrameInput{};
    input.keys.push_back(key(XKB_KEY_Right));
    begin();
    check(ui.focus == 2, "arrow moves focus by geometry");
    register_stops();
    ui.end();

    input = FrameInput{};
    input.keys.push_back(key(XKB_KEY_Tab));
    begin();
    check(ui.focus == 3, "tab reaches non-button focus stop");
    register_stops();
    ui.end();

    input = FrameInput{};
    input.keys.push_back(key(XKB_KEY_space));
    begin();
    check(!input.keys.empty(), "space stays for non-activatable focus");
    bool clicked_field = ui.interact(3, field, true, false, false).clicked;
    (void)ui.interact(1, first, true, true);
    (void)ui.interact(2, second, true, true);
    check(!clicked_field, "non-activatable focus does not synthesize click");
    ui.end();

    input = FrameInput{};
    input.inside = true;
    input.x = 10.0f;
    input.y = 10.0f;
    input.actions.push_back(PointerAction{
        .x = 10.0f, .y = 10.0f, .button = BTN_LEFT, .press = true,
    });
    begin();
    register_stops();
    ui.push_clip(Rect{0, 0, 50, 50});
    (void)ui.interact(4, Rect{100, 100, 100, 100}, true, true);
    ui.pop_clip();
    check(ui.focus == 1, "pointer press focuses the control");
    ui.end();

    input = FrameInput{};
    input.keys.push_back(key(XKB_KEY_Tab));
    begin();
    check(ui.focus == 2, "tab skips fully clipped focus stop");
    check(input.keys.empty(), "tab key consumed after clipped stop");
    register_stops();
    ui.end();

    input = FrameInput{};
    begin();
    ui.open_modal(100.0f, 100.0f, [](Ui &, Rect) {});
    check(ui.focus == 0, "modal open saves and clears focus");
    ui.close_modal();
    check(ui.focus == 2, "modal close restores focus");
    register_stops();
    ui.end();

    if (failures != 0) {
        return 1;
    }
    std::printf("UI focus test passed\n");
    return 0;
}
