#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>

#include "libliui/core/application.hpp"
#include "libliui/core/input.hpp"
#include "libliui/core/window.hpp"

namespace {

enum class Mode {
    lock,
    confine,
};

} // namespace

int main(int argc, char **argv) {
    std::optional<Mode> mode;
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        } else if (std::string_view(argv[i]) == "--mode" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            if (value == "lock") {
                mode = Mode::lock;
            } else if (value == "confine") {
                mode = Mode::confine;
            }
        }
    }
    if (!mode) {
        std::fprintf(stderr,
                     "usage: %s --mode lock|confine [--require-wayland]\n",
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
    std::optional<libliui::core::Window> window;
    std::atomic<bool> saw_enter{false};
    std::atomic<bool> constraint_requested{false};
    std::atomic<bool> saw_locked{false};
    std::atomic<bool> saw_confined{false};
    std::atomic<bool> saw_relative{false};
    std::atomic<std::uint32_t> post_confine_moves{0};
    std::atomic<bool> bounds_ok{true};
    std::atomic<bool> failed{false};
    libliui::core::Window::Callbacks callbacks;
    callbacks.pointer = [&](const libliui::core::PointerEvent &event) {
        std::fprintf(stderr, "pointer type=%u x=%.1f y=%.1f rel=%.1f,%.1f\n",
                     static_cast<unsigned>(event.type), event.x, event.y,
                     event.relative_x, event.relative_y);
        if (event.type == libliui::core::PointerEventType::enter) {
            saw_enter.store(true);
            if (!constraint_requested.exchange(true) && window) {
                const auto constraint =
                    *mode == Mode::lock
                        ? libliui::core::PointerConstraint::locked
                        : libliui::core::PointerConstraint::confined;
                if (!window->set_pointer_constraint(constraint)) {
                    std::fprintf(stderr, "set_pointer_constraint failed\n");
                    failed.store(true);
                    (void)application->stop();
                }
            }
        }
        if (*mode == Mode::lock &&
            event.type == libliui::core::PointerEventType::relative_motion &&
            (event.relative_x != 0.0f || event.relative_y != 0.0f)) {
            saw_relative.store(true);
        }
        if (*mode == Mode::confine && saw_confined.load() &&
            event.type == libliui::core::PointerEventType::move) {
            post_confine_moves.fetch_add(1);
            if (event.x < -1.0f || event.y < -1.0f || event.x > 801.0f ||
                event.y > 601.0f) {
                bounds_ok.store(false);
            }
        }
    };
    callbacks.pointer_constraint =
        [&](const libliui::core::PointerConstraintEvent &event) {
            std::fprintf(stderr, "pointer constraint type=%u\n",
                         static_cast<unsigned>(event.type));
            if (*mode == Mode::lock &&
                event.type ==
                    libliui::core::PointerConstraintEventType::locked) {
                saw_locked.store(true);
            }
            if (*mode == Mode::confine &&
                event.type ==
                    libliui::core::PointerConstraintEventType::confined) {
                saw_confined.store(true);
            }
        };
    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 800, .height = 600,
                                       .title = "libliui pointer e2e"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    window.emplace(std::move(*created));
    std::jthread stopper([&](std::stop_token stop) {
        for (int i = 0; i < 320 && !stop.stop_requested(); ++i) {
            if (constraint_requested.load()) {
                for (int j = 0; j < 80 && !stop.stop_requested(); ++j) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(25));
                }
                if (!stop.stop_requested()) {
                    (void)application->stop();
                }
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (!stop.stop_requested()) {
            (void)application->stop();
        }
    });
    const auto run = application->run();
    stopper.request_stop();
    stopper.join();
    if (!run) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }
    if (failed.load()) {
        return 1;
    }
    if (*mode == Mode::lock) {
        if (!saw_enter.load() || !saw_locked.load() ||
            !saw_relative.load()) {
            std::fprintf(stderr,
                         "lock missing: enter=%d locked=%d relative=%d\n",
                         saw_enter.load(), saw_locked.load(),
                         saw_relative.load());
            return 1;
        }
        std::printf("pointer lock e2e: locked + relative motion received\n");
    } else {
        if (!saw_enter.load() || !saw_confined.load() ||
            post_confine_moves.load() == 0 || !bounds_ok.load()) {
            std::fprintf(stderr,
                         "confine missing: enter=%d confined=%d moves=%u "
                         "bounds_ok=%d\n",
                         saw_enter.load(), saw_confined.load(),
                         post_confine_moves.load(), bounds_ok.load());
            return 1;
        }
        std::printf("pointer confine e2e: confined + bounded motion received\n");
    }
    return 0;
}
