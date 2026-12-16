#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/media/ui.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/theme.hpp"

int main() {
    using namespace libliui;
    auto application =
        core::Application::create(core::Backend::Wayland);
    if (!application) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    auto theme = ui::Theme::create(ui::ThemeKind::light);
    if (!theme) {
        std::fprintf(stderr, "theme creation failed\n");
        return 1;
    }
    std::atomic<bool> measured{false};
    std::atomic<bool> drawn{false};
    core::Window::Callbacks callbacks;
    callbacks.frame = [&](core::Canvas &core_canvas) {
        ui::Canvas canvas(core_canvas, *theme);
        const media::NowPlayingDesc desc{
            .title = "Now Playing",
            .artist = "Test Artist",
            .progress = 0.5f};
        const auto size = media::measure_now_playing(canvas, desc);
        measured.store(size && size->width == 320.0f && size->height > 0.0f);
        if (size) {
            drawn.store(media::draw_now_playing(
                            canvas,
                            core::Rect{40.0f, 40.0f, 320.0f, size->height},
                            desc)
                            .has_value());
        }
        (void)application->stop();
    };
    auto window = core::Window::create(
        *application,
        core::Window::Options{.width = 400, .height = 200,
                              .title = "media ui test"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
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
    if (!run || !measured.load() || !drawn.load()) {
        std::fprintf(stderr, "media ui draw failed\n");
        return 1;
    }
    std::printf("media ui now playing: drawn\n");
    return 0;
}
