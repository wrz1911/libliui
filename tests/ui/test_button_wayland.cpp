#include <chrono>
#include <cstdio>
#include <optional>
#include <string_view>
#include <thread>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/slider.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/ui/toggle.hpp"

namespace {

struct Results {
    bool frame = false;
    bool measured = false;
    bool drawn = false;
    bool invalid_height = false;
    bool invalid_rect = false;
    bool toggle_drawn = false;
    bool slider_drawn = false;
};

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        }
    }

    using namespace libliui;

    auto application = core::Application::create(core::Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "button test requires a Wayland session\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    auto theme = ui::Theme::create(ui::ThemeKind::light);
    if (!theme) {
        std::fprintf(stderr, "theme creation failed\n");
        return 1;
    }

    Results results;
    core::Window::Callbacks callbacks;
    callbacks.frame = [&](core::Canvas &core_canvas) {
        if (results.frame) {
            return;
        }
        results.frame = true;
        ui::Canvas canvas(core_canvas, *theme);
        const ui::ButtonDesc primary{
            .label = "Public button",
            .icon = "search",
            .kind = ui::ButtonKind::primary,
            .state = ui::ButtonState::focused,
        };
        auto measured = ui::measure_button(canvas, primary);
        results.measured =
            measured.has_value() && measured->width > 0.0f &&
            measured->height == 40.0f;
        results.drawn =
            ui::draw_button(canvas, core::Rect{40.0f, 40.0f, 180.0f, 40.0f},
                            primary)
                .has_value();
        results.drawn =
            results.drawn &&
            ui::draw_button(
                canvas, core::Rect{40.0f, 96.0f, 160.0f, 40.0f},
                ui::ButtonDesc{.label = "Secondary",
                               .kind = ui::ButtonKind::secondary,
                               .state = ui::ButtonState::hovered |
                                        ui::ButtonState::focused})
                .has_value();
        results.drawn =
            results.drawn &&
            ui::draw_button(
                canvas, core::Rect{40.0f, 152.0f, 160.0f, 40.0f},
                ui::ButtonDesc{.label = "Ghost",
                               .icon = "search",
                               .kind = ui::ButtonKind::ghost,
                               .state = ui::ButtonState::pressed})
                .has_value();
        results.drawn =
            results.drawn &&
            ui::draw_button(
                canvas, core::Rect{40.0f, 208.0f, 160.0f, 40.0f},
                ui::ButtonDesc{.label = "Disabled",
                               .kind = ui::ButtonKind::secondary,
                               .state = ui::ButtonState::disabled})
                .has_value();
        auto bad = primary;
        bad.height = -1.0f;
        results.invalid_height = !ui::measure_button(canvas, bad).has_value();
        results.invalid_rect =
            !ui::draw_button(canvas, core::Rect{0.0f, 0.0f, 0.0f, 40.0f},
                             primary)
                 .has_value();
        results.toggle_drawn =
            ui::draw_toggle(canvas, core::Rect{240.0f, 40.0f, 49.0f, 28.0f},
                            ui::ToggleDesc{.on = true,
                                           .state =
                                               ui::ToggleState::focused})
                .has_value() &&
            ui::draw_toggle(canvas, core::Rect{240.0f, 88.0f, 49.0f, 28.0f},
                            ui::ToggleDesc{.on = false,
                                           .state =
                                               ui::ToggleState::disabled})
                .has_value();
        results.slider_drawn =
            ui::draw_slider(canvas, core::Rect{240.0f, 136.0f, 160.0f, 28.0f},
                            ui::SliderDesc{.value = 0.65f,
                                           .accent = true,
                                           .state =
                                               ui::SliderState::focused})
                .has_value() &&
            ui::draw_slider(canvas, core::Rect{240.0f, 184.0f, 160.0f, 28.0f},
                            ui::SliderDesc{.value = 0.25f,
                                           .accent = false,
                                           .state =
                                               ui::SliderState::disabled})
                .has_value();
    };

    auto window = core::Window::create(
        *application,
        core::Window::Options{.width = 400, .height = 300,
                              .title = "button test"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    std::optional<std::jthread> quit_thread;
    quit_thread.emplace([&application] {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        (void)application->stop();
    });
    const auto run = application->run();
    quit_thread->join();
    if (!run) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }
    int failures = 0;
    if (!results.frame) {
        std::fprintf(stderr, "FAIL: frame callback\n");
        ++failures;
    }
    if (!results.measured) {
        std::fprintf(stderr, "FAIL: button measure\n");
        ++failures;
    }
    if (!results.drawn) {
        std::fprintf(stderr, "FAIL: button draw\n");
        ++failures;
    }
    if (!results.invalid_height) {
        std::fprintf(stderr, "FAIL: invalid height\n");
        ++failures;
    }
    if (!results.invalid_rect) {
        std::fprintf(stderr, "FAIL: invalid rect\n");
        ++failures;
    }
    if (!results.toggle_drawn) {
        std::fprintf(stderr, "FAIL: toggle draw\n");
        ++failures;
    }
    if (!results.slider_drawn) {
        std::fprintf(stderr, "FAIL: slider draw\n");
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}
