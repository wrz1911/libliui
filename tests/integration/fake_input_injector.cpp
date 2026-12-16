#include <wayland-client.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <thread>

#include "fake-input-client.h"

namespace {

struct RegistryState {
    org_kde_kwin_fake_input *fake_input = nullptr;
    uint32_t version = 0;
};

void registry_global(void *data, wl_registry *registry, uint32_t name,
                     const char *interface, uint32_t version) {
    auto *state = static_cast<RegistryState *>(data);
    if (std::string_view(interface) !=
        std::string_view(org_kde_kwin_fake_input_interface.name)) {
        return;
    }
    state->version = std::min(version, 5u);
    state->fake_input = static_cast<org_kde_kwin_fake_input *>(
        wl_registry_bind(registry, name, &org_kde_kwin_fake_input_interface,
                         state->version));
}

void registry_global_remove(void *, wl_registry *, uint32_t) {}

void usage(const char *program) {
    std::fprintf(stderr,
                 "usage: %s touch X Y\n"
                 "       %s pointer-lock X Y\n"
                 "       %s pointer-confine X Y OUT_X OUT_Y\n"
                 "       %s drag X Y OUT_X OUT_Y\n",
                 program, program, program, program);
}

bool parse_fixed(const char *text, double *out) {
    char *end = nullptr;
    const double value = std::strtod(text, &end);
    if (end == text || *end != '\0') {
        return false;
    }
    *out = value;
    return true;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }
    const std::string_view command = argv[1];
    double x = 0.0;
    double y = 0.0;
    double out_x = 0.0;
    double out_y = 0.0;
    const bool is_touch = command == "touch";
    const bool is_lock = command == "pointer-lock";
    const bool is_confine = command == "pointer-confine";
    const bool is_drag = command == "drag";
    if (!is_touch && !is_lock && !is_confine && !is_drag) {
        usage(argv[0]);
        return 2;
    }
    const int required = (is_confine || is_drag) ? 6 : 4;
    if (argc != required || !parse_fixed(argv[2], &x) ||
        !parse_fixed(argv[3], &y) ||
        ((is_confine || is_drag) &&
         (!parse_fixed(argv[4], &out_x) ||
          !parse_fixed(argv[5], &out_y)))) {
        usage(argv[0]);
        return 2;
    }
    wl_display *display = wl_display_connect(nullptr);
    if (display == nullptr) {
        std::fprintf(stderr, "could not connect to Wayland display\n");
        return 3;
    }
    wl_registry *registry = wl_display_get_registry(display);
    RegistryState state;
    static constexpr wl_registry_listener listener{
        .global = registry_global,
        .global_remove = registry_global_remove,
    };
    wl_registry_add_listener(registry, &listener, &state);
    if (wl_display_roundtrip(display) < 0) {
        std::fprintf(stderr, "Wayland registry roundtrip failed\n");
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return 3;
    }
    if (state.fake_input == nullptr) {
        std::fprintf(stderr, "org_kde_kwin_fake_input is not available\n");
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return 4;
    }
    org_kde_kwin_fake_input_authenticate(
        state.fake_input,
        is_touch ? "libliui touch e2e test"
                 : is_drag ? "libliui drag e2e test"
                           : "libliui pointer e2e test",
        "test compositor input routing through KWin fake input");
    if (wl_display_roundtrip(display) < 0) {
        std::fprintf(stderr, "fake input authentication roundtrip failed\n");
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return 3;
    }
    // Let KWin publish the new input device and the client bind wl_touch/
    // wl_pointer.
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    if (is_touch) {
        const uint32_t id = 1;
        org_kde_kwin_fake_input_touch_down(
            state.fake_input, id, wl_fixed_from_double(x),
            wl_fixed_from_double(y));
        org_kde_kwin_fake_input_touch_frame(state.fake_input);
        wl_display_flush(display);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        org_kde_kwin_fake_input_touch_motion(
            state.fake_input, id, wl_fixed_from_double(x + 16.0),
            wl_fixed_from_double(y + 16.0));
        org_kde_kwin_fake_input_touch_frame(state.fake_input);
        wl_display_flush(display);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        org_kde_kwin_fake_input_touch_up(state.fake_input, id);
        org_kde_kwin_fake_input_touch_frame(state.fake_input);
        wl_display_flush(display);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    } else {
        org_kde_kwin_fake_input_pointer_motion_absolute(
            state.fake_input, wl_fixed_from_double(x),
            wl_fixed_from_double(y));
        wl_display_flush(display);
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        if (is_lock) {
            org_kde_kwin_fake_input_pointer_motion(
                state.fake_input, wl_fixed_from_double(24.0),
                wl_fixed_from_double(16.0));
        } else if (is_confine) {
            org_kde_kwin_fake_input_pointer_motion_absolute(
                state.fake_input, wl_fixed_from_double(out_x),
                wl_fixed_from_double(out_y));
            wl_display_flush(display);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            org_kde_kwin_fake_input_pointer_motion_absolute(
                state.fake_input, wl_fixed_from_double(x + 100.0),
                wl_fixed_from_double(y + 100.0));
        } else {
            org_kde_kwin_fake_input_button(
                state.fake_input, 272u, WL_POINTER_BUTTON_STATE_PRESSED);
            wl_display_flush(display);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            org_kde_kwin_fake_input_pointer_motion_absolute(
                state.fake_input, wl_fixed_from_double(out_x),
                wl_fixed_from_double(out_y));
            wl_display_flush(display);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            org_kde_kwin_fake_input_button(
                state.fake_input, 272u, WL_POINTER_BUTTON_STATE_RELEASED);
        }
        wl_display_flush(display);
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
    }
    if (state.version >= 5) {
        org_kde_kwin_fake_input_destroy(state.fake_input);
    }
    wl_display_flush(display);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return 0;
}
