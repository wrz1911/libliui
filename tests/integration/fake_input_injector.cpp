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
    std::fprintf(stderr, "usage: %s touch X Y\n", program);
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 4 || std::string_view(argv[1]) != "touch") {
        usage(argv[0]);
        return 2;
    }
    char *end = nullptr;
    const double x = std::strtod(argv[2], &end);
    if (end == argv[2] || *end != '\0') {
        usage(argv[0]);
        return 2;
    }
    const double y = std::strtod(argv[3], &end);
    if (end == argv[3] || *end != '\0') {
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
        state.fake_input, "libliui touch e2e test",
        "test compositor touch routing through KWin fake input");
    if (wl_display_roundtrip(display) < 0) {
        std::fprintf(stderr, "fake input authentication roundtrip failed\n");
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return 3;
    }
    // Let KWin publish the new touch device and the client bind wl_touch.
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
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
    if (state.version >= 5) {
        org_kde_kwin_fake_input_destroy(state.fake_input);
    }
    wl_display_flush(display);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return 0;
}
