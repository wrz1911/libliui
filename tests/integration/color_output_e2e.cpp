#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <thread>

#include "libliui/core/application.hpp"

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
    const auto count = application->output_count();
    if (!count || *count == 0) {
        std::fprintf(stderr, "no Wayland outputs\n");
        return 1;
    }
    const auto name = application->output_name(0);
    if (!name) {
        std::fprintf(stderr, "output name failed\n");
        return 1;
    }
    std::fprintf(stderr, "output count=%u name=%.*s\n", *count,
                 static_cast<int>(name->size()),
                 name->empty() ? "" : name->data());
    std::atomic<bool> saw_ready{false};
    std::atomic<bool> saw_failed{false};
    std::atomic<std::uint32_t> fields{0};
    const auto requested = application->query_output_color(
        0, [&](const libliui::core::OutputColorEvent &event) {
            std::fprintf(stderr,
                         "output color ready=%d cause=%u fields=0x%x "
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
        std::fprintf(stderr, "query_output_color failed\n");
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
                     "output color missing: ready=%d failed=%d fields=0x%x\n",
                     saw_ready.load(), saw_failed.load(), fields.load());
        return 1;
    }
    std::printf("output color query e2e: ready with information\n");
    return 0;
}
