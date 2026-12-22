#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "internal.hpp"
#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Cursor;
using libliui::core::DragEvent;
using libliui::core::DragEventType;
using libliui::core::DragSourceEvent;
using libliui::core::DragSourceEventType;
using libliui::core::KeyEvent;
using libliui::core::PasteEvent;
using libliui::core::PointerButton;
using libliui::core::PointerEvent;
using libliui::core::PointerEventType;
using libliui::core::PointerConstraint;
using libliui::core::PointerConstraintEvent;
using libliui::core::PointerConstraintEventType;
using libliui::core::TabletEvent;
using libliui::core::TabletEventType;
using libliui::core::TabletPadEvent;
using libliui::core::TabletPadEventType;
using libliui::core::TabletToolType;
using libliui::core::TextInputEvent;
using libliui::core::TextInputState;
using libliui::core::TouchEvent;
using libliui::core::TouchEventType;
using libliui::core::Window;

struct KeyRecord {
    std::uint32_t keysym = 0;
    std::uint32_t mods = 0;
    bool pressed = false;
    bool repeat = false;
    std::string text;
};

struct TextInputRecord {
    std::string preedit;
    std::int32_t preedit_cursor = -1;
    std::int32_t preedit_cursor_end = -1;
    std::string commit;
    std::uint32_t delete_before = 0;
    std::uint32_t delete_after = 0;
    std::uint32_t action = 0;
    std::size_t preedit_hint_count = 0;
};

struct DragRecord {
    DragEventType type = DragEventType::enter;
    float x = 0;
    float y = 0;
    std::uint32_t serial = 0;
    std::string mime;
    std::string text;
};

struct DragSourceRecord {
    DragSourceEventType type = DragSourceEventType::finished;
};

struct Captured {
    std::vector<PointerEvent> pointers;
    std::vector<TouchEvent> touches;
    std::vector<TabletEvent> tablets;
    std::vector<TabletPadEvent> tablet_pads;
    std::vector<DragRecord> drags;
    std::vector<DragSourceRecord> drag_sources;
    std::vector<PointerConstraintEventType> pointer_constraints;
    std::vector<KeyRecord> keys;
    std::vector<TextInputRecord> text_inputs;
    std::vector<std::string> languages;
    std::vector<bool> focus;
    std::vector<std::string> pastes;
};

struct InjectionContext {
    libliui_core_application *application = nullptr;
    libliui_core_window *window = nullptr;
    Application *cpp_application = nullptr;
    Window *cpp_window = nullptr;
    int text_input_result = -1;
    int cursor_valid = -1;
    int cursor_invalid_code = -1;
    int paste_requested = -1;
    int start_drag_without_press = -1;
    int pointer_constraint_result = -1;
    int touch_injection_ok = -1;
};

void LIBLIUI_CALL inject_events(void *userdata) {
    auto *context = static_cast<InjectionContext *>(userdata);
    if (context == nullptr || context->window == nullptr || context->window->native == nullptr) {
        return;
    }
    if (context->cpp_window != nullptr) {
        const auto result =
            context->cpp_window->start_drag("text/plain", "not-dragging");
        context->start_drag_without_press =
            result ? 0 : static_cast<int>(result.error().code);
        const auto constraint =
            context->cpp_window->set_pointer_constraint(
                PointerConstraint::confined);
        context->pointer_constraint_result =
            constraint ? 0 : static_cast<int>(constraint.error().code);
        if (constraint) {
            (void)context->cpp_window->set_pointer_constraint(
                PointerConstraint::none);
        }
    }
    libliui::wl::Window &window = *context->window->native;
    const float margin = static_cast<float>(window.margin());

    libliui::wl::PointerEvent enter{};
    enter.type = libliui::wl::PointerEvent::enter;
    enter.x = margin + 100.0f;
    enter.y = margin + 80.0f;
    window.on_pointer(enter);

    libliui::wl::PointerEvent press{};
    press.type = libliui::wl::PointerEvent::press;
    press.x = margin + 100.0f;
    press.y = margin + 80.0f;
    press.button = BTN_LEFT;
    press.serial = 7;
    press.time = 1234;
    window.on_pointer(press);

    libliui::wl::PointerEvent release{};
    release.type = libliui::wl::PointerEvent::release;
    release.x = margin + 100.0f;
    release.y = margin + 80.0f;
    release.button = BTN_LEFT;
    release.serial = 8;
    release.time = 1244;
    window.on_pointer(release);

    libliui::wl::PointerEvent relative{};
    relative.type = libliui::wl::PointerEvent::relative_motion;
    relative.x = margin + 180.0f;
    relative.y = margin + 95.0f;
    relative.time = 2300;
    relative.relative_x = 4.5f;
    relative.relative_y = -2.0f;
    window.on_pointer(relative);

    auto click_press = [&](std::uint32_t serial, std::uint32_t time, float x_offset) {
        auto extra_press = press;
        extra_press.serial = serial;
        extra_press.time = time;
        extra_press.x = margin + 100.0f + x_offset;
        window.on_pointer(extra_press);
        auto extra_release = release;
        extra_release.serial = serial + 1;
        extra_release.time = time + 10;
        extra_release.x = extra_press.x;
        window.on_pointer(extra_release);
    };
    click_press(100, 1300, 0.0f);
    click_press(102, 1400, 0.0f);
    click_press(104, 1500, 0.0f);
    click_press(106, 2000, 0.0f);
    click_press(108, 2100, 7.0f);

    libliui::wl::KeyEvent key{};
    key.keysym = XKB_KEY_a;
    key.text = "a";
    key.mods = libliui::wl::mod_ctrl;
    key.pressed = true;
    key.serial = 9;
    window.on_key(key);

    window.on_keyboard_focus(true);

    libliui::wl::TextInputEvent text_input{};
    text_input.preedit = "ni";
    text_input.preedit_cursor = 2;
    text_input.preedit_cursor_end = 2;
    text_input.commit = "你";
    text_input.delete_before = 1;
    text_input.delete_after = 0;
    text_input.action = LIBLIUI_CORE_TEXT_INPUT_ACTION_SUBMIT;
    text_input.preedit_hints.push_back(
        libliui::wl::PreeditHint{0, 2, 2});
    window.on_text_input(text_input);
    window.on_text_input_language("zh-CN");

    if (context->application != nullptr && context->application->wayland != nullptr &&
        context->window != nullptr && context->window->native != nullptr) {
        libliui::wl::Input &input = *context->application->wayland->display.input;
        wl_surface *surface = context->window->native->surface();
        input.touch_down(700, 4000, surface, 3, margin + 40.0f, margin + 30.0f);
        input.touch_motion(4001, 3, margin + 50.0f, margin + 35.0f);
        input.touch_down(702, 4002, surface, 4, margin + 60.0f, margin + 20.0f);
        input.touch_motion(4003, 4, margin + 65.0f, margin + 25.0f);
        input.touch_up(701, 4004, 3);
        input.touch_cancel();
    }

    libliui::wl::TabletEvent tablet{};
    tablet.type = libliui::wl::TabletEvent::Type::proximity_in;
    tablet.tool = 42;
    tablet.tool_type = LIBLIUI_CORE_TABLET_TOOL_TYPE_PEN;
    tablet.serial = 800;
    tablet.time = 4500;
    tablet.x = margin + 200.0f;
    tablet.y = margin + 120.0f;
    window.on_tablet(tablet);
    tablet.type = libliui::wl::TabletEvent::Type::pressure;
    tablet.pressure = 0.5f;
    tablet.distance = 0.25f;
    window.on_tablet(tablet);

    libliui::wl::TabletPadEvent pad{};
    pad.type = libliui::wl::TabletPadEvent::Type::button;
    pad.pad = 9;
    pad.group = 1;
    pad.control = 2;
    pad.time = 4600;
    pad.button = 3;
    pad.pressed = true;
    pad.mode = 1;
    window.on_tablet_pad(pad);
    pad.type = libliui::wl::TabletPadEvent::Type::ring;
    pad.time = 4601;
    pad.control = 0;
    pad.source = 1;
    pad.value = 45.0f;
    pad.stop = true;
    window.on_tablet_pad(pad);
    pad.type = libliui::wl::TabletPadEvent::Type::mode_switch;
    pad.time = 4602;
    pad.serial = 801;
    pad.mode = 2;
    window.on_tablet_pad(pad);

    libliui::wl::DragEvent drag{};
    drag.type = libliui::wl::DragEvent::Type::enter;
    drag.x = margin + 150.0f;
    drag.y = margin + 90.0f;
    drag.serial = 900;
    drag.mime = "text/uri-list";
    window.on_drag(drag);
    drag.type = libliui::wl::DragEvent::Type::motion;
    drag.x = margin + 160.0f;
    drag.y = margin + 100.0f;
    window.on_drag(drag);
    drag.type = libliui::wl::DragEvent::Type::drop;
    drag.text = "file:///tmp/example\n";
    window.on_drag(drag);
    drag.type = libliui::wl::DragEvent::Type::leave;
    window.on_drag(drag);

    libliui::wl::DragSourceEvent source{};
    source.type = libliui::wl::DragSourceEvent::Type::drop_performed;
    window.on_drag_source(source);
    source.type = libliui::wl::DragSourceEvent::Type::finished;
    window.on_drag_source(source);
    source.type = libliui::wl::DragSourceEvent::Type::cancelled;
    window.on_drag_source(source);

    libliui::wl::PointerConstraintEvent constraint{};
    constraint.type = libliui::wl::PointerConstraintEvent::Type::locked;
    window.on_pointer_constraint(constraint);
    constraint.type = libliui::wl::PointerConstraintEvent::Type::unlocked;
    window.on_pointer_constraint(constraint);
    constraint.type = libliui::wl::PointerConstraintEvent::Type::confined;
    window.on_pointer_constraint(constraint);
    constraint.type = libliui::wl::PointerConstraintEvent::Type::unconfined;
    window.on_pointer_constraint(constraint);

    if (context->cpp_window != nullptr) {
        TextInputState state;
        state.enabled = true;
        state.x = 10;
        state.y = 20;
        state.w = 120;
        state.h = 24;
        state.surrounding = "hello";
        state.cursor = 2;
        state.anchor = 0;
        context->text_input_result = context->cpp_window->set_text_input(state).has_value() ? 1 : 0;
        context->cursor_valid = context->cpp_window->set_cursor(Cursor::arrow).has_value() ? 1 : 0;
        const auto invalid_cursor = context->cpp_window->set_cursor(static_cast<Cursor>(999));
        context->cursor_invalid_code = invalid_cursor ? 0 : static_cast<int>(invalid_cursor.error().code);
        context->paste_requested = context->cpp_window->request_paste_text().has_value() ? 1 : 0;
        TouchEvent touch;
        touch.type = TouchEventType::down;
        touch.id = 17;
        touch.x = 12.5f;
        touch.y = 13.5f;
        touch.serial = 910;
        touch.time = 4700;
        const auto touch_down =
            context->cpp_window->inject_touch(touch);
        context->touch_injection_ok = touch_down ? 1 : 0;
        if (touch_down) {
            touch.type = TouchEventType::move;
            touch.x = 14.5f;
            touch.y = 15.5f;
            touch.serial = 0;
            touch.time = 4701;
            if (!context->cpp_window->inject_touch(touch)) {
                context->touch_injection_ok = 0;
            }
        }
        if (context->touch_injection_ok == 1) {
            touch.type = TouchEventType::up;
            touch.x = 14.5f;
            touch.y = 15.5f;
            touch.serial = 911;
            touch.time = 4702;
            if (!context->cpp_window->inject_touch(touch)) {
                context->touch_injection_ok = 0;
            }
        }
    }

    // A compositor may send wl_pointer.leave while buttons are still held.
    // Input must synthesize cancellable releases so clients clear pressed state.
    if (context->application != nullptr && context->application->wayland != nullptr &&
        context->window != nullptr && context->window->native != nullptr) {
        libliui::wl::Input &input = *context->application->wayland->display.input;
        wl_surface *surface = context->window->native->surface();
        input.pointer_enter(500, surface, margin + 150.0f, margin + 90.0f);
        input.pointer_button(501, 2200, BTN_LEFT, true);
        input.pointer_motion(2201, margin + 180.0f, margin + 95.0f);
        input.pointer_leave(surface);
        input.pointer_enter(502, surface, margin + 10.0f, margin + 10.0f);
        input.pointer_leave(surface);
    }
}

bool contains_pointer(const Captured &captured, PointerEventType type, PointerButton button, float x, float y) {
    return std::ranges::any_of(captured.pointers, [&](const PointerEvent &event) {
        return event.type == type && event.button == button &&
               std::abs(event.x - x) < 0.01f && std::abs(event.y - y) < 0.01f;
    });
}

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        }
    }

    auto application = Application::create(Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "input test requires a Wayland session\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    Captured captured;
    libliui_core_application *raw_application = application->native_handle();
    Window::Callbacks callbacks;
    callbacks.pointer = [&](const PointerEvent &event) {
        captured.pointers.push_back(event);
    };
    callbacks.touch = [&](const TouchEvent &event) {
        captured.touches.push_back(event);
    };
    callbacks.tablet = [&](const TabletEvent &event) {
        captured.tablets.push_back(event);
    };
    callbacks.tablet_pad = [&](const TabletPadEvent &event) {
        captured.tablet_pads.push_back(event);
    };
    callbacks.drag = [&](const DragEvent &event) {
        captured.drags.push_back(DragRecord{
            .type = event.type,
            .x = event.x,
            .y = event.y,
            .serial = event.serial,
            .mime = std::string(event.mime),
            .text = std::string(event.text),
        });
    };
    callbacks.drag_source = [&](const DragSourceEvent &event) {
        captured.drag_sources.push_back(
            DragSourceRecord{.type = event.type});
    };
    callbacks.pointer_constraint = [&](const PointerConstraintEvent &event) {
        captured.pointer_constraints.push_back(event.type);
    };
    callbacks.key = [&](const KeyEvent &event) {
        captured.keys.push_back(KeyRecord{
            .keysym = event.keysym,
            .mods = event.mods,
            .pressed = event.pressed,
            .repeat = event.repeat,
            .text = std::string(event.text),
        });
    };
    callbacks.focus = [&](bool focused) {
        captured.focus.push_back(focused);
    };
    callbacks.text_input = [&](const TextInputEvent &event) {
        captured.text_inputs.push_back(TextInputRecord{
            .preedit = std::string(event.preedit),
            .preedit_cursor = event.preedit_cursor,
            .preedit_cursor_end = event.preedit_cursor_end,
            .commit = std::string(event.commit),
            .delete_before = event.delete_before,
            .delete_after = event.delete_after,
            .action = event.action,
            .preedit_hint_count = event.preedit_hints.size(),
        });
    };
    callbacks.text_input_language = [&](std::string_view language) {
        captured.languages.emplace_back(language);
    };
    callbacks.paste = [&](const PasteEvent &event) {
        captured.pastes.push_back(std::string(event.text));
        (void)libliui_core_application_stop(raw_application);
    };

    auto window = Window::create(*application, {.width = 640, .height = 480, .title = "input test"}, std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed: %s\n", window.error().message.data());
        return 1;
    }
    (void)window->set_shadow(12, 8);

    // Callers compiled against the pre-input ABI only pass the original prefix
    // of the callbacks table. The library must accept that smaller struct.
    constexpr std::size_t legacy_callbacks_size = offsetof(libliui_core_window_callbacks, pointer);
    libliui_core_window_callbacks legacy_callbacks{};
    legacy_callbacks.struct_size = static_cast<std::uint32_t>(legacy_callbacks_size);
    libliui_core_window_desc legacy_desc{.struct_size = sizeof(legacy_desc), .width = 320, .height = 200};
    libliui_core_window *legacy_window = nullptr;
    const libliui_result legacy_result =
        libliui_core_window_create(application->native_handle(), &legacy_desc, &legacy_callbacks, &legacy_window);
    if (legacy_result != LIBLIUI_RESULT_OK) {
        std::fprintf(stderr, "legacy callback table size was rejected\n");
        return 1;
    }

    libliui_core_window_callbacks too_small{};
    too_small.struct_size = static_cast<std::uint32_t>(legacy_callbacks_size - 4);
    libliui_core_window *rejected_window = nullptr;
    if (libliui_core_window_create(application->native_handle(), &legacy_desc, &too_small, &rejected_window) !=
        LIBLIUI_RESULT_INVALID_ARGUMENT) {
        std::fprintf(stderr, "undersized callback table was not rejected\n");
        return 1;
    }

    InjectionContext context;
    context.application = application->native_handle();
    context.window = window->native_handle();
    context.cpp_application = &*application;
    context.cpp_window = &*window;

    const libliui_result posted = libliui_core_application_post(
        application->native_handle(), inject_events, &context);
    if (posted != LIBLIUI_RESULT_OK) {
        std::fprintf(stderr, "could not queue injection task\n");
        return 1;
    }

    raw_application->loop->after(std::chrono::seconds(3), [raw_application] {
        (void)libliui_core_application_stop(raw_application);
    });

    const auto run_result = application->run();
    if (!run_result) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }

    int failures = 0;
#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);               \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

    CHECK(contains_pointer(captured, PointerEventType::enter, PointerButton::none, 100.0f, 80.0f));
    CHECK(contains_pointer(captured, PointerEventType::press, PointerButton::left, 100.0f, 80.0f));
    CHECK(contains_pointer(captured, PointerEventType::release, PointerButton::left, 100.0f, 80.0f));
    std::vector<std::uint32_t> press_counts;
    bool saw_double_click = false;
    bool non_press_clean = true;
    for (const auto &event : captured.pointers) {
        if (event.type == PointerEventType::press && event.button == PointerButton::left) {
            press_counts.push_back(event.click_count);
            saw_double_click |= event.click_count >= 2 && event.double_click;
        } else if (event.click_count != 0 || event.double_click) {
            non_press_clean = false;
        }
    }
    const std::vector<std::uint32_t> expected_press_counts{1, 2, 3, 4, 1, 1, 1};
    CHECK(press_counts == expected_press_counts);
    CHECK(saw_double_click);
    CHECK(non_press_clean);
    const auto cancelled_releases = std::ranges::count_if(captured.pointers, [](const PointerEvent &event) {
        return event.type == PointerEventType::release && event.button == PointerButton::left &&
               event.cancelled;
    });
    CHECK(cancelled_releases == 1);
    const auto relative = std::ranges::find_if(
        captured.pointers, [](const PointerEvent &event) {
            return event.type == PointerEventType::relative_motion;
        });
    CHECK(relative != captured.pointers.end());
    if (relative != captured.pointers.end()) {
        CHECK(std::abs(relative->x - 180.0f) < 0.01f &&
              std::abs(relative->y - 95.0f) < 0.01f &&
              relative->time == 2300 &&
              std::abs(relative->relative_x - 4.5f) < 0.01f &&
              std::abs(relative->relative_y + 2.0f) < 0.01f);
    }
    CHECK(context.text_input_result == 1);
    CHECK(context.cursor_valid == 1);
    CHECK(context.cursor_invalid_code == LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(context.paste_requested == 1);
    CHECK(context.touch_injection_ok == 1);
    CHECK(!captured.pastes.empty());
    CHECK(context.start_drag_without_press == LIBLIUI_RESULT_INVALID_STATE);
    int expected_constraint = LIBLIUI_RESULT_UNSUPPORTED;
    if (context.application != nullptr && context.application->wayland != nullptr) {
        const auto &display = context.application->wayland->display;
        if (display.pointer_constraints != nullptr) {
            expected_constraint =
                display.input != nullptr && display.input->pointer() != nullptr
                    ? LIBLIUI_RESULT_OK
                    : LIBLIUI_RESULT_INVALID_STATE;
        }
    }
    CHECK(context.pointer_constraint_result == expected_constraint);
    const std::vector<PointerConstraintEventType> expected_constraints{
        PointerConstraintEventType::locked,
        PointerConstraintEventType::unlocked,
        PointerConstraintEventType::confined,
        PointerConstraintEventType::unconfined};
    CHECK(captured.pointer_constraints == expected_constraints);

    const auto key = std::ranges::find_if(captured.keys, [](const KeyRecord &record) {
        return record.keysym == XKB_KEY_a && record.pressed;
    });
    CHECK(key != captured.keys.end());
    if (key != captured.keys.end()) {
        CHECK(key->text == "a");
        CHECK((key->mods & libliui::core::modifier_ctrl) != 0);
    }

    CHECK(!captured.focus.empty());
    if (!captured.focus.empty()) {
        CHECK(std::ranges::find(captured.focus, true) != captured.focus.end());
    }

    const auto text_input = std::ranges::find_if(captured.text_inputs, [](const TextInputRecord &record) {
        return record.commit == "你";
    });
    CHECK(text_input != captured.text_inputs.end());
    if (text_input != captured.text_inputs.end()) {
        CHECK(text_input->preedit == "ni");
        CHECK(text_input->preedit_cursor == 2);
        CHECK(text_input->preedit_cursor_end == 2);
        CHECK(text_input->delete_before == 1);
        CHECK(text_input->action == LIBLIUI_CORE_TEXT_INPUT_ACTION_SUBMIT);
        CHECK(text_input->preedit_hint_count == 1);
    }
    CHECK(std::ranges::find(captured.languages, "zh-CN") !=
          captured.languages.end());

    CHECK(captured.touches.size() == 9);
    if (captured.touches.size() == 9) {
        const auto &down = captured.touches[0];
        CHECK(down.type == TouchEventType::down && down.id == 3 &&
              down.x == 40.0f && down.y == 30.0f && down.serial == 700 && down.time == 4000);
        const auto &motion = captured.touches[1];
        CHECK(motion.type == TouchEventType::move && motion.id == 3 &&
              motion.x == 50.0f && motion.y == 35.0f && motion.serial == 0 &&
              motion.time == 4001);
        const auto &second_down = captured.touches[2];
        CHECK(second_down.type == TouchEventType::down && second_down.id == 4 &&
              second_down.x == 60.0f && second_down.y == 20.0f &&
              second_down.serial == 702 && second_down.time == 4002);
        const auto &second_motion = captured.touches[3];
        CHECK(second_motion.type == TouchEventType::move && second_motion.id == 4 &&
              second_motion.x == 65.0f && second_motion.y == 25.0f &&
              second_motion.serial == 0 && second_motion.time == 4003);
        const auto &up = captured.touches[4];
        CHECK(up.type == TouchEventType::up && up.id == 3 && up.x == 50.0f &&
              up.y == 35.0f && up.serial == 701 && up.time == 4004);
        const auto &cancel = captured.touches[5];
        CHECK(cancel.type == TouchEventType::cancel && cancel.id == 4 &&
              cancel.x == 65.0f && cancel.y == 25.0f && cancel.serial == 0 &&
              cancel.time == 4003);
        const auto &injected_down = captured.touches[6];
        CHECK(injected_down.type == TouchEventType::down &&
              injected_down.id == 17 &&
              injected_down.x == 12.5f && injected_down.y == 13.5f &&
              injected_down.serial == 910 && injected_down.time == 4700);
        const auto &injected_move = captured.touches[7];
        CHECK(injected_move.type == TouchEventType::move &&
              injected_move.id == 17 &&
              injected_move.x == 14.5f && injected_move.y == 15.5f &&
              injected_move.serial == 0 && injected_move.time == 4701);
        const auto &injected_up = captured.touches[8];
        CHECK(injected_up.type == TouchEventType::up &&
              injected_up.id == 17 &&
              injected_up.x == 14.5f && injected_up.y == 15.5f &&
              injected_up.serial == 911 && injected_up.time == 4702);
    }

    CHECK(captured.tablets.size() == 2);
    if (captured.tablets.size() == 2) {
        const auto &proximity = captured.tablets[0];
        CHECK(proximity.type == TabletEventType::proximity_in &&
              proximity.tool == 42 &&
              proximity.tool_type == TabletToolType::pen &&
              proximity.serial == 800 && proximity.time == 4500 &&
              std::abs(proximity.x - 200.0f) < 0.01f &&
              std::abs(proximity.y - 120.0f) < 0.01f);
        const auto &pressure = captured.tablets[1];
        CHECK(pressure.type == TabletEventType::pressure &&
              pressure.tool == 42 && pressure.time == 4500 &&
              std::abs(pressure.pressure - 0.5f) < 0.01f &&
              std::abs(pressure.distance - 0.25f) < 0.01f);
    }

    CHECK(captured.tablet_pads.size() == 3);
    if (captured.tablet_pads.size() == 3) {
        const auto &button = captured.tablet_pads[0];
        CHECK(button.type == TabletPadEventType::button && button.pad == 9 &&
              button.group == 1 && button.control == 2 &&
              button.time == 4600 && button.button == 3 &&
              button.pressed && button.mode == 1);
        const auto &ring = captured.tablet_pads[1];
        CHECK(ring.type == TabletPadEventType::ring && ring.pad == 9 &&
              ring.time == 4601 && ring.control == 0 && ring.source == 1 &&
              std::abs(ring.value - 45.0f) < 0.01f && ring.stop);
        const auto &mode = captured.tablet_pads[2];
        CHECK(mode.type == TabletPadEventType::mode_switch &&
              mode.pad == 9 && mode.time == 4602 && mode.serial == 801 &&
              mode.mode == 2);
    }

    CHECK(captured.drags.size() == 4);
    if (captured.drags.size() == 4) {
        const auto &enter = captured.drags[0];
        CHECK(enter.type == DragEventType::enter &&
              std::abs(enter.x - 150.0f) < 0.01f &&
              std::abs(enter.y - 90.0f) < 0.01f && enter.serial == 900 &&
              enter.mime == "text/uri-list");
        const auto &motion = captured.drags[1];
        CHECK(motion.type == DragEventType::motion &&
              std::abs(motion.x - 160.0f) < 0.01f &&
              std::abs(motion.y - 100.0f) < 0.01f &&
              motion.mime == "text/uri-list");
        const auto &drop = captured.drags[2];
        CHECK(drop.type == DragEventType::drop &&
              drop.mime == "text/uri-list" &&
              drop.text == "file:///tmp/example\n");
        CHECK(captured.drags[3].type == DragEventType::leave);
    }

    CHECK(captured.drag_sources.size() == 3);
    if (captured.drag_sources.size() == 3) {
        CHECK(captured.drag_sources[0].type ==
              DragSourceEventType::drop_performed);
        CHECK(captured.drag_sources[1].type == DragSourceEventType::finished);
        CHECK(captured.drag_sources[2].type == DragSourceEventType::cancelled);
    }

#undef CHECK

    libliui_core_window_destroy(legacy_window);
    return failures == 0 ? 0 : 1;
}
