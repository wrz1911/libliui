// Pure libwayland client for KWin's org_kde_kwin_fake_input (exposed by
// kwin_wayland --virtual). Zero Qt / zero KWayland dependency, synchronous
// roundtrip barriers guarantee the compositor has consumed each event.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <wayland-client.h>

static const struct wl_interface *kNoTypes[2] = {nullptr, nullptr};
static const struct wl_message kFakeMethods[11] = {
    {"authenticate", "ss", kNoTypes}, {"noop1", "u", kNoTypes},
    {"pointer_button", "uu", kNoTypes}, {"noop3", "u", kNoTypes},
    {"noop4", "u", kNoTypes}, {"noop5", "u", kNoTypes},
    {"noop6", "u", kNoTypes}, {"noop7", "u", kNoTypes},
    {"noop8", "u", kNoTypes}, {"pointer_move_abs", "ff", kNoTypes},
    {"keyboard_key", "uu", kNoTypes}};
static const struct wl_interface kFakeInputInterface = {
    "org_kde_kwin_fake_input", 6, 11, kFakeMethods, 0, nullptr};

namespace {
struct GlobalInfo {
    uint32_t name = 0;
    uint32_t version = 0;
};

void on_global(void *data, struct wl_registry *, uint32_t name,
               const char *iface, uint32_t version) {
    auto *g = static_cast<GlobalInfo *>(data);
    if (std::strcmp(iface, "org_kde_kwin_fake_input") == 0) {
        g->name = name;
        g->version = version;
    }
}
void on_global_remove(void *, struct wl_registry *, uint32_t) {}

const struct wl_registry_listener kRegListener = {on_global, on_global_remove};

void send_key(struct wl_proxy *fake, uint32_t keycode, uint32_t state) {
    wl_proxy_marshal_flags(fake, 10, nullptr, wl_proxy_get_version(fake), 0,
                           keycode, state);
}
void send_ptr_button(struct wl_proxy *fake, uint32_t button, uint32_t state) {
    wl_proxy_marshal_flags(fake, 2, nullptr, wl_proxy_get_version(fake), 0,
                           button, state);
}
void send_ptr_move_abs(struct wl_proxy *fake, double x, double y) {
    wl_proxy_marshal_flags(fake, 9, nullptr, wl_proxy_get_version(fake), 0,
                           static_cast<int32_t>(wl_fixed_from_double(x)),
                           static_cast<int32_t>(wl_fixed_from_double(y)));
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: kwin_fake_input click <x> <y> | key <keycode> <count>\n");
        return 2;
    }
    wl_display *dpy = wl_display_connect(nullptr);
    if (dpy == nullptr) {
        std::fprintf(stderr, "wl_display_connect failed\n");
        return 3;
    }
    GlobalInfo g;
    wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &kRegListener, &g);
    if (wl_display_roundtrip(dpy) < 0 || g.name == 0) {
        std::fprintf(stderr, "org_kde_kwin_fake_input not announced\n");
        wl_display_disconnect(dpy);
        return 4;
    }
    uint32_t ver = g.version < 6 ? g.version : 6;
    auto *fake = static_cast<wl_proxy *>(wl_registry_bind(reg, g.name, &kFakeInputInterface, ver));
    if (fake == nullptr || wl_display_roundtrip(dpy) < 0) {
        std::fprintf(stderr, "bind fake_input failed\n");
        wl_display_disconnect(dpy);
        return 5;
    }

    wl_proxy_marshal_flags(fake, 0, nullptr, ver, 0,
                           "libliui-test-input", "automated isolated KWin sandbox input test");
    if (wl_display_roundtrip(dpy) < 0) {
        std::fprintf(stderr, "authenticate roundtrip failed" "\n");
        wl_display_disconnect(dpy);
        return 7;
    }

    const char *mode = argv[1];
    int rc = 0;
    if (std::strcmp(mode, "click") == 0) {
        const double x = std::atof(argv[2]);
        const double y = argc > 3 ? std::atof(argv[3]) : x;
        send_ptr_move_abs(fake, x, y);
        if (wl_display_roundtrip(dpy) < 0) rc = 6;
        send_ptr_button(fake, 272, 1);
        if (wl_display_roundtrip(dpy) < 0) rc = 6;
        send_ptr_button(fake, 272, 0);
        if (wl_display_roundtrip(dpy) < 0) rc = 6;
    } else if (std::strcmp(mode, "key") == 0) {
        const uint32_t keycode = static_cast<uint32_t>(std::strtoul(argv[2], nullptr, 10));
        const int count = argc > 3 ? std::max(1, std::atoi(argv[3])) : 1;
        for (int i = 0; i < count; ++i) {
            send_key(fake, keycode, 1);
            if (wl_display_roundtrip(dpy) < 0) { rc = 6; break; }
            send_key(fake, keycode, 0);
            if (wl_display_roundtrip(dpy) < 0) { rc = 6; break; }
        }
    } else {
        rc = 2;
    }
    wl_proxy_destroy(fake);
    wl_registry_destroy(reg);
    wl_display_disconnect(dpy);
    return rc;
}
