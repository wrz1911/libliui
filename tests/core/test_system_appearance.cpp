#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <string_view>

#include "core/loop.hpp"
#include "core/system_appearance.hpp"

int main(int argc, char **argv) {
    bool require_portal = false;
    bool watch = false;
    unsigned wait_ms = 2000;
    int expect_reduced = -1;
    int expect_contrast = -1;
    int expect_color_scheme = -1;
    int expect_changes = -1;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--require-portal") {
            require_portal = true;
        } else if (arg == "--watch") {
            watch = true;
        } else if (arg == "--wait-ms" && i + 1 < argc) {
            wait_ms = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--expect-reduced-motion" && i + 1 < argc) {
            expect_reduced = static_cast<int>(std::strtol(argv[++i], nullptr, 10));
        } else if (arg == "--expect-contrast" && i + 1 < argc) {
            expect_contrast = static_cast<int>(std::strtol(argv[++i], nullptr, 10));
        } else if (arg == "--expect-color-scheme" && i + 1 < argc) {
            expect_color_scheme = static_cast<int>(std::strtol(argv[++i], nullptr, 10));
        } else if (arg == "--expect-changes" && i + 1 < argc) {
            expect_changes = static_cast<int>(std::strtol(argv[++i], nullptr, 10));
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", argv[i]);
            return 2;
        }
    }
    const auto appearance = libliui::system::read_appearance();
    if (!appearance) {
        if (require_portal) {
            std::fprintf(stderr, "system appearance portal unavailable\n");
            return 1;
        }
        std::printf("SKIP: no system appearance portal\n");
        return 0;
    }
    std::printf("reduced-motion=%d contrast=%d color-scheme=%u\n",
                appearance->reduced_motion ? 1 : 0,
                appearance->high_contrast ? 1 : 0, appearance->color_scheme);
    if (watch) {
        libliui::Loop loop;
        libliui::system::Appearance current = *appearance;
        unsigned changes = 0;
        auto watcher = libliui::system::AppearanceWatcher::create(
            loop, current, [&](libliui::system::Appearance next) {
                current = next;
                ++changes;
                std::printf("changed[%u] reduced-motion=%d contrast=%d color-scheme=%u\n",
                            changes, next.reduced_motion ? 1 : 0,
                            next.high_contrast ? 1 : 0, next.color_scheme);
                std::fflush(stdout);
            });
        if (!watcher) {
            if (require_portal) {
                std::fprintf(stderr, "system appearance watcher unavailable\n");
                return 1;
            }
            std::printf("SKIP: no system appearance watcher\n");
            return 0;
        }
        loop.after(std::chrono::milliseconds(wait_ms), [&] {
            loop.quit();
        });
        loop.run();
        std::printf("final reduced-motion=%d contrast=%d color-scheme=%u changes=%u\n",
                    current.reduced_motion ? 1 : 0,
                    current.high_contrast ? 1 : 0, current.color_scheme, changes);
        if (expect_reduced >= 0 && (current.reduced_motion ? 1 : 0) != expect_reduced) {
            return 1;
        }
        if (expect_contrast >= 0 && (current.high_contrast ? 1 : 0) != expect_contrast) {
            return 1;
        }
        if (expect_color_scheme >= 0 &&
            current.color_scheme != static_cast<std::uint32_t>(expect_color_scheme)) {
            return 1;
        }
        if (expect_changes >= 0 && static_cast<int>(changes) != expect_changes) {
            return 1;
        }
    }
    return 0;
}
