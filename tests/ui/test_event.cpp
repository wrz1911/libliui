#include <cstdio>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

#include "libliui/core/error.h"
#include "libliui/core/input.h"
#include "libliui/ui/event.h"
#include "libliui/ui/event.hpp"
#include "libliui/ui/text_edit.h"
#include "libliui/ui/text_edit.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "event test: %s\n", message);
    }
}

libliui_ui_event pointer_event(libliui_core_pointer_event &pointer) {
    pointer = {};
    pointer.struct_size = sizeof(pointer);
    pointer.type = LIBLIUI_CORE_POINTER_PRESS;
    pointer.button = LIBLIUI_CORE_POINTER_BUTTON_LEFT;
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_POINTER;
    event.pointer = &pointer;
    return event;
}

libliui_ui_event key_event(libliui_core_key_event &key,
                           std::string_view text = {},
                           std::uint32_t mods = 0) {
    key = {};
    key.struct_size = sizeof(key);
    key.keysym = text.empty() ? 0xff08 : text.front();
    key.mods = mods;
    key.pressed = true;
    key.text = text.empty() ? nullptr : text.data();
    key.text_length = static_cast<std::uint32_t>(text.size());
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_KEY;
    event.key = &key;
    return event;
}

libliui_ui_event text_input_event(libliui_core_text_input_event &text,
                                  std::string_view commit) {
    text = {};
    text.struct_size = sizeof(text);
    text.preedit_cursor = -1;
    text.commit = commit.empty() ? nullptr : commit.data();
    text.commit_length = static_cast<std::uint32_t>(commit.size());
    libliui_ui_event event{};
    event.struct_size = sizeof(event);
    event.type = LIBLIUI_UI_EVENT_TEXT_INPUT;
    event.text_input = &text;
    return event;
}

struct Chain {
    int first = 0;
    int second = 0;
    int third = 0;
    bool first_handled = false;
    libliui_result first_result = LIBLIUI_RESULT_OK;
};

libliui_result first_handler(void *userdata, const libliui_ui_event *event,
                             bool *out_handled) {
    auto *chain = static_cast<Chain *>(userdata);
    if (event != nullptr) {
        ++chain->first;
    }
    *out_handled = chain->first_handled;
    return chain->first_result;
}

libliui_result second_handler(void *userdata, const libliui_ui_event *event,
                              bool *out_handled) {
    auto *chain = static_cast<Chain *>(userdata);
    if (event != nullptr) {
        ++chain->second;
    }
    *out_handled = true;
    return LIBLIUI_RESULT_OK;
}

libliui_result third_handler(void *userdata, const libliui_ui_event *event,
                             bool *out_handled) {
    auto *chain = static_cast<Chain *>(userdata);
    if (event != nullptr) {
        ++chain->third;
    }
    *out_handled = true;
    return LIBLIUI_RESULT_OK;
}

std::string_view edit_text(const libliui_ui_text_edit *edit) {
    const char *data = nullptr;
    std::uint32_t length = 0;
    if (libliui_ui_text_edit_get_text(edit, &data, &length) !=
        LIBLIUI_RESULT_OK || data == nullptr) {
        return {};
    }
    return std::string_view(data, length);
}

} // namespace

int main() {
    libliui_core_pointer_event pointer{};
    libliui_ui_event event = pointer_event(pointer);
    bool handled = true;
    check(libliui_ui_event_dispatch(nullptr, 0, &event, &handled) ==
              LIBLIUI_RESULT_OK &&
              !handled,
          "zero targets");
    check(libliui_ui_event_dispatch(nullptr, 0, nullptr, &handled) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null event rejected");
    check(libliui_ui_event_dispatch(nullptr, 0, &event, nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null handled rejected");

    event.type = 999;
    check(libliui_ui_event_dispatch(nullptr, 0, &event, &handled) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "unknown event type rejected");
    event = pointer_event(pointer);
    event.struct_size = 1;
    check(libliui_ui_event_dispatch(nullptr, 0, &event, &handled) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "short event rejected");
    event = pointer_event(pointer);

    Chain chain;
    libliui_ui_event_target targets[3]{};
    for (libliui_ui_event_target &target : targets) {
        target.struct_size = sizeof(target);
    }
    targets[0].handler = first_handler;
    targets[0].userdata = &chain;
    targets[1].handler = second_handler;
    targets[1].userdata = &chain;
    targets[2].handler = third_handler;
    targets[2].userdata = &chain;
    check(libliui_ui_event_dispatch(targets, 3, &event, &handled) ==
              LIBLIUI_RESULT_OK &&
              handled && chain.first == 1 && chain.second == 1 &&
              chain.third == 0,
          "chain stops at handled target");

    chain = {};
    chain.first_result = LIBLIUI_RESULT_INVALID_ARGUMENT;
    check(libliui_ui_event_dispatch(targets, 3, &event, &handled) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT &&
              !handled && chain.first == 1 && chain.second == 0,
          "handler error stops chain");

    chain = {};
    targets[0].handler = nullptr;
    check(libliui_ui_event_dispatch(targets, 3, &event, &handled) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null handler rejected");
    targets[0].handler = first_handler;
    targets[0].struct_size = 1;
    check(libliui_ui_event_dispatch(targets, 3, &event, &handled) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "short target rejected");

    libliui_ui_text_edit_desc desc{};
    desc.struct_size = sizeof(desc);
    libliui_ui_text_edit *edit = nullptr;
    check(libliui_ui_text_edit_create(&desc, &edit) ==
                  LIBLIUI_RESULT_OK &&
              edit != nullptr,
          "create edit");
    if (edit != nullptr) {
        libliui_ui_event_target edit_target{};
        check(libliui_ui_text_edit_event_target(edit, &edit_target) ==
                  LIBLIUI_RESULT_OK &&
                  edit_target.struct_size == sizeof(edit_target),
              "edit target");
        libliui_core_text_input_event input{};
        event = text_input_event(input, "ab");
        check(libliui_ui_event_dispatch(&edit_target, 1, &event, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled && edit_text(edit) == "ab",
              "edit text input");

        libliui_core_key_event key{};
        event = key_event(key, "c");
        check(libliui_ui_event_dispatch(&edit_target, 1, &event, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled && edit_text(edit) == "abc",
              "edit printable key fallback");

        event = key_event(key);
        check(libliui_ui_event_dispatch(&edit_target, 1, &event, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  !handled && edit_text(edit) == "abc",
              "special key left to application");

        event = key_event(key, "d", LIBLIUI_CORE_MODIFIER_CTRL);
        check(libliui_ui_event_dispatch(&edit_target, 1, &event, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  !handled && edit_text(edit) == "abc",
              "modified key left to application");

        event = pointer_event(pointer);
        check(libliui_ui_event_dispatch(&edit_target, 1, &event, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  !handled,
              "pointer left to application");
        libliui_ui_text_edit_destroy(edit);
    }
    check(libliui_ui_text_edit_event_target(nullptr, nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null edit target");

    {
        auto wrapped = libliui::ui::TextEdit::create(false);
        check(wrapped.has_value(), "C++ wrapper create");
        if (wrapped) {
            auto target = wrapped->event_target();
            check(target.has_value(), "C++ wrapper event target");
            if (target) {
                libliui::core::KeyEvent key;
                key.keysym = 'z';
                key.pressed = true;
                key.text = "z";
                const std::span<const libliui::ui::EventTarget> targets(
                    &*target, 1);
                auto dispatched =
                    libliui::ui::dispatch_event(targets, key);
                check(dispatched && *dispatched &&
                          wrapped->text() == "z",
                      "C++ wrapper dispatch");
            }
        }
    }

    return failures == 0 ? 0 : 1;
}
