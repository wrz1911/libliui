#include <array>
#include <cstddef>
#include <cstdio>
#include <string_view>

#include "libliui/core/application.hpp"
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
    libliui::core::Window::Callbacks callbacks;
    callbacks.frame = [](libliui::core::Canvas &) {};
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
