#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

int main(int argc, char **argv) {
    bool require_color = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-color") {
            require_color = true;
        }
    }
    auto application = libliui::core::Application::create(
        libliui::core::Backend::Wayland);
    if (!application) {
        if (require_color) {
            std::fprintf(stderr, "color smoke requires Wayland\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    std::vector<libliui::core::ColorEvent> events;
    libliui::core::Window::Callbacks callbacks;
    callbacks.color = [&](const libliui::core::ColorEvent &event) {
        events.push_back(event);
    };
    auto window = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{
            .width = 320, .height = 200, .title = "color smoke"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "color window creation failed\n");
        return 1;
    }

    libliui::core::ColorMode requested = libliui::core::ColorMode::default_mode;
    bool submitted = false;
    std::ifstream input("/usr/share/ghostscript/iccprofiles/srgb.icc",
                        std::ios::binary);
    std::vector<std::uint8_t> icc;
    if (input) {
        icc.assign(std::istreambuf_iterator<char>(input),
                   std::istreambuf_iterator<char>());
    }
    if (!icc.empty()) {
        auto result = window->set_color_icc(std::span<const std::byte>(
            reinterpret_cast<const std::byte *>(icc.data()), icc.size()));
        if (result) {
            requested = libliui::core::ColorMode::icc;
            submitted = true;
            std::printf("submitted sRGB ICC profile (%zu bytes)\n", icc.size());
        }
    }
    if (!submitted) {
        for (const auto mode : {libliui::core::ColorMode::display_p3,
                                libliui::core::ColorMode::scrgb_linear,
                                libliui::core::ColorMode::bt2100_pq}) {
            if (window->set_color_mode(mode)) {
                requested = mode;
                submitted = true;
                std::printf("submitted parametric color mode %u\n",
                            static_cast<unsigned>(mode));
                break;
            }
        }
    }
    if (!submitted) {
        if (require_color) {
            std::fprintf(stderr,
                         "color-management-v1/ICC is required but unavailable\n");
            return 1;
        }
        std::printf("SKIP: no supported color-management-v1 description\n");
        return 0;
    }

    libliui_core_application *raw = application->native_handle();
    std::thread stopper([raw] {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        (void)libliui_core_application_stop(raw);
    });
    auto run = application->run();
    stopper.join();
    if (!run) {
        std::fprintf(stderr, "color event loop failed\n");
        return 1;
    }
    if (events.empty()) {
        std::fprintf(stderr, "compositor returned no color description result\n");
        return 1;
    }
    const auto &event = events.back();
    if (event.type != libliui::core::ColorEventType::applied ||
        event.mode != requested) {
        std::fprintf(stderr, "color description rejected: mode=%u cause=%u\n",
                     static_cast<unsigned>(event.mode), event.cause);
        return 1;
    }
    std::printf("compositor applied color mode %u\n",
                static_cast<unsigned>(event.mode));
    std::printf("Wayland color-management smoke passed\n");
    return 0;
}
