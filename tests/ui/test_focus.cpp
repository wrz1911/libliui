#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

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
    check(ui.focus_visible() && ui.focus_visible(1) && !ui.focus_visible(2),
          "keyboard focus exposes focus-visible state");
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
    check(!ui.focus_visible() && !ui.focus_visible(1), "pointer focus hides focus-visible state");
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
    check(ui.focus_visible(2), "modal close restores focus-visible state");
    register_stops();
    ui.end();

    Ui slider_ui;
    FrameInput slider_input;
    const Rect slider_rect{0, 0, 200, 30};
    float slider_value = 0.5f;
    auto slider_frame = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        slider_ui.begin(painter, theme, 400.0f, 300.0f, now, slider_input);
        (void)slider_ui.slider(5, slider_rect, slider_value);
        slider_ui.end();
    };
    slider_input = FrameInput{};
    slider_frame(0.0);
    slider_input = FrameInput{};
    slider_input.keys.push_back(key(XKB_KEY_Tab));
    slider_frame(0.1);
    check(slider_ui.focus == 5, "tab reaches slider");
    slider_input = FrameInput{};
    slider_input.keys.push_back(key(XKB_KEY_Right));
    slider_frame(0.2);
    check(near(slider_value, 0.55f), "right adjusts focused slider");
    check(slider_input.keys.empty(), "slider consumes its arrow key");
    slider_input = FrameInput{};
    slider_input.keys.push_back(key(XKB_KEY_Left, libliui::wl::mod_shift));
    slider_frame(0.3);
    check(near(slider_value, 0.54f), "shift-left takes a fine step");
    slider_input = FrameInput{};
    slider_input.keys.push_back(key(XKB_KEY_Home));
    slider_frame(0.4);
    check(slider_value == 0.0f, "home sets slider to zero");
    slider_input = FrameInput{};
    slider_input.keys.push_back(key(XKB_KEY_End));
    slider_frame(0.5);
    check(slider_value == 1.0f, "end sets slider to one");

    Ui scroll_ui;
    FrameInput scroll_input;
    auto scroll_frame_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        scroll_ui.begin(painter, theme, 400.0f, 300.0f, now, scroll_input);
    };
    scroll_frame_begin(0.0);
    (void)scroll_ui.begin_scroll(7, Rect{0, 0, 200, 100}, 300.0f);
    (void)scroll_ui.interact(10, Rect{0, 0, 100, 30}, true, true);
    (void)scroll_ui.interact(11, Rect{0, 200, 100, 30}, true, true);
    scroll_ui.end_scroll();
    scroll_ui.end();

    scroll_input = FrameInput{};
    scroll_input.keys.push_back(key(XKB_KEY_Tab));
    scroll_frame_begin(0.1);
    check(scroll_ui.focus == 10, "tab focuses first scroll content");
    (void)scroll_ui.begin_scroll(7, Rect{0, 0, 200, 100}, 300.0f);
    (void)scroll_ui.interact(10, Rect{0, 0, 100, 30}, true, true);
    (void)scroll_ui.interact(11, Rect{0, 200, 100, 30}, true, true);
    scroll_ui.end_scroll();
    scroll_ui.end();

    scroll_input = FrameInput{};
    scroll_input.keys.push_back(key(XKB_KEY_Tab));
    scroll_frame_begin(0.2);
    check(scroll_ui.focus == 11, "tab reaches offscreen scroll content");
    check(near(scroll_ui.scroll_offset(7), 130.0f), "focused scroll content scrolls into view");
    (void)scroll_ui.begin_scroll(7, Rect{0, 0, 200, 100}, 300.0f);
    scroll_ui.end_scroll();
    scroll_ui.end();

    Ui nested_ui;
    FrameInput nested_input;
    auto nested_frame_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        nested_ui.begin(painter, theme, 400.0f, 300.0f, now, nested_input);
    };
    auto nested_content = [&] {
        (void)nested_ui.begin_scroll(21, Rect{0, 0, 200, 100}, 600.0f);
        (void)nested_ui.interact(30, Rect{0, 0, 100, 30}, true, true);
        (void)nested_ui.begin_scroll(22, Rect{0, 200, 200, 100}, 330.0f);
        (void)nested_ui.interact(31, Rect{0, 480, 100, 30}, true, true);
        nested_ui.end_scroll();
        nested_ui.end_scroll();
    };

    nested_input = FrameInput{};
    nested_frame_begin(0.0);
    nested_content();
    nested_ui.end();

    nested_input = FrameInput{};
    nested_input.keys.push_back(key(XKB_KEY_Tab));
    nested_frame_begin(0.1);
    check(nested_ui.focus == 30, "tab focuses outer scroll content");
    nested_content();
    nested_ui.end();

    nested_input = FrameInput{};
    nested_input.keys.push_back(key(XKB_KEY_Tab));
    nested_frame_begin(0.2);
    check(nested_ui.focus == 31, "tab reaches inner nested scroll content");
    check(near(nested_ui.scroll_offset(22), 210.0f), "inner scroll moves focus into its view");
    check(near(nested_ui.scroll_offset(21), 200.0f), "outer scroll also moves nested content into view");
    nested_content();
    nested_ui.end();

    Ui cleanup_ui;
    FrameInput cleanup_input;
    auto cleanup_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        cleanup_ui.begin(painter, theme, 400.0f, 300.0f, now, cleanup_input);
    };
    cleanup_input = FrameInput{};
    cleanup_begin(0.0);
    (void)cleanup_ui.interact(40, Rect{0, 0, 100, 30}, true, true);
    cleanup_ui.end();
    cleanup_input = FrameInput{};
    cleanup_input.keys.push_back(key(XKB_KEY_Tab));
    cleanup_begin(0.1);
    check(cleanup_ui.focus == 40, "focus reaches a registered stop");
    (void)cleanup_ui.interact(40, Rect{0, 0, 100, 30}, true, true);
    cleanup_ui.end();
    cleanup_input = FrameInput{};
    cleanup_begin(0.2);
    (void)cleanup_ui.interact(41, Rect{0, 0, 100, 30}, true, true);
    cleanup_ui.end();
    check(cleanup_ui.focus == 0 && !cleanup_ui.focus_visible(),
          "focus is cleared when the focused stop disappears");

    Ui tabs_ui;
    FrameInput tabs_input;
    constexpr std::array<std::string_view, 3> tabs_labels{"One", "Two", "Three"};
    int tabs_selected = 0;
    const Rect tabs_rect{0, 0, 360, 30};
    const Rect tabs_button{0, 40, 80, 30};
    auto tabs_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        tabs_ui.begin(painter, theme, 400.0f, 300.0f, now, tabs_input);
    };
    auto tabs_draw = [&] {
        (void)tabs_ui.tabs(50, tabs_rect, tabs_labels, tabs_selected);
        (void)tabs_ui.interact(60, tabs_button, true, true);
    };
    tabs_input = FrameInput{};
    tabs_begin(0.0);
    tabs_draw();
    tabs_ui.end();
    tabs_input = FrameInput{};
    tabs_input.keys.push_back(key(XKB_KEY_Tab));
    tabs_begin(0.1);
    check(tabs_ui.focus == sub_id(50, 0x100), "tablist is one tab stop");
    tabs_draw();
    tabs_ui.end();
    tabs_input = FrameInput{};
    tabs_input.keys.push_back(key(XKB_KEY_Right));
    tabs_begin(0.2);
    tabs_draw();
    check(tabs_selected == 1, "arrow moves tablist selection");
    check(tabs_ui.focus == sub_id(50, 0x101), "arrow moves tablist focus");
    check(tabs_input.keys.empty(), "tablist consumes arrow key");
    tabs_ui.end();
    tabs_input = FrameInput{};
    tabs_input.keys.push_back(key(XKB_KEY_Tab));
    tabs_begin(0.3);
    check(tabs_ui.focus == 60, "tab leaves tablist after one stop");
    tabs_draw();
    tabs_ui.end();

    Ui segments_ui;
    FrameInput segments_input;
    constexpr std::array<std::string_view, 3> segment_labels{"One", "Two", "Three"};
    int segment_selected = 0;
    const Rect segments_rect{0, 0, 300, 30};
    const Rect segments_button{0, 40, 80, 30};
    auto segments_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        segments_ui.begin(painter, theme, 400.0f, 300.0f, now, segments_input);
    };
    auto segments_draw = [&] {
        (void)segments_ui.segmented(70, segments_rect, segment_labels, segment_selected);
        (void)segments_ui.interact(71, segments_button, true, true);
    };
    segments_input = FrameInput{};
    segments_begin(0.0);
    segments_draw();
    segments_ui.end();
    segments_input = FrameInput{};
    segments_input.keys.push_back(key(XKB_KEY_Tab));
    segments_begin(0.1);
    check(segments_ui.focus == sub_id(70, 0x100), "segmented group is one tab stop");
    segments_draw();
    segments_ui.end();
    segments_input = FrameInput{};
    segments_input.keys.push_back(key(XKB_KEY_Right));
    segments_begin(0.2);
    segments_draw();
    check(segment_selected == 1, "arrow moves segmented selection");
    check(segments_ui.focus == sub_id(70, 0x101), "arrow moves segmented focus");
    segments_ui.end();
    segments_input = FrameInput{};
    segments_input.keys.push_back(key(XKB_KEY_Tab));
    segments_begin(0.3);
    check(segments_ui.focus == 71, "tab leaves segmented group after one stop");
    segments_draw();
    segments_ui.end();
    segments_input = FrameInput{};
    segments_input.inside = true;
    segments_input.x = 250.0f;
    segments_input.y = 15.0f;
    segments_input.actions.push_back(PointerAction{
        .x = 250.0f, .y = 15.0f, .button = BTN_LEFT, .press = true,
    });
    segments_input.actions.push_back(PointerAction{
        .x = 250.0f, .y = 15.0f, .button = BTN_LEFT, .press = false,
    });
    segments_begin(0.4);
    segments_draw();
    check(segment_selected == 2, "pointer click selects a segment");
    check(segments_ui.focus == sub_id(70, 0x102), "pointer click focuses the clicked segment");
    segments_ui.end();
    check(segments_ui.focus == sub_id(70, 0x102),
          "pointer-focused segment survives stale-focus cleanup");

    Ui defaults_ui;
    FrameInput defaults_input;
    const Rect normal_button{0, 0, 80, 30};
    const Rect default_button{100, 0, 80, 30};
    const Rect cancel_button{200, 0, 80, 30};
    defaults_ui.default_button = 2;
    defaults_ui.cancel_button = 3;
    bool normal_clicked = false;
    bool default_clicked = false;
    bool cancel_clicked = false;
    auto defaults_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        defaults_ui.begin(painter, theme, 400.0f, 300.0f, now, defaults_input);
    };
    auto defaults_draw = [&] {
        normal_clicked = defaults_ui.interact(1, normal_button, true, true).clicked;
        default_clicked = defaults_ui.interact(2, default_button, true, true).clicked;
        cancel_clicked = defaults_ui.interact(3, cancel_button, true, true).clicked;
    };
    defaults_input = FrameInput{};
    defaults_begin(0.0);
    defaults_draw();
    defaults_ui.end();
    defaults_input = FrameInput{};
    defaults_input.keys.push_back(key(XKB_KEY_Tab));
    defaults_begin(0.1);
    check(defaults_ui.focus == 1, "tab reaches normal button");
    defaults_draw();
    defaults_ui.end();
    defaults_input = FrameInput{};
    defaults_input.keys.push_back(key(XKB_KEY_Return));
    defaults_begin(0.2);
    defaults_draw();
    check(normal_clicked && !default_clicked && !cancel_clicked,
          "focused activatable button takes Enter before default");
    defaults_ui.end();
    defaults_ui.focus = 0;
    defaults_input = FrameInput{};
    defaults_input.keys.push_back(key(XKB_KEY_Return));
    defaults_begin(0.3);
    defaults_draw();
    check(default_clicked && !normal_clicked && !cancel_clicked,
          "Enter activates the default button without focus");
    defaults_ui.end();
    defaults_input = FrameInput{};
    defaults_input.keys.push_back(key(XKB_KEY_Escape));
    defaults_begin(0.4);
    defaults_draw();
    check(cancel_clicked && !normal_clicked && !default_clicked,
          "Escape activates the cancel button without focus");
    defaults_ui.end();

    Ui typing_ui;
    FrameInput typing_input;
    std::string typing_text = "name";
    bool typing_submitted = false;
    bool typing_default_clicked = false;
    typing_ui.default_button = 2;
    auto typing_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        typing_ui.begin(painter, theme, 400.0f, 300.0f, now, typing_input);
    };
    auto typing_draw = [&] {
        typing_submitted =
            typing_ui.text_box(10, Rect{0, 0, 200, 40}, typing_text, "Type");
        typing_default_clicked = typing_ui.interact(2, Rect{0, 50, 80, 30}, true, true).clicked;
    };
    typing_input = FrameInput{};
    typing_begin(0.0);
    typing_draw();
    typing_ui.end();
    typing_input = FrameInput{};
    typing_input.keys.push_back(key(XKB_KEY_Tab));
    typing_begin(0.1);
    typing_draw();
    check(typing_ui.focus == 10, "tab reaches text box");
    typing_ui.end();
    typing_input = FrameInput{};
    typing_input.keys.push_back(key(XKB_KEY_Return));
    typing_begin(0.2);
    typing_draw();
    check(typing_submitted && !typing_default_clicked,
          "text box consumes Enter before default button");
    typing_ui.end();

    // FrameInput carries raw key events. Editing actions happen on press;
    // a release must not delete or submit a second time.
    Ui release_ui;
    FrameInput release_input;
    std::string release_text;
    bool release_submitted = false;
    auto release_frame = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        release_ui.begin(painter, theme, 400.0f, 300.0f, now, release_input);
        release_submitted = release_ui.text_box(
            20, Rect{0, 0, 200, 40}, release_text, "Type");
        release_ui.end();
    };
    release_input = FrameInput{};
    release_frame(0.0);
    release_input = FrameInput{};
    release_input.keys.push_back(key(XKB_KEY_Tab));
    release_frame(0.1);
    check(release_ui.focus == 20, "key release test focuses text box");
    release_input = FrameInput{};
    release_input.commit = "abc";
    release_frame(0.2);
    check(release_text == "abc", "key release test text setup");
    release_input = FrameInput{};
    release_input.keys.push_back(
        libliui::wl::KeyEvent{.keysym = XKB_KEY_BackSpace, .pressed = true});
    release_frame(0.3);
    check(release_text == "ab", "backspace press removes one grapheme");
    release_input = FrameInput{};
    release_input.keys.push_back(
        libliui::wl::KeyEvent{.keysym = XKB_KEY_BackSpace, .pressed = false});
    release_frame(0.4);
    check(release_text == "ab", "backspace release does not edit again");
    release_input = FrameInput{};
    release_input.keys.push_back(
        libliui::wl::KeyEvent{.keysym = XKB_KEY_Return, .pressed = true});
    release_frame(0.5);
    check(release_submitted, "Enter press submits");
    release_input = FrameInput{};
    release_input.keys.push_back(
        libliui::wl::KeyEvent{.keysym = XKB_KEY_Return, .pressed = false});
    release_frame(0.6);
    check(!release_submitted, "Enter release does not submit again");

    Ui floating_ui;
    FrameInput floating_input;
    Rect placed_popover{};
    bool popover_seen = false;
    painter.begin(1.0f, 0.0f, 0.0f);
    floating_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, floating_input);
    floating_ui.set_popover(
        Rect{180, 260, 40, 30}, Size{100, 60},
        [&](Ui &, Rect r) {
            placed_popover = r;
            popover_seen = true;
        });
    floating_ui.end();
    check(popover_seen && near(placed_popover.x, 150.0f) &&
              near(placed_popover.y, 192.0f) && near(placed_popover.w, 100.0f) &&
              near(placed_popover.h, 60.0f),
          "anchor popover uses viewport placement");

    Ui ring_ui;
    FrameInput ring_input;
    painter.begin(1.0f, 0.0f, 0.0f);
    ring_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, ring_input);
    ring_ui.interact(81, Rect{100, 100, 80, 40}, true, true);
    ring_ui.end();
    ring_input.keys.push_back(key(XKB_KEY_Tab));
    painter.begin(1.0f, 0.0f, 0.0f);
    ring_ui.begin(painter, theme, 400.0f, 300.0f, 0.1, ring_input);
    ring_ui.push_clip(Rect{0, 0, 120, 120});
    ring_ui.interact(81, Rect{100, 100, 80, 40}, true, true);
    ring_ui.pop_clip();
    ring_ui.end();
    bool ring_found = false;
    bool ring_clipped = false;
    for (const auto &prim : painter.prims()) {
        if (prim.params[0] > 0.0f) {
            ring_found = true;
            ring_clipped = near(prim.clip[0], 0.0f) && near(prim.clip[1], 0.0f) &&
                           near(prim.clip[2], 120.0f) && near(prim.clip[3], 120.0f);
        }
    }
    check(ring_found && ring_clipped, "partially clipped focus ring uses the control clip");

    Ui trap_ui;
    FrameInput trap_input;
    bool trap_base_clicked = false;
    bool trap_popup_a = false;
    bool trap_popup_b = false;
    auto trap_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        trap_ui.begin(painter, theme, 400.0f, 300.0f, now, trap_input);
    };
    auto trap_draw_base = [&] {
        trap_base_clicked = trap_ui.interact(21, Rect{0, 0, 80, 30}, true, true).clicked;
    };
    auto trap_popover = [&] {
        trap_ui.set_popover(
            Rect{100, 0, 200, 100},
            [&](Ui &u, Rect) {
                trap_popup_a = u.interact(22, Rect{110, 10, 60, 20}, true, true).clicked;
                trap_popup_b = u.interact(23, Rect{180, 10, 60, 20}, true, true).clicked;
            },
            true, true);
    };
    trap_input = FrameInput{};
    trap_begin(0.0);
    trap_draw_base();
    trap_ui.end();
    trap_input = FrameInput{};
    trap_input.keys.push_back(key(XKB_KEY_Tab));
    trap_begin(0.1);
    trap_draw_base();
    check(trap_ui.focus == 21, "popover trap base focus");
    trap_ui.end();
    trap_input = FrameInput{};
    trap_begin(0.2);
    trap_draw_base();
    trap_popover();
    trap_ui.end();
    check(trap_ui.focus == 22, "focus trap moves into popover");
    trap_input = FrameInput{};
    trap_input.keys.push_back(key(XKB_KEY_Tab));
    trap_begin(0.3);
    trap_draw_base();
    trap_popover();
    trap_ui.end();
    check(trap_ui.focus == 23, "focus trap tabs within popover");
    trap_input = FrameInput{};
    trap_input.keys.push_back(key(XKB_KEY_Tab));
    trap_begin(0.4);
    trap_draw_base();
    trap_popover();
    trap_ui.end();
    check(trap_ui.focus == 22, "focus trap wraps within popover");
    trap_input = FrameInput{};
    trap_input.keys.push_back(key(XKB_KEY_Return));
    trap_begin(0.5);
    trap_draw_base();
    trap_popover();
    trap_ui.end();
    check(trap_popup_a && !trap_popup_b && !trap_base_clicked,
          "focus trap activates the popover control");
    trap_input = FrameInput{};
    trap_begin(0.6);
    trap_draw_base();
    trap_ui.end();
    check(trap_ui.focus == 21, "closing a popover restores previous focus");

    Ui menu_ui;
    FrameInput menu_input;
    auto menu_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_ui.begin(painter, theme, 400.0f, 300.0f, now, menu_input);
    };
    auto menu_draw_base = [&] {
        (void)menu_ui.interact(31, Rect{0, 0, 80, 30}, true, true);
    };
    menu_input = FrameInput{};
    menu_begin(0.0);
    menu_draw_base();
    menu_ui.end();
    menu_input = FrameInput{};
    menu_input.keys.push_back(key(XKB_KEY_Tab));
    menu_begin(0.1);
    menu_draw_base();
    check(menu_ui.focus == 31, "menu test base focus");
    menu_ui.end();
    menu_input = FrameInput{};
    menu_begin(0.2);
    menu_draw_base();
    std::vector<MenuItem> menu_items;
    menu_items.push_back(MenuItem{.label = "One", .action = [] {}});
    menu_ui.open_menu(100.0f, 100.0f, std::move(menu_items));
    menu_ui.end();
    check(menu_ui.menu_open(), "menu opens");
    menu_ui.focus = 0;
    menu_input = FrameInput{};
    menu_input.keys.push_back(key(XKB_KEY_Escape));
    menu_begin(0.3);
    menu_draw_base();
    menu_ui.end();
    check(!menu_ui.menu_open() && menu_ui.focus == 31 && menu_ui.focus_visible(31),
          "closing a menu restores focus and focus-visible");

    Ui menu_nav_ui;
    FrameInput menu_nav_input;
    bool menu_nav_chosen = false;
    bool menu_nav_disabled_action = false;
    auto menu_nav_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_nav_ui.begin(painter, theme, 400.0f, 300.0f, now, menu_nav_input);
    };
    auto menu_nav_base = [&] {
        (void)menu_nav_ui.interact(41, Rect{0, 0, 80, 30}, true, true);
    };
    auto menu_nav_frame = [&](double now, std::uint32_t keysym = 0) {
        menu_nav_input = FrameInput{};
        if (keysym != 0) {
            menu_nav_input.keys.push_back(key(keysym));
        }
        menu_nav_begin(now);
        menu_nav_base();
        menu_nav_ui.end();
    };
    menu_nav_frame(0.0);
    menu_nav_input = FrameInput{};
    menu_nav_begin(0.1);
    menu_nav_base();
    const Id menu_nav_first = menu_nav_ui.id(0x6d656e75ull);
    const Id menu_nav_disabled = menu_nav_ui.id(0x6d656e75ull + 1);
    const Id menu_nav_last = menu_nav_ui.id(0x6d656e75ull + 3);
    std::vector<MenuItem> menu_nav_items;
    menu_nav_items.push_back(MenuItem{.label = "One", .action = [] {}});
    menu_nav_items.push_back(MenuItem{.label = "Disabled",
                                      .action = [&menu_nav_disabled_action] {
                                          menu_nav_disabled_action = true;
                                      },
                                      .disabled = true});
    menu_nav_items.push_back(MenuItem{.label = "Section"});
    menu_nav_items.push_back(MenuItem{.label = "Three", .action = [&menu_nav_chosen] {
                                          menu_nav_chosen = true;
                                      }});
    menu_nav_ui.open_menu(100.0f, 100.0f, std::move(menu_nav_items));
    menu_nav_ui.end();
    check(menu_nav_ui.menu_open(), "menu navigation setup opens");
    check(menu_nav_ui.focus == menu_nav_first,
          "menu open focuses first item");
    menu_nav_frame(0.2, XKB_KEY_Down);
    check(menu_nav_ui.focus == menu_nav_disabled,
          "menu Down reaches disabled focusable item");
    menu_nav_frame(0.3, XKB_KEY_Return);
    check(!menu_nav_disabled_action && menu_nav_ui.menu_open(),
          "menu Enter cannot activate disabled item");
    menu_nav_frame(0.4, XKB_KEY_Down);
    check(menu_nav_ui.focus == menu_nav_last,
          "menu Down skips label-only item");
    menu_nav_frame(0.5, XKB_KEY_Up);
    check(menu_nav_ui.focus == menu_nav_disabled,
          "menu Up returns to disabled focusable item");
    menu_nav_frame(0.6, XKB_KEY_Up);
    check(menu_nav_ui.focus == menu_nav_first, "menu Up returns to first item");
    menu_nav_frame(0.7, XKB_KEY_End);
    check(menu_nav_ui.focus == menu_nav_last, "menu End focuses last item");
    menu_nav_frame(0.8, XKB_KEY_Home);
    check(menu_nav_ui.focus == menu_nav_first, "menu Home focuses first item");
    menu_nav_frame(0.9, XKB_KEY_Down);
    menu_nav_frame(1.0, XKB_KEY_Down);
    check(menu_nav_ui.focus == menu_nav_last, "menu navigation returns to last item");
    menu_nav_frame(1.1, XKB_KEY_Return);
    check(menu_nav_chosen && !menu_nav_ui.menu_open(),
          "menu Enter activates enabled item");

    Ui menu_sub_ui;
    FrameInput menu_sub_input;
    bool menu_sub_one = false;
    bool menu_sub_alpha = false;
    bool menu_sub_disabled = false;
    bool menu_sub_deep = false;
    auto menu_sub_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_sub_ui.begin(painter, theme, 400.0f, 300.0f, now, menu_sub_input);
    };
    auto menu_sub_base = [&] {
        (void)menu_sub_ui.interact(42, Rect{0, 0, 80, 30}, true, true);
    };
    auto menu_sub_frame = [&](double now, std::uint32_t keysym = 0) {
        menu_sub_input = FrameInput{};
        if (keysym != 0) {
            menu_sub_input.keys.push_back(key(keysym));
        }
        menu_sub_begin(now);
        menu_sub_base();
        menu_sub_ui.end();
    };
    menu_sub_frame(0.0);
    menu_sub_input = FrameInput{};
    menu_sub_begin(0.1);
    menu_sub_base();
    std::vector<MenuItem> menu_sub_more;
    menu_sub_more.push_back(MenuItem{.label = "Alpha", .action = [&] {
        menu_sub_alpha = true;
    }});
    menu_sub_more.push_back(MenuItem{.label = "Disabled",
                                     .action = [&] { menu_sub_disabled = true; },
                                     .disabled = true});
    std::vector<MenuItem> menu_sub_deep_items;
    menu_sub_deep_items.push_back(MenuItem{.label = "Deep", .action = [&] {
        menu_sub_deep = true;
    }});
    menu_sub_more.push_back(
        MenuItem{.label = "Nested", .children = std::move(menu_sub_deep_items)});
    std::vector<MenuItem> menu_sub_items;
    menu_sub_items.push_back(MenuItem{.label = "One",
                                      .action = [&] { menu_sub_one = true; }});
    menu_sub_items.push_back(
        MenuItem{.label = "More", .children = std::move(menu_sub_more)});
    menu_sub_ui.open_menu(100.0f, 100.0f, std::move(menu_sub_items));
    menu_sub_ui.end();
    const Id menu_sub_one_id = menu_sub_ui.id(0x6d656e75ull);
    const Id menu_sub_more_id = menu_sub_ui.id(0x6d656e75ull + 1);
    const Id menu_sub_disabled_id = sub_id(menu_sub_more_id, 1);
    const Id menu_sub_alpha_id = sub_id(menu_sub_more_id, 0);
    const Id menu_sub_nested_id = sub_id(menu_sub_more_id, 2);
    const Id menu_sub_deep_id = sub_id(menu_sub_nested_id, 0);
    check(menu_sub_ui.menu_open() && menu_sub_ui.focus == menu_sub_one_id,
          "nested menu opens and focuses its first root item");
    menu_sub_frame(0.2, XKB_KEY_Right);
    check(menu_sub_ui.focus == menu_sub_one_id,
          "Right on a leaf menu item does not open a submenu");
    menu_sub_frame(0.3, XKB_KEY_Down);
    check(menu_sub_ui.focus == menu_sub_more_id, "menu Down reaches a submenu parent");
    menu_sub_frame(0.4, XKB_KEY_Right);
    check(menu_sub_ui.focus == menu_sub_alpha_id,
          "Right opens a submenu and focuses its first item");
    menu_sub_frame(0.5, XKB_KEY_Down);
    check(menu_sub_ui.focus == menu_sub_disabled_id,
          "Down inside a submenu reaches its disabled item");
    menu_sub_frame(0.6, XKB_KEY_Return);
    check(!menu_sub_disabled && menu_sub_ui.menu_open(),
          "Enter on a disabled submenu item does nothing");
    menu_sub_frame(0.7, XKB_KEY_Down);
    check(menu_sub_ui.focus == menu_sub_nested_id,
          "Down inside a submenu reaches a nested submenu parent");
    menu_sub_frame(0.8, XKB_KEY_Right);
    check(menu_sub_ui.focus == menu_sub_deep_id,
          "Right opens a second-level submenu");
    menu_sub_frame(0.9, XKB_KEY_Left);
    check(menu_sub_ui.focus == menu_sub_nested_id && menu_sub_ui.menu_open(),
          "Left closes the deepest submenu and focuses its parent");
    menu_sub_frame(1.0, XKB_KEY_Left);
    check(menu_sub_ui.focus == menu_sub_more_id,
          "a second Left closes the parent submenu");
    menu_sub_frame(1.1, XKB_KEY_Right);
    check(menu_sub_ui.focus == menu_sub_alpha_id,
          "a submenu can be reopened after Left");
    menu_sub_input = FrameInput{};
    menu_sub_input.keys.push_back(
        libliui::wl::KeyEvent{.keysym = XKB_KEY_n, .text = "N", .pressed = true});
    menu_sub_begin(1.2);
    menu_sub_base();
    menu_sub_ui.end();
    check(menu_sub_ui.focus == menu_sub_nested_id,
          "submenu typeahead searches only the active menu level");
    menu_sub_frame(1.4, XKB_KEY_Return);
    check(menu_sub_ui.focus == menu_sub_deep_id && menu_sub_ui.menu_open(),
          "Enter opens the focused submenu");
    menu_sub_frame(1.5, XKB_KEY_Return);
    check(menu_sub_deep && !menu_sub_ui.menu_open(),
          "Enter activates a nested leaf and closes the whole menu");

    Ui menu_nested_pointer_ui;
    FrameInput menu_nested_pointer_input;
    bool menu_nested_pointer_alpha = false;
    menu_nested_pointer_ui.set_accessibility_enabled(true);
    auto menu_nested_pointer_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_nested_pointer_ui.begin(painter, theme, 400.0f, 300.0f, now,
                                     menu_nested_pointer_input);
    };
    auto menu_nested_pointer_click = [&](double now, Rect r, bool press) {
        menu_nested_pointer_input = FrameInput{};
        menu_nested_pointer_input.inside = true;
        menu_nested_pointer_input.left_down = press;
        menu_nested_pointer_input.x = r.x + r.w / 2;
        menu_nested_pointer_input.y = r.y + r.h / 2;
        menu_nested_pointer_input.actions.push_back(
            PointerAction{.x = menu_nested_pointer_input.x,
                          .y = menu_nested_pointer_input.y,
                          .button = BTN_LEFT,
                          .press = press});
        menu_nested_pointer_begin(now);
        menu_nested_pointer_ui.end();
    };
    menu_nested_pointer_begin(0.0);
    menu_nested_pointer_ui.end();
    menu_nested_pointer_input = FrameInput{};
    painter.begin(1.0f, 0.0f, 0.0f);
    menu_nested_pointer_ui.begin(painter, theme, 400.0f, 300.0f, 0.1,
                                 menu_nested_pointer_input);
    std::vector<MenuItem> pointer_more;
    pointer_more.push_back(MenuItem{.label = "Alpha", .action = [&] {
        menu_nested_pointer_alpha = true;
    }});
    std::vector<MenuItem> pointer_items;
    pointer_items.push_back(MenuItem{.label = "One", .action = [] {}});
    pointer_items.push_back(
        MenuItem{.label = "More", .children = std::move(pointer_more)});
    menu_nested_pointer_ui.open_menu(100.0f, 100.0f, std::move(pointer_items));
    menu_nested_pointer_ui.end();
    const Id pointer_more_id = menu_nested_pointer_ui.id(0x6d656e75ull + 1);
    const Id pointer_alpha_id = sub_id(pointer_more_id, 0);
    auto menu_node_rect = [&](Id id, Rect &out) {
        for (const AccessibleNode &node : menu_nested_pointer_ui.accessibility()) {
            if (node.id == id) {
                out = node.rect;
                return true;
            }
        }
        return false;
    };
    Rect pointer_more_rect;
    check(menu_node_rect(pointer_more_id, pointer_more_rect),
          "submenu parent exposes an accessible rect");
    menu_nested_pointer_click(0.2, pointer_more_rect, true);
    menu_nested_pointer_click(0.3, pointer_more_rect, false);
    check(menu_nested_pointer_ui.menu_open(),
          "pointer click opens a submenu without closing the menu");
    Rect pointer_alpha_rect;
    check(menu_node_rect(pointer_alpha_id, pointer_alpha_rect),
          "submenu exposes its child in the accessibility tree");
    menu_nested_pointer_click(0.4, pointer_alpha_rect, true);
    menu_nested_pointer_click(0.5, pointer_alpha_rect, false);
    check(menu_nested_pointer_alpha && !menu_nested_pointer_ui.menu_open(),
          "pointer click activates a submenu item and closes the menu");

    Ui menu_hover_ui;
    FrameInput menu_hover_input;
    menu_hover_ui.set_accessibility_enabled(true);
    auto menu_hover_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_hover_ui.begin(painter, theme, 400.0f, 300.0f, now,
                            menu_hover_input);
    };
    menu_hover_input = FrameInput{};
    menu_hover_begin(0.0);
    menu_hover_ui.end();
    menu_hover_input = FrameInput{};
    menu_hover_begin(0.1);
    std::vector<MenuItem> hover_more;
    hover_more.push_back(MenuItem{.label = "Alpha", .action = [] {}});
    std::vector<MenuItem> hover_items;
    hover_items.push_back(MenuItem{.label = "One", .action = [] {}});
    hover_items.push_back(
        MenuItem{.label = "More", .children = std::move(hover_more)});
    menu_hover_ui.open_menu(100.0f, 100.0f, std::move(hover_items));
    menu_hover_ui.end();
    const Id hover_more_id = menu_hover_ui.id(0x6d656e75ull + 1);
    const Id hover_alpha_id = sub_id(hover_more_id, 0);
    Rect hover_more_rect{};
    for (const AccessibleNode &node : menu_hover_ui.accessibility()) {
        if (node.id == hover_more_id) {
            hover_more_rect = node.rect;
            break;
        }
    }
    check(hover_more_rect.w > 0.0f, "hover submenu parent has a rect");
    auto menu_hover_frame = [&](double now, Rect r) {
        menu_hover_input = FrameInput{};
        menu_hover_input.inside = true;
        menu_hover_input.x = r.x + r.w / 2;
        menu_hover_input.y = r.y + r.h / 2;
        menu_hover_begin(now);
        menu_hover_ui.end();
    };
    menu_hover_frame(0.2, hover_more_rect);
    check(menu_hover_ui.focus == hover_alpha_id,
          "hovering a submenu parent opens its submenu");
    menu_hover_frame(0.3, hover_more_rect);
    check(menu_hover_ui.focus == hover_alpha_id && menu_hover_ui.menu_open(),
          "hovering an already-open submenu parent is idempotent");

    Ui menu_type_ui;
    FrameInput menu_type_input;
    auto menu_type_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_type_ui.begin(painter, theme, 400.0f, 300.0f, now, menu_type_input);
    };
    auto menu_type_frame = [&](double now, libliui::wl::KeyEvent event) {
        menu_type_input = FrameInput{};
        menu_type_input.keys.push_back(std::move(event));
        menu_type_begin(now);
        menu_type_ui.end();
    };
    menu_type_input = FrameInput{};
    menu_type_begin(0.0);
    menu_type_ui.end();
    menu_type_input = FrameInput{};
    menu_type_begin(0.1);
    const Id menu_type_alpha = menu_type_ui.id(0x6d656e75ull);
    const Id menu_type_beta = menu_type_ui.id(0x6d656e75ull + 1);
    const Id menu_type_bravo = menu_type_ui.id(0x6d656e75ull + 2);
    std::vector<MenuItem> menu_type_items;
    menu_type_items.push_back(MenuItem{.label = "Alpha", .action = [] {}});
    menu_type_items.push_back(MenuItem{.label = "Beta", .action = [] {}});
    menu_type_items.push_back(MenuItem{.label = "Bravo", .action = [] {}});
    menu_type_ui.open_menu(100.0f, 100.0f, std::move(menu_type_items));
    menu_type_ui.end();
    check(menu_type_ui.focus == menu_type_alpha,
          "menu typeahead setup focuses first item");
    auto menu_text_key = [](std::uint32_t keysym, const char *text) {
        return libliui::wl::KeyEvent{.keysym = keysym, .text = text, .pressed = true};
    };
    menu_type_frame(0.2, menu_text_key(XKB_KEY_b, "B"));
    check(menu_type_ui.focus == menu_type_beta,
          "menu typeahead matches case-insensitively");
    menu_type_frame(0.3, menu_text_key(XKB_KEY_b, "b"));
    check(menu_type_ui.focus == menu_type_bravo,
          "menu typeahead moves to next matching item");
    menu_type_frame(0.4, menu_text_key(XKB_KEY_b, "b"));
    check(menu_type_ui.focus == menu_type_beta, "menu typeahead wraps");
    menu_type_frame(0.5, menu_text_key(XKB_KEY_a, "a"));
    check(menu_type_ui.focus == menu_type_alpha, "menu typeahead wraps to first");

    Ui menu_scroll_ui;
    FrameInput menu_scroll_input;
    std::vector<MenuItem> menu_scroll_items;
    for (int i = 0; i < 20; ++i) {
        menu_scroll_items.push_back(MenuItem{.label = "Item", .action = [] {}});
    }
    auto menu_scroll_frame = [&](double now, std::uint32_t keysym = 0) {
        menu_scroll_input = FrameInput{};
        if (keysym != 0) {
            menu_scroll_input.keys.push_back(key(keysym));
        }
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_scroll_ui.begin(painter, theme, 300.0f, 100.0f, now, menu_scroll_input);
        menu_scroll_ui.end();
    };
    menu_scroll_frame(0.0);
    menu_scroll_ui.open_menu(50.0f, 50.0f, std::move(menu_scroll_items));
    {
        menu_scroll_input = FrameInput{};
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_scroll_ui.begin(painter, theme, 300.0f, 100.0f, 0.0, menu_scroll_input);
        menu_scroll_ui.end();
    }
    menu_scroll_frame(0.1, XKB_KEY_End);
    check(menu_scroll_ui.scroll_offset(menu_scroll_ui.id("menu-scroll")) > 0.0f,
          "menu End scrolls the focused item into view");
    menu_scroll_frame(0.2, XKB_KEY_Home);
    check(near(menu_scroll_ui.scroll_offset(menu_scroll_ui.id("menu-scroll")), 0.0f),
          "menu Home scrolls back to the first item");

    Ui menu_tab_ui;
    FrameInput menu_tab_input;
    auto menu_tab_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_tab_ui.begin(painter, theme, 400.0f, 300.0f, now, menu_tab_input);
    };
    auto menu_tab_base = [&] {
        (void)menu_tab_ui.interact(51, Rect{0, 0, 80, 30}, true, true);
        (void)menu_tab_ui.interact(52, Rect{100, 0, 80, 30}, true, true);
    };
    menu_tab_ui.focus = 51;
    menu_tab_input = FrameInput{};
    menu_tab_begin(0.0);
    menu_tab_base();
    menu_tab_ui.end();
    menu_tab_input = FrameInput{};
    menu_tab_begin(0.1);
    menu_tab_base();
    std::vector<MenuItem> menu_tab_items;
    menu_tab_items.push_back(MenuItem{.label = "One", .action = [] {}});
    menu_tab_ui.open_menu(100.0f, 100.0f, std::move(menu_tab_items));
    menu_tab_ui.end();
    menu_tab_input = FrameInput{};
    menu_tab_input.keys.push_back(key(XKB_KEY_Tab));
    menu_tab_begin(0.2);
    menu_tab_base();
    menu_tab_ui.end();
    check(!menu_tab_ui.menu_open() && menu_tab_ui.focus == 52 &&
              menu_tab_ui.focus_visible(52),
          "menu Tab closes the menu and moves focus out");

    Ui modal_pointer_ui;
    FrameInput modal_pointer_input;
    auto modal_pointer_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        modal_pointer_ui.begin(painter, theme, 400.0f, 300.0f, now, modal_pointer_input);
    };
    modal_pointer_input = FrameInput{};
    modal_pointer_input.inside = true;
    modal_pointer_input.left_down = true;
    modal_pointer_input.x = 20.0f;
    modal_pointer_input.y = 15.0f;
    modal_pointer_input.actions.push_back(
        PointerAction{.x = 20.0f, .y = 15.0f, .button = BTN_LEFT, .press = true});
    modal_pointer_begin(0.0);
    const auto modal_press =
        modal_pointer_ui.interact(71, Rect{0, 0, 80, 30}, true, true);
    check(modal_press.pressed && modal_pointer_ui.has_active(),
          "pointer press arms an active control");
    modal_pointer_ui.end();
    modal_pointer_ui.open_modal(100.0f, 80.0f, [](Ui &, Rect) {});
    check(!modal_pointer_ui.has_active(),
          "opening a modal cancels an active pointer press");
    modal_pointer_input = FrameInput{};
    modal_pointer_input.inside = true;
    modal_pointer_input.left_down = true;
    modal_pointer_input.x = 20.0f;
    modal_pointer_input.y = 15.0f;
    modal_pointer_begin(0.1);
    const auto modal_held =
        modal_pointer_ui.interact(71, Rect{0, 0, 80, 30}, true, true);
    check(!modal_held.held && !modal_pointer_ui.has_active(),
          "base control stays un-held under a modal");
    modal_pointer_ui.end();

    Ui menu_pointer_ui;
    FrameInput menu_pointer_input;
    auto menu_pointer_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        menu_pointer_ui.begin(painter, theme, 400.0f, 300.0f, now, menu_pointer_input);
    };
    menu_pointer_input = FrameInput{};
    menu_pointer_input.inside = true;
    menu_pointer_input.left_down = true;
    menu_pointer_input.x = 20.0f;
    menu_pointer_input.y = 15.0f;
    menu_pointer_input.actions.push_back(
        PointerAction{.x = 20.0f, .y = 15.0f, .button = BTN_LEFT, .press = true});
    menu_pointer_begin(0.0);
    const auto menu_press =
        menu_pointer_ui.interact(72, Rect{0, 0, 80, 30}, true, true);
    check(menu_press.pressed && menu_pointer_ui.has_active(),
          "menu test press arms an active control");
    menu_pointer_ui.end();
    std::vector<MenuItem> pointer_menu_items;
    pointer_menu_items.push_back(MenuItem{.label = "One", .action = [] {}});
    menu_pointer_ui.open_menu(100.0f, 100.0f, std::move(pointer_menu_items));
    check(!menu_pointer_ui.has_active(),
          "opening a menu cancels an active pointer press");
    menu_pointer_input = FrameInput{};
    menu_pointer_input.inside = true;
    menu_pointer_input.left_down = true;
    menu_pointer_input.x = 20.0f;
    menu_pointer_input.y = 15.0f;
    menu_pointer_begin(0.1);
    const auto menu_held =
        menu_pointer_ui.interact(72, Rect{0, 0, 80, 30}, true, true);
    check(!menu_held.held && !menu_pointer_ui.has_active(),
          "base control stays un-held under a menu");
    menu_pointer_ui.end();

    Ui confirm_ui;
    FrameInput confirm_input;
    bool confirmed = false;
    auto confirm_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        confirm_ui.begin(painter, theme, 400.0f, 300.0f, now, confirm_input);
    };
    confirm_ui.confirm("Title", "Detail", "Confirm", "", [&confirmed] {
        confirmed = true;
    });
    confirm_input = FrameInput{};
    confirm_begin(0.0);
    confirm_ui.end();
    const Id confirm_ok_id = confirm_ui.id("confirm-ok");
    check(confirm_ui.modal_open() && confirm_ui.focus == confirm_ok_id,
          "confirm initially focuses its default action");
    confirm_input = FrameInput{};
    confirm_input.keys.push_back(key(XKB_KEY_Return));
    confirm_begin(0.1);
    confirm_ui.end();
    check(confirmed && !confirm_ui.modal_open(),
          "confirm Enter activates the initially focused default action");

    Ui confirm_cancel_ui;
    FrameInput confirm_cancel_input;
    bool cancel_confirmed = false;
    auto confirm_cancel_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        confirm_cancel_ui.begin(painter, theme, 400.0f, 300.0f, now, confirm_cancel_input);
    };
    confirm_cancel_ui.confirm("Title", "Detail", "Confirm", "", [&cancel_confirmed] {
        cancel_confirmed = true;
    });
    confirm_cancel_input = FrameInput{};
    confirm_cancel_begin(0.0);
    confirm_cancel_ui.end();
    confirm_cancel_input = FrameInput{};
    confirm_cancel_input.keys.push_back(key(XKB_KEY_Tab, libliui::wl::mod_shift));
    confirm_cancel_begin(0.1);
    confirm_cancel_ui.end();
    check(confirm_cancel_ui.focus == confirm_cancel_ui.id("confirm-cancel"),
          "confirm Shift-Tab reaches cancel");
    confirm_cancel_input = FrameInput{};
    confirm_cancel_input.keys.push_back(key(XKB_KEY_Return));
    confirm_cancel_begin(0.2);
    confirm_cancel_ui.end();
    check(!cancel_confirmed && !confirm_cancel_ui.modal_open(),
          "confirm Enter on cancel closes without confirming");

    Ui modal_focus_ui;
    FrameInput modal_focus_input;
    Id modal_first = 0;
    auto modal_focus_begin = [&](double now) {
        painter.begin(1.0f, 0.0f, 0.0f);
        modal_focus_ui.begin(painter, theme, 400.0f, 300.0f, now, modal_focus_input);
    };
    modal_focus_ui.open_modal(300.0f, 180.0f, [&modal_first](Ui &u, Rect r) {
        modal_first = u.id("modal-first");
        (void)u.button(modal_first, {r.x, r.y, 120, 36}, "First");
    });
    modal_focus_input = FrameInput{};
    modal_focus_begin(0.0);
    modal_focus_ui.end();
    check(modal_focus_ui.focus == modal_first,
          "generic modal focuses its first body control");
    modal_focus_input = FrameInput{};
    modal_focus_input.keys.push_back(key(XKB_KEY_Tab));
    modal_focus_begin(0.1);
    modal_focus_ui.end();
    check(modal_focus_ui.focus == modal_focus_ui.id("modal-close"),
          "modal Tab cycles within modal stops");

    Ui debug_ui;
    FrameInput debug_input;
    painter.begin(1.0f, 0.0f, 0.0f);
    debug_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, debug_input);
    debug_ui.push_clip(Rect{0, 0, 60, 60});
    const std::array<Rect, 2> debug_rects{Rect{10, 10, 80, 40}, Rect{40, 20, 80, 40}};
    debug_ui.debug_layout(Rect{0, 0, 200, 150}, debug_rects, true);
    debug_ui.pop_clip();
    bool debug_clipped = true;
    for (const auto &prim : painter.prims()) {
        if (prim.clip[0] < -0.01f || prim.clip[1] < -0.01f || prim.clip[2] > 60.01f ||
            prim.clip[3] > 60.01f) {
            debug_clipped = false;
        }
    }
    check(!painter.prims().empty() && debug_clipped, "debug layout overlay respects clip");

    Ui scroll_debug_ui;
    FrameInput scroll_debug_input;
    painter.begin(1.0f, 0.0f, 0.0f);
    scroll_debug_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, scroll_debug_input);
    const Id scroll_id = 41;
    (void)scroll_debug_ui.begin_scroll(scroll_id, Rect{10, 10, 100, 40}, 200.0f);
    scroll_debug_ui.end_scroll();
    scroll_debug_ui.scroll_to(scroll_id, 80.0f);
    const size_t scroll_prims = painter.prims().size();
    scroll_debug_ui.debug_scroll();
    check(painter.prims().size() > scroll_prims, "scroll debug overlay draws");

    Ui activation_ui;
    FrameInput activation_input;
    const Rect activation_rect{0, 0, 100, 30};
    const Rect activation_rect_second{120, 0, 100, 30};
    auto activation_begin = [&] {
        painter.begin(1.0f, 0.0f, 0.0f);
        activation_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, activation_input);
    };
    activation_ui.request_activate(7);
    activation_ui.request_activate(8);
    activation_begin();
    const auto requested = activation_ui.interact(7, activation_rect, true, true);
    const auto requested_second =
        activation_ui.interact(8, activation_rect_second, true, true);
    activation_ui.end();
    check(requested.clicked && requested_second.clicked,
          "request_activate activates all matching controls");
    activation_input = FrameInput{};
    activation_begin();
    const auto repeated = activation_ui.interact(7, activation_rect, true, true);
    const auto repeated_second =
        activation_ui.interact(8, activation_rect_second, true, true);
    activation_ui.end();
    check(!repeated.clicked && !repeated_second.clicked,
          "request_activate is consumed after one frame");

    if (failures != 0) {
        return 1;
    }
    std::printf("UI focus test passed\n");
    return 0;
}
