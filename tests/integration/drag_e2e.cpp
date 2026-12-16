#include <atomic>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>

#include "libliui/core/application.hpp"
#include "libliui/core/input.hpp"
#include "libliui/core/window.hpp"

int main(int argc, char **argv) {
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        }
    }
    auto application =
        libliui::core::Application::create(libliui::core::Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "Wayland application creation failed\n");
            return 1;
        }
        std::printf("SKIP: Wayland unavailable\n");
        return 0;
    }
    std::atomic<bool> pressed{false};
    std::atomic<bool> released{false};
    std::atomic<bool> saw_press{false};
    std::atomic<bool> saw_outside_motion{false};
    std::atomic<bool> saw_release{false};
    std::atomic<bool> b_during_drag{false};
    std::atomic<bool> b_after_release{false};
    auto stop_if_done = [&] {
        if (saw_press.load() && saw_outside_motion.load() &&
            released.load() && b_after_release.load()) {
            (void)application->stop();
        }
    };
    libliui::core::Window::Callbacks b_callbacks;
    b_callbacks.pointer = [&](const libliui::core::PointerEvent &event) {
        std::fprintf(stderr, "B pointer type=%u x=%.1f y=%.1f\n",
                     static_cast<unsigned>(event.type), event.x, event.y);
        if (pressed.load() && !released.load()) {
            b_during_drag.store(true);
        }
        if (released.load()) {
            b_after_release.store(true);
            stop_if_done();
        }
    };
    auto background = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 1000, .height = 800,
                                       .title = "libliui drag e2e B"},
        std::move(b_callbacks));
    if (!background) {
        std::fprintf(stderr, "background window creation failed\n");
        return 1;
    }
    (void)background->set_fullscreen(true);
    libliui::core::Window::Callbacks a_callbacks;
    a_callbacks.pointer = [&](const libliui::core::PointerEvent &event) {
        std::fprintf(stderr, "A pointer type=%u x=%.1f y=%.1f\n",
                     static_cast<unsigned>(event.type), event.x, event.y);
        if (event.type == libliui::core::PointerEventType::press) {
            pressed.store(true);
            saw_press.store(true);
        }
        if (event.type == libliui::core::PointerEventType::move &&
            pressed.load() && !released.load() &&
            (event.x < -0.5f || event.y < -0.5f || event.x > 800.5f ||
             event.y > 800.5f)) {
            saw_outside_motion.store(true);
        }
        if (event.type == libliui::core::PointerEventType::release) {
            released.store(true);
            saw_release.store(true);
            stop_if_done();
        }
    };
    auto foreground = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 800, .height = 800,
                                       .title = "libliui drag e2e A"},
        std::move(a_callbacks));
    if (!foreground) {
        std::fprintf(stderr, "foreground window creation failed\n");
        return 1;
    }
    std::jthread timeout([&](std::stop_token stop) {
        for (int i = 0; i < 320 && !stop.stop_requested(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (!stop.stop_requested()) {
            (void)application->stop();
        }
    });
    const auto run = application->run();
    timeout.request_stop();
    timeout.join();
    if (!run) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }
    if (!saw_press.load() || !saw_outside_motion.load() ||
        !saw_release.load() || !b_after_release.load() ||
        b_during_drag.load()) {
        std::fprintf(stderr,
                     "drag missing: press=%d outside=%d release=%d "
                     "b_after_release=%d b_during_drag=%d\n",
                     saw_press.load(), saw_outside_motion.load(),
                     saw_release.load(), b_after_release.load(),
                     b_during_drag.load());
        return 1;
    }
    std::printf(
        "drag e2e: implicit grab kept A focused across windows and released to B\n");
    return 0;
}
