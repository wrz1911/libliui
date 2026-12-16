#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "core/loop.hpp"
#include "gfx/context.hpp"
#include "gfx/renderer.hpp"
#include "text/atlas.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/layout.hpp"
#include "ui/painter.hpp"
#include "ui/types.hpp"
#include "wl/display.hpp"
#include "wl/window.hpp"

namespace {

using libliui::Loop;
using libliui::gfx::Kind;
using libliui::gfx::Prim;
using libliui::gfx::Renderer;
using libliui::gfx::Target;
using libliui::ui::Color;
using libliui::ui::Painter;
using libliui::ui::Rect;
using libliui::ui::TextStyle;
using libliui::wl::Window;

struct Metrics {
    float scale = 0.0f;
    int width = 0;
    int height = 0;
    int width_class = 0;
    std::size_t columns = 0;
    std::size_t glyphs = 0;
    float glyph_height = 0.0f;
};

void print_metrics(const char *label, const std::optional<Metrics> &metrics) {
    if (!metrics) {
        std::fprintf(stderr, "%s: <none>\n", label);
        return;
    }
    std::fprintf(stderr, "%s: scale=%.3f width=%d height=%d class=%d columns=%zu glyphs=%zu glyph_h=%.2f\n",
                 label, metrics->scale, metrics->width, metrics->height, metrics->width_class,
                 metrics->columns, metrics->glyphs, metrics->glyph_height);
}

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    std::optional<float> expected_scale;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--require-wayland") {
            require_wayland = true;
        } else if (arg == "--expect-scale" && i + 1 < argc) {
            expected_scale = std::strtof(argv[++i], nullptr);
        }
    }
    if (!expected_scale) {
        std::fprintf(stderr, "usage: %s --expect-scale N [--require-wayland]\n", argv[0]);
        return 2;
    }
    if ((std::getenv("WAYLAND_DISPLAY") == nullptr) && (std::getenv("WAYLAND_SOCKET") == nullptr)) {
        if (require_wayland) {
            std::fprintf(stderr, "runtime scale test requires a Wayland session\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    try {
        Loop loop;
        libliui::wl::Display display(loop);
        libliui::gfx::Context gpu(display.display);
        Renderer renderer(gpu);
        libliui::text::Fonts fonts{libliui::text::FontSpec{}};
        libliui::text::Shaper shaper{fonts};
        libliui::text::Atlas atlas{renderer, fonts};
        Painter painter{atlas, shaper, fonts};

        bool dirty = true;
        bool render_scheduled = false;
        bool finished = false;
        bool timed_out = false;
        bool passed = false;
        std::optional<Metrics> before;
        std::optional<Metrics> after;
        std::unique_ptr<Window> window;
        Target *target = nullptr;
        std::function<void()> schedule_render;
        std::function<void()> render_frame;

        Window::Callbacks callbacks{
            .configure =
                [&](std::optional<bool>) {
                    dirty = true;
                    if (window && schedule_render) {
                        schedule_render();
                    }
                },
            .close =
                [&] {
                    loop.quit();
                },
            .frame =
                [&] {
                    if (dirty) {
                        schedule_render();
                    }
                },
            .pointer = [](const libliui::wl::PointerEvent &) {},
            .key =
                [&](const libliui::wl::KeyEvent &event) {
                    if (event.pressed && event.keysym == XKB_KEY_Escape) {
                        loop.quit();
                    }
                },
            .focus = [](bool) {},
            .text_input = [](const libliui::wl::TextInputEvent &) {},
        };

        window = std::make_unique<Window>(display, std::move(callbacks), 900, 650);
        window->set_title("libliui runtime scale test");
        target = renderer.create_target(display.display, window->surface());
        window->set_fullscreen(true);

        render_frame = [&] {
            if (!window || target == nullptr) {
                return;
            }
            dirty = false;
            const std::uint32_t bw = window->buffer_width();
            const std::uint32_t bh = window->buffer_height();
            if (bw == 0 || bh == 0) {
                return;
            }
            renderer.resize(*target, bw, bh);
            atlas.begin_frame();
            shaper.begin_frame(libliui::text::Shaper::Surface::window);
            const float scale = static_cast<float>(window->scale());
            painter.begin(scale, static_cast<float>(window->margin()),
                          static_cast<float>(window->margin()));

            const float width = static_cast<float>(window->width());
            const float height = static_cast<float>(window->height());
            painter.rect({0, 0, width, height}, Color{0.08f, 0.10f, 0.13f, 1.0f});
            const TextStyle style{.size = 18.0f,
                                  .color = Color{0.90f, 0.92f, 0.96f, 1.0f}};
            painter.text(24.0f, 80.0f, "RuntimeScale 123", style);

            Metrics metrics;
            metrics.scale = scale;
            metrics.width = window->width();
            metrics.height = window->height();
            const float available = std::max(0.0f, width - 48.0f);
            metrics.width_class =
                static_cast<int>(libliui::ui::layout::width_class(available));
            const std::array<libliui::ui::layout::Item, 2> items{{
                {.height = 120.0f},
                {.height = 120.0f},
            }};
            libliui::ui::layout::GridOptions options;
            options.min_cell_width = 460.0f;
            options.gap = 20.0f;
            options.row_gap = 20.0f;
            const auto grid = libliui::ui::layout::grid(
                Rect{24.0f, 120.0f, available, std::max(0.0f, height - 144.0f)},
                items, options);
            if (grid.rects.size() == 2) {
                metrics.columns =
                    std::abs(grid.rects[0].y - grid.rects[1].y) < 0.01f ? 2 : 1;
            }
            for (const Prim &prim : painter.prims()) {
                if (prim.info[0] == static_cast<std::uint32_t>(Kind::glyph)) {
                    ++metrics.glyphs;
                    metrics.glyph_height =
                        std::max(metrics.glyph_height, prim.rect[3]);
                }
            }

            const bool at_target =
                std::abs(scale - *expected_scale) < 0.01f;
            if (window->fullscreen() && metrics.glyphs > 0 && !finished) {
                if (at_target) {
                    if (!after) {
                        after = metrics;
                    }
                } else if (!before) {
                    before = metrics;
                }
                if (before && after) {
                    passed = before->scale < after->scale &&
                             before->width != after->width &&
                             before->width_class != after->width_class &&
                             before->columns != after->columns &&
                             after->glyph_height > before->glyph_height + 0.5f;
                    finished = true;
                }
            }

            const std::array<float, 4> clear{0.0f, 0.0f, 0.0f, 1.0f};
            renderer.draw(*target, painter.prims(), clear, [&] {
                window->prepare_present();
            });
            if (finished) {
                loop.quit();
            } else if (dirty) {
                schedule_render();
            }
        };

        schedule_render = [&] {
            dirty = true;
            if (!window || target == nullptr || render_scheduled || window->frame_pending()) {
                return;
            }
            render_scheduled = true;
            loop.defer([&] {
                render_scheduled = false;
                if (!dirty || !window || target == nullptr || window->frame_pending()) {
                    return;
                }
                render_frame();
            });
        };

        loop.after(std::chrono::seconds(10), [&] {
            if (!finished) {
                timed_out = true;
                loop.quit();
            }
        });
        schedule_render();
        loop.run();

        if (target != nullptr) {
            renderer.destroy_target(target);
            target = nullptr;
        }
        window.reset();

        if (!passed) {
            std::fprintf(stderr, "runtime scale test failed%s\n",
                         timed_out ? " (timeout)" : "");
            print_metrics("before", before);
            print_metrics("after", after);
            return 1;
        }
        std::printf("runtime scale test passed: %.2fx -> %.2fx, logical width %d -> %d, "
                    "columns %zu -> %zu, glyph height %.2f -> %.2f\n",
                    before->scale, after->scale, before->width, after->width,
                    before->columns, after->columns, before->glyph_height,
                    after->glyph_height);
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "runtime scale test failed: %s\n", error.what());
        return 1;
    }
}
