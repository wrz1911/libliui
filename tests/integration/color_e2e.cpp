#include <atomic>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

int main(int argc, char **argv) {
    std::optional<libliui::core::ColorMode> target;
    bool custom = false;
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--require-wayland") {
            require_wayland = true;
        } else if (arg == "--mode" && i + 1 < argc) {
            const std::string_view mode = argv[++i];
            if (mode == "scrgb") {
                target = libliui::core::ColorMode::scrgb_linear;
            } else if (mode == "bt2100") {
                target = libliui::core::ColorMode::bt2100_pq;
            } else if (mode == "display-p3") {
                target = libliui::core::ColorMode::display_p3;
            } else if (mode == "custom") {
                target = libliui::core::ColorMode::custom;
                custom = true;
            }
        }
    }
    if (!target) {
        std::fprintf(stderr,
                     "usage: %s --mode scrgb|bt2100|display-p3|custom [--require-wayland]\n",
                     argv[0]);
        return 2;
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
    std::atomic<bool> saw_applied{false};
    std::atomic<bool> saw_failed{false};
    std::optional<libliui::core::Window> window;
    libliui::core::Window::Callbacks callbacks;
    callbacks.color = [&](const libliui::core::ColorEvent &event) {
        std::fprintf(stderr, "color mode=%u type=%u cause=%u\n",
                     static_cast<unsigned>(event.mode),
                     static_cast<unsigned>(event.type), event.cause);
        if (event.type == libliui::core::ColorEventType::applied) {
            saw_applied.store(true);
            if (window) {
                (void)window->request_frame();
            }
        } else {
            saw_failed.store(true);
        }
        (void)application->stop();
    };
    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 400, .height = 300,
                                       .title = "libliui color e2e"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    window.emplace(std::move(*created));
    const auto requested =
        custom
            ? window->set_color_description(libliui::core::ColorDescription{
                  .primaries = LIBLIUI_CORE_COLOR_PRIMARIES_SRGB,
                  .transfer = LIBLIUI_CORE_COLOR_TRANSFER_GAMMA22,
                  .has_luminances = true,
                  .min_luminance_x10000 = 2000,
                  .max_luminance = 80,
                  .reference_luminance = 80})
            : window->set_color_mode(*target);
    if (!requested) {
        std::fprintf(stderr, "set_color_mode failed: %s\n",
                     requested.error().message.data());
        return 1;
    }
    std::jthread timeout([&](std::stop_token stop) {
        for (int i = 0; i < 200 && !stop.stop_requested(); ++i) {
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
    if (!saw_applied.load() || saw_failed.load()) {
        std::fprintf(stderr,
                     "color mode did not apply: applied=%d failed=%d\n",
                     saw_applied.load(), saw_failed.load());
        return 1;
    }
    std::printf("color e2e: mode applied\n");
    return 0;
}
