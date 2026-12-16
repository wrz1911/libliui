#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

int main(int argc, char **argv) {
    bool require_wayland = false;
    std::optional<std::string> icc_path;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        } else if (std::string_view(argv[i]) == "--icc" &&
                   i + 1 < argc) {
            icc_path = argv[++i];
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
    std::atomic<bool> saw_applied{false};
    std::atomic<bool> saw_failed{false};
    libliui::core::Window::Callbacks callbacks;
    callbacks.frame = [](libliui::core::Canvas &) {};
    callbacks.color = [&](const libliui::core::ColorEvent &event) {
        std::fprintf(stderr, "color mode=%u type=%u cause=%u\n",
                     static_cast<unsigned>(event.mode),
                     static_cast<unsigned>(event.type), event.cause);
        if (event.type == libliui::core::ColorEventType::applied) {
            saw_applied.store(true);
        } else {
            saw_failed.store(true);
        }
        (void)application->stop();
    };
    auto window = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 200, .height = 120,
                                       .title = "libliui ICC e2e"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    const std::array<std::byte, 128> invalid_profile{};
    if (window->set_color_icc({}).has_value()) {
        std::fprintf(stderr, "empty ICC profile accepted\n");
        return 1;
    }
    if (icc_path) {
        std::ifstream file(*icc_path, std::ios::binary);
        if (!file) {
            std::fprintf(stderr, "cannot open ICC profile: %s\n",
                         icc_path->c_str());
            return 1;
        }
        const std::string data((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
        if (data.empty() || file.bad()) {
            std::fprintf(stderr, "cannot read ICC profile\n");
            return 1;
        }
        std::vector<std::byte> profile(data.size());
        for (std::size_t i = 0; i < data.size(); ++i) {
            profile[i] = static_cast<std::byte>(
                static_cast<unsigned char>(data[i]));
        }
        const auto submitted = window->set_color_icc(profile);
        if (!submitted) {
            std::fprintf(stderr, "set_color_icc failed: %.*s\n",
                         static_cast<int>(
                             submitted.error().message.size()),
                         submitted.error().message.data());
            return 1;
        }
        std::jthread timeout([&](std::stop_token stop) {
            for (int i = 0; i < 200 && !stop.stop_requested(); ++i) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(25));
            }
            if (!stop.stop_requested()) {
                (void)application->stop();
            }
        });
        const auto run = application->run();
        timeout.request_stop();
        timeout.join();
        if (!run || !saw_applied.load() || saw_failed.load()) {
            std::fprintf(stderr,
                         "ICC profile did not apply: applied=%d failed=%d\n",
                         saw_applied.load(), saw_failed.load());
            return 1;
        }
        std::printf("ICC e2e: applied\n");
        return 0;
    }
    const auto requested =
        window->set_color_icc(std::span<const std::byte>(invalid_profile));
    if (!requested) {
        if (requested.error().code == LIBLIUI_RESULT_UNSUPPORTED) {
            std::printf(
                "SKIP: compositor does not advertise icc_v2_v4 "
                "(ICC success path unverified)\n");
            return 0;
        }
        std::fprintf(stderr, "set_color_icc failed: %.*s\n",
                     static_cast<int>(requested.error().message.size()),
                     requested.error().message.data());
        return 1;
    }
    std::printf(
        "ICC submitted; profile/compositor result unverified in this test\n");
    return 0;
}
