#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string_view>

#include "internal.hpp"
#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "wl/window.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Window;

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    long hold_ms = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        } else if (std::string_view(argv[i]) == "--hold-ms" &&
                   i + 1 < argc) {
            hold_ms = std::strtol(argv[++i], nullptr, 10);
            if (hold_ms < 0) {
                hold_ms = 0;
            }
        }
    }
    check(libliui_core_window_set_background_blur(nullptr, true) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "blur rejects a null window");
    check(!libliui_core_window_background_blur_active(nullptr),
          "blur query is false for a null window");
    check(libliui_core_window_set_background_blur_radius(nullptr, 12.0f) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "blur radius rejects a null window");

    auto application = Application::create(Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr,
                         "background blur test requires a Wayland session\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    libliui_core_application *raw = application->native_handle();
    check(raw != nullptr && raw->wayland != nullptr,
          "Wayland application exposes its display state");
    if (raw == nullptr || raw->wayland == nullptr) {
        return 1;
    }
    const bool protocol = raw->wayland->display.background_effect != nullptr;
    const bool capability =
        raw->wayland->display.background_blur_available();
    const bool supported = protocol && capability;
    std::printf("background effect protocol=%s blur=%s\n",
                protocol ? "present" : "absent",
                capability ? "available" : "unavailable");

    Window::Callbacks callbacks;
    auto window = Window::create(
        *application,
        Window::Options{.width = 320, .height = 200,
                        .title = "background blur test"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    Window *window_ptr = &*window;
    libliui_core_application *native_app = raw;
    check(!window_ptr->set_background_blur_radius(-1.0f).has_value(),
          "negative blur radius is rejected");
    check(!window_ptr->set_background_blur_radius(
               std::numeric_limits<float>::quiet_NaN())
               .has_value(),
          "NaN blur radius is rejected");

    bool initial_inactive = false;
    bool request_ok = false;
    bool active_while_opaque = true;
    bool transparent_ok = false;
    bool active_when_transparent = false;
    bool disable_ok = false;
    bool active_after_disable = true;
    bool reenable_ok = false;
    bool active_after_reenable = false;
    bool resize_ok = false;
    bool active_after_resize = false;
    bool maximize_ok = false;
    bool active_after_maximize = false;
    bool restore_ok = false;
    bool active_after_restore = false;
    bool opaque_again_ok = false;
    bool active_after_opaque_again = true;
    bool radius_ok = false;
    int radius_applied = -1;
    bool radius_zero_ok = false;
    int radius_applied_zero = -1;

    native_app->loop->after(std::chrono::milliseconds(200), [&] {
        initial_inactive = !window_ptr->background_blur_active();
        check(window_ptr->set_shadow(24, 12).has_value(),
              "blur test can set the shadow margin");
        request_ok = window_ptr->set_background_blur(true).has_value();
        active_while_opaque = window_ptr->background_blur_active();
    });
    native_app->loop->after(std::chrono::milliseconds(450), [&] {
        transparent_ok = window_ptr->set_transparent(true).has_value();
    });
    native_app->loop->after(std::chrono::milliseconds(800), [&] {
        active_when_transparent = window_ptr->background_blur_active();
        disable_ok = window_ptr->set_background_blur(false).has_value();
    });
    native_app->loop->after(std::chrono::milliseconds(1100), [&] {
        active_after_disable = window_ptr->background_blur_active();
        reenable_ok = window_ptr->set_background_blur(true).has_value();
    });
    native_app->loop->after(std::chrono::milliseconds(1400), [&] {
        active_after_reenable = window_ptr->background_blur_active();
        radius_ok = window_ptr->set_background_blur_radius(12.0f).has_value();
        resize_ok = window_ptr->set_size(360, 220).has_value();
    });
    native_app->loop->after(std::chrono::milliseconds(1750), [&] {
        active_after_resize = window_ptr->background_blur_active();
        radius_applied = window_ptr->native_handle()
                             ->native->background_blur_applied_radius();
        maximize_ok = window_ptr->toggle_maximize().has_value();
    });
    native_app->loop->after(std::chrono::milliseconds(2200), [&] {
        active_after_maximize = window_ptr->background_blur_active();
        radius_zero_ok =
            window_ptr->set_background_blur_radius(0.0f).has_value();
        restore_ok = window_ptr->toggle_maximize().has_value();
    });
    native_app->loop->after(std::chrono::milliseconds(2650), [&] {
        active_after_restore = window_ptr->background_blur_active();
        radius_applied_zero = window_ptr->native_handle()
                                  ->native->background_blur_applied_radius();
        opaque_again_ok = window_ptr->set_transparent(false).has_value();
    });
    native_app->loop->after(std::chrono::milliseconds(2950), [&] {
        active_after_opaque_again = window_ptr->background_blur_active();
        if (hold_ms > 0) {
            (void)window_ptr->set_transparent(true);
            (void)window_ptr->set_background_blur(true);
            std::printf("BLUR_HOLD\n");
            std::fflush(stdout);
        } else {
            (void)libliui_core_application_stop(native_app);
        }
    });
    if (hold_ms > 0) {
        native_app->loop->after(
            std::chrono::milliseconds(2950 + hold_ms), [&] {
                (void)libliui_core_application_stop(native_app);
            });
    }

    if (const auto run_result = application->run(); !run_result) {
        std::fprintf(stderr, "application run failed: %.*s\n",
                     static_cast<int>(run_result.error().message.size()),
                     run_result.error().message.data());
        return 1;
    }

    check(initial_inactive, "blur starts inactive");
    check(request_ok, "blur request succeeds");
    check(!active_while_opaque,
          "blur stays inactive while the window is opaque");
    check(transparent_ok, "transparency request succeeds");
    check(active_when_transparent == supported,
          "blur is active only with transparency and compositor capability");
    check(disable_ok, "blur disable succeeds");
    check(!active_after_disable, "disabling blur clears the active state");
    check(reenable_ok, "blur re-enable succeeds");
    check(active_after_reenable == supported,
          "re-enabled blur follows transparency and capability");
    check(resize_ok, "window resize succeeds");
    check(active_after_resize == supported,
          "blur stays effective after a resize");
    check(maximize_ok, "maximize request succeeds");
    check(active_after_maximize == supported,
          "blur stays effective after maximizing");
    check(restore_ok, "restore request succeeds");
    check(active_after_restore == supported,
          "blur stays effective after restoring");
    check(radius_ok, "blur corner radius request succeeds");
    check(radius_applied == (supported ? 12 : 0),
          "blur region applies the rounded corner radius after resize");
    check(radius_zero_ok, "blur corner radius reset succeeds");
    check(radius_applied_zero == 0,
          "zero radius restores the full rectangular blur region");
    check(opaque_again_ok, "opaque restore succeeds");
    check(!active_after_opaque_again,
          "making the window opaque clears blur without an explicit disable");

    if (failures != 0) {
        std::fprintf(stderr, "%d background blur check(s) failed\n", failures);
        return 1;
    }
    std::printf("Core background blur test passed\n");
    return 0;
}
