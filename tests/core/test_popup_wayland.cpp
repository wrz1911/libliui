#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

#include <cstdio>
#include <optional>
#include <string_view>
#include <utility>

int main(int argc, char **argv) {
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        }
    }
    auto application = libliui::core::Application::create(
        libliui::core::Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "popup smoke requires Wayland\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    std::optional<libliui::core::Window> parent;
    auto created_parent = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{
            .width = 320, .height = 200, .title = "popup smoke"});
    if (!created_parent) {
        std::fprintf(stderr, "parent creation failed: %s\n",
                     created_parent.error().message.data());
        return 1;
    }
    parent.emplace(std::move(*created_parent));

    libliui::core::Window::PopupOptions placement;
    placement.anchor_x = 20;
    placement.anchor_y = 40;
    placement.anchor_width = 120;
    placement.anchor_height = 32;
    placement.offset_y = 4;
    const libliui::core::Window::Options popup_options{
        .width = 180, .height = 100, .title = "popup"};

    auto invalid_placement = placement;
    invalid_placement.anchor_width = 0;
    auto invalid_popup = libliui::core::Window::create_popup(
        *parent, invalid_placement, popup_options);
    if (invalid_popup ||
        invalid_popup.error().code != LIBLIUI_RESULT_INVALID_ARGUMENT) {
        std::fprintf(stderr, "zero-width popup anchor was not rejected\n");
        return 1;
    }
    invalid_placement = placement;
    invalid_placement.anchor_height = -1;
    invalid_popup = libliui::core::Window::create_popup(
        *parent, invalid_placement, popup_options);
    if (invalid_popup ||
        invalid_popup.error().code != LIBLIUI_RESULT_INVALID_ARGUMENT) {
        std::fprintf(stderr, "negative-height popup anchor was not rejected\n");
        return 1;
    }

    auto created_popup = libliui::core::Window::create_popup(
        *parent, placement, popup_options);
    if (!created_popup) {
        std::fprintf(stderr, "popup creation failed: %s\n",
                     created_popup.error().message.data());
        return 1;
    }
    std::optional<libliui::core::Window> popup;
    popup.emplace(std::move(*created_popup));
    const auto position = popup->popup_position();
    if (!position) {
        std::fprintf(stderr, "popup position query failed\n");
        return 1;
    }
    std::printf("popup configured at %d,%d\n", position->first,
                position->second);
    popup.reset(); // child-first destruction

    libliui::core::Window::PopupOptions constrained = placement;
    constrained.anchor_x = 280;
    constrained.anchor_y = 180;
    constrained.anchor_width = 32;
    constrained.anchor_height = 20;
    created_popup = libliui::core::Window::create_popup(
        *parent, constrained, popup_options);
    if (!created_popup) {
        std::fprintf(stderr, "second popup creation failed\n");
        return 1;
    }
    popup.emplace(std::move(*created_popup));
    const auto adjusted = popup->popup_position();
    if (!adjusted) {
        std::fprintf(stderr, "constrained popup position query failed\n");
        return 1;
    }
    std::printf("constrained popup configured at %d,%d\n", adjusted->first,
                adjusted->second);
    if (adjusted->first == 280 && adjusted->second == 204) {
        std::fprintf(stderr, "compositor did not apply popup constraints\n");
        return 1;
    }
    parent.reset(); // core recursively destroys the native child
    if (popup->native_handle() != nullptr) {
        std::fprintf(stderr, "C++ child handle was not invalidated by parent\n");
        return 1;
    }
    popup.reset(); // must be a no-op, not a second native destroy
    std::printf("xdg-popup Wayland smoke passed\n");
    return 0;
}
