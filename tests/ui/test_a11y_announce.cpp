#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "libliui/ui/accessibility.h"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

libliui_result make_bridge(libliui_ui_a11y **out, std::uint32_t window_ms) {
    libliui_ui_a11y_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.application_name = "announce-test";
    desc.application_name_length = 14;
    desc.announce_window_ms = window_ms;
    return libliui_ui_a11y_create(&desc, out);
}

} // namespace

int main() {
    libliui_ui_a11y *bridge = nullptr;
    check(make_bridge(&bridge, 0) == LIBLIUI_RESULT_OK && bridge != nullptr,
          "announce bridge creates with the default window");
    if (bridge != nullptr) {
        check(libliui_ui_a11y_announce(
                  nullptr, 0, "hello", 5, LIBLIUI_UI_A11Y_ANNOUNCE_POLITE) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects a null bridge");
        check(libliui_ui_a11y_announce(
                  bridge, 0, nullptr, 0, LIBLIUI_UI_A11Y_ANNOUNCE_POLITE) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects a missing message");
        check(libliui_ui_a11y_announce(
                  bridge, 0, "hello", 0, LIBLIUI_UI_A11Y_ANNOUNCE_POLITE) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects an empty message");
        check(libliui_ui_a11y_announce(bridge, 0, "hello", 5, 0) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects priority zero");
        check(libliui_ui_a11y_announce(bridge, 0, "hello", 5, 3) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects an unknown priority");
        check(libliui_ui_a11y_announce(
                  bridge, 0, "hello", 5, LIBLIUI_UI_A11Y_ANNOUNCE_POLITE) ==
                  LIBLIUI_RESULT_INVALID_STATE,
              "announce requires a started bridge");
        const char invalid_utf8[] = "\xFF";
        check(libliui_ui_a11y_announce(
                  bridge, 0, invalid_utf8, 1,
                  LIBLIUI_UI_A11Y_ANNOUNCE_POLITE) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects invalid UTF-8");
        std::vector<char> message(4097, 'a');
        check(libliui_ui_a11y_announce(
                  bridge, 0, message.data(), 4097,
                  LIBLIUI_UI_A11Y_ANNOUNCE_POLITE) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects messages over 4096 bytes");
        check(libliui_ui_a11y_announce(
                  bridge, 0, message.data(), 4096,
                  LIBLIUI_UI_A11Y_ANNOUNCE_POLITE) ==
                  LIBLIUI_RESULT_INVALID_STATE,
              "a 4096-byte message passes validation and needs a started bridge");
        libliui_ui_a11y_destroy(bridge);
    }

    libliui_ui_a11y *bad = nullptr;
    check(make_bridge(&bad, 60001) == LIBLIUI_RESULT_INVALID_ARGUMENT &&
              bad == nullptr,
          "announce window above 60000 ms is rejected");

    libliui_ui_a11y_desc old_desc{};
    old_desc.struct_size =
        static_cast<std::uint32_t>(
            offsetof(libliui_ui_a11y_desc, announce_window_ms));
    old_desc.application_name = "old";
    old_desc.application_name_length = 3;
    check(libliui_ui_a11y_create(&old_desc, &bad) == LIBLIUI_RESULT_OK &&
              bad != nullptr,
          "older descriptor without the window field uses the default");
    libliui_ui_a11y_destroy(bad);
    bad = nullptr;
    check(make_bridge(&bad, 50) == LIBLIUI_RESULT_OK && bad != nullptr,
          "custom announce window is accepted");
    libliui_ui_a11y_destroy(bad);

    if (failures != 0) {
        std::fprintf(stderr, "%d announce API check(s) failed\n", failures);
        return 1;
    }
    std::printf("A11y announce API test passed\n");
    return 0;
}
