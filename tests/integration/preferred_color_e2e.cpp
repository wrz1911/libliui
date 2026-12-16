#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <thread>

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
    std::atomic<bool> saw_ready{false};
    std::atomic<bool> saw_failed{false};
    std::atomic<std::uint32_t> fields{0};
    libliui::core::Window::Callbacks callbacks;
    callbacks.frame = [](libliui::core::Canvas &) {};
    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 320, .height = 200,
                                       .title = "libliui preferred e2e"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    auto window = std::move(*created);
    const auto requested =
        window.query_preferred_color(
            [&](const libliui::core::PreferredColorEvent &event) {
                std::fprintf(stderr,
                             "preferred color ready=%d cause=%u fields=0x%x "
                             "primaries=%u transfer=%u\n",
                             event.ready ? 1 : 0, event.cause, event.fields,
                             event.primaries_named, event.transfer_named);
                fields.store(event.fields);
                if (event.ready) {
                    saw_ready.store(true);
                } else {
                    saw_failed.store(true);
                }
                (void)application->stop();
            });
    if (!requested) {
        std::fprintf(stderr, "query_preferred_color failed\n");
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
    if (!saw_ready.load() || saw_failed.load() || fields.load() == 0) {
        std::fprintf(stderr,
                     "preferred color missing: ready=%d failed=%d fields=0x%x\n",
                     saw_ready.load(), saw_failed.load(), fields.load());
        return 1;
    }
    std::printf("preferred color query e2e: ready with information\n");
    return 0;
}
