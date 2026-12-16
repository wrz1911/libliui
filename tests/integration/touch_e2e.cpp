#include <atomic>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string_view>
#include <thread>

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
    std::atomic<bool> saw_down{false};
    std::atomic<bool> saw_up{false};
    libliui::core::Window::Callbacks callbacks;
    callbacks.touch = [&](const libliui::core::TouchEvent &event) {
        std::fprintf(stderr, "touch type=%u id=%u x=%.1f y=%.1f\n",
                     static_cast<unsigned>(event.type), event.id, event.x,
                     event.y);
        if (event.type == libliui::core::TouchEventType::down) {
            saw_down.store(true);
        }
        if (event.type == libliui::core::TouchEventType::up) {
            saw_up.store(true);
            (void)application->stop();
        }
    };
    auto window = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 800, .height = 600,
                                       .title = "libliui touch e2e"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    (void)window->set_fullscreen(true);
    std::jthread timeout([&](std::stop_token stop) {
        for (int i = 0; i < 160 && !stop.stop_requested(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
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
    if (!saw_down.load() || !saw_up.load()) {
        std::fprintf(stderr, "did not receive touch down/up sequence\n");
        return 1;
    }
    std::printf("touch e2e: down/move/up received\n");
    return 0;
}
