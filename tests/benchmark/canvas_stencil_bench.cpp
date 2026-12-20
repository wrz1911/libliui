// Measures the path-fill mask path added by GPU stencil:
// cache hits, new mask generation, and the CPU fallback for comparison.
// This is an internal benchmark; it does not add public API or ABI.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <vector>

#include "core/loop.hpp"
#include "geom/path.hpp"
#include "geom/path_mask.hpp"
#include "gfx/context.hpp"
#include "gfx/renderer.hpp"
#include "ui/path_mask.hpp"
#include "wl/display.hpp"

namespace {

    int benchmark_scale = 1;

    void fail(const char *message) {
        std::fprintf(stderr, "benchmark failed: %s\n", message);
        std::exit(1);
    }

    template <typename Fn>
    void measure(const char *name, int iterations, Fn &&fn, int warmup = 0) {
        iterations *= benchmark_scale;
        for (int index = 0; index < warmup; ++index) {
            fn(index);
        }
        const auto start = std::chrono::steady_clock::now();
        for (int index = 0; index < iterations; ++index) {
            fn(index);
        }
        const auto end = std::chrono::steady_clock::now();
        const double ms =
            std::chrono::duration<double, std::milli>(end - start).count();
        std::printf("%-36s iterations=%-4d %9.3f ms/iter\n", name,
                    iterations, ms / iterations);
    }

    std::unique_ptr<libliui::geom::Path> make_polygon(
        double extent, int segments, double variant = 0.0) {
        auto path = std::make_unique<libliui::geom::Path>();
        const double center = extent * 0.5 + variant * 1.0e-3;
        const double radius = extent * 0.4;
        constexpr double tau = 6.28318530717958647692;
        for (int index = 0; index < segments; ++index) {
            const double angle =
                tau * static_cast<double>(index) / static_cast<double>(segments);
            const double x = center + std::cos(angle) * radius;
            const double y = center + std::sin(angle) * radius;
            const bool ok = index == 0 ? path->move_to(x, y)
                                       : path->line_to(x, y);
            if (!ok) {
                fail("cannot construct benchmark path");
            }
        }
        if (!path->close()) {
            fail("cannot close benchmark path");
        }
        return path;
    }

    std::vector<std::unique_ptr<libliui::geom::Path>> make_paths(
        double extent, int segments, int count, double variant_base) {
        std::vector<std::unique_ptr<libliui::geom::Path>> paths;
        paths.reserve(static_cast<std::size_t>(count));
        for (int index = 0; index < count; ++index) {
            paths.push_back(
                make_polygon(extent, segments, variant_base + index));
        }
        return paths;
    }

    void require_gpu_stencil(libliui::gfx::Renderer &renderer) {
        // A single triangle with an outside origin exercises the same
        // stencil/cover path used by PathMaskCache.
        const std::vector<float> vertices{
            -1.0f, 1.0f, 1.0f, 1.0f, 0.0f, -1.0f};
        const auto texture = renderer.queue_stencil_mask(
            32, 32, vertices, false);
        if (!texture.has_value() || !renderer.flush_stencil_masks()) {
            fail("GPU stencil mask rendering unavailable");
        }
        renderer.destroy_texture(*texture);
    }

} // namespace

int main(int argc, char **argv) {
    if (argc > 1) {
        const int value = std::atoi(argv[1]);
        if (value > 0) {
            benchmark_scale = value;
        }
    }
    if (std::getenv("WAYLAND_DISPLAY") == nullptr &&
        std::getenv("WAYLAND_SOCKET") == nullptr) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    try {
        libliui::Loop loop;
        libliui::wl::Display display(loop);
        libliui::gfx::Context gpu(display.display);
        libliui::gfx::Renderer renderer(gpu);
        renderer.set_gpu_timing_enabled(true);
        require_gpu_stencil(renderer);
        libliui::ui::PathMaskCache masks{renderer};

        std::printf("libliui GPU stencil path-mask benchmark\n");
        std::printf("%-36s %s\n", "metric", "result");

        constexpr int segments = 64;
        const int miss_count = 64 * benchmark_scale;
        const auto paths_128 =
            make_paths(128.0, segments, miss_count, 1000.0);
        const auto paths_256 =
            make_paths(256.0, segments, miss_count, 2000.0);
        const auto paths_512 =
            make_paths(512.0, segments, miss_count, 3000.0);
        const auto paths_1024 = make_paths(1024.0, segments,
                                           32 * benchmark_scale, 4000.0);
        const auto cached = make_polygon(512.0, segments, 9000.0);
        const auto cache_fill =
            make_paths(128.0, segments, 64, 5000.0);

        // A cache hit only carries the path key lookup; it must not touch the
        // GPU or allocate a mask.
        if (!masks.get(*cached, 1.0).has_value()) {
            fail("cache warm-up failed");
        }
        if (!renderer.flush_stencil_masks()) {
            fail("cache warm-up flush failed");
        }
        measure("fill.cache_hit_512", 1000,
                [&](int) {
                    if (!masks.get(*cached, 1.0).has_value()) {
                        fail("cache hit failed");
                    }
                });

        // Fill the 64-entry cache so every measured miss also exercises the
        // begin_frame eviction path, matching a long-lived cache in a frame.
        for (const auto &path : cache_fill) {
            if (!masks.get(*path, 1.0).has_value()) {
                fail("cache fill failed");
            }
        }
        if (!renderer.flush_stencil_masks()) {
            fail("cache fill flush failed");
        }

        const auto measure_new_paths =
            [&](const char *name, int iterations,
                const std::vector<std::unique_ptr<libliui::geom::Path>>
                    &paths) {
                std::vector<double> gpu_ms;
                measure(name, iterations, [&](int index) {
                    masks.begin_frame();
                    if (!masks.get(*paths[static_cast<std::size_t>(index)],
                                   1.0)
                             .has_value()) {
                        fail("GPU fill mask generation failed");
                    }
                    if (!renderer.flush_stencil_masks()) {
                        fail("GPU fill mask flush failed");
                    }
                    if (const auto measured =
                            renderer.last_stencil_gpu_ms();
                        measured.has_value()) {
                        gpu_ms.push_back(*measured);
                    }
                });
                if (!gpu_ms.empty()) {
                    std::sort(gpu_ms.begin(), gpu_ms.end());
                    const double median =
                        gpu_ms[gpu_ms.size() / 2];
                    std::printf("%-36s gpu_samples=%-4zu gpu_median_ms=%.3f\n",
                                name, gpu_ms.size(), median);
                }
            };
        measure_new_paths("fill.gpu_new_path_128", 64, paths_128);
        measure_new_paths("fill.gpu_new_path_256", 64, paths_256);
        measure_new_paths("fill.gpu_new_path_512", 64, paths_512);
        measure_new_paths("fill.gpu_new_path_1024", 32, paths_1024);

        // A recreated Path with the same authored geometry should reuse the
        // mask; the key is content, not object identity.
        const auto recreated_seed = make_polygon(512.0, segments, 8000.0);
        if (!masks.get(*recreated_seed, 1.0).has_value()) {
            fail("recreated-path warm-up failed");
        }
        if (!renderer.flush_stencil_masks()) {
            fail("recreated-path warm-up flush failed");
        }
        measure("fill.recreated_path_hit_512", 1000,
                [&](int) {
                    const auto path =
                        make_polygon(512.0, segments, 8000.0);
                    if (!masks.get(*path, 1.0).has_value()) {
                        fail("recreated-path cache hit failed");
                    }
                });

        // CPU fallback reference for the same geometry (not the production
        // path while GPU stencil is available).
        measure("fill.cpu_fallback_512", 8,
                [&](int index) {
                    if (!libliui::geom::rasterize_fill(
                             *paths_512[static_cast<std::size_t>(index)], 1.0)
                             .has_value()) {
                        fail("CPU fill rasterization failed");
                    }
                });

        if (gpu.validation_errors() != 0) {
            std::fprintf(stderr, "validation errors: %u\n",
                         gpu.validation_errors());
            return 1;
        }
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "benchmark exception: %s\n", error.what());
        return 1;
    }
}
