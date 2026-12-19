#include <cstdint>
#include <cstdio>

#include <linux/input-event-codes.h>

#include "libliui/desktop/desktop.h"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

void expect_name(const char *name, std::uint32_t expected) {
    std::uint32_t code = 0;
    check(libliui_desktop_keycode_from_name(name, &code) ==
                  LIBLIUI_RESULT_OK &&
              code == expected,
          name);
}

} // namespace

int main() {
    expect_name("a", KEY_A);
    expect_name("A", KEY_A);
    expect_name("b", KEY_B);
    expect_name("s", KEY_S);
    expect_name("z", KEY_Z);
    expect_name("1", KEY_1);
    expect_name("9", KEY_9);
    expect_name("enter", KEY_ENTER);
    expect_name("Return", KEY_ENTER);
    expect_name("ctrl", KEY_LEFTCTRL);
    expect_name("shift", KEY_LEFTSHIFT);
    expect_name("f12", KEY_F12);
    expect_name("space", KEY_SPACE);
    expect_name("0", KEY_0);

    std::uint32_t code = 0;
    check(libliui_desktop_keycode_from_name("not-a-key", &code) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "unknown key name is rejected");
    check(libliui_desktop_keycode_from_name(nullptr, &code) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null key name is rejected");
    check(libliui_desktop_keycode_from_name("a", nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null keycode output is rejected");

    check(libliui_desktop_session_key(nullptr, "a", 1) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null session key is rejected");
    check(libliui_desktop_session_keycombo(nullptr, "ctrl+a") ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null session combo is rejected");
    check(libliui_desktop_session_text(nullptr, "hello", 0) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null session text is rejected");

    if (failures != 0) {
        std::fprintf(stderr, "%d key checks failed\n", failures);
        return 1;
    }
    return 0;
}
