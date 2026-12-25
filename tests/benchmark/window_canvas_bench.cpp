// Real-window Path benchmark: persistent paths, recreated same geometry, and
// new geometry per frame. It times the frame callback recording only; frame
// intervals are scheduling context, not GPU completion. See PERFORMANCE.md.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/layer.hpp"
#include "libliui/core/material.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/window.hpp"
#include "internal.hpp"

alignas(4) static const unsigned char material_swap_spv[] = {
#embed "window_material_swap.frag.spv"
};

namespace {

using Clock = std::chrono::steady_clock;

double milliseconds(Clock::duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

double percentile(std::vector<double> values, double fraction) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t index = std::min(
        values.size() - 1,
        static_cast<std::size_t>(static_cast<double>(values.size()) * fraction));
    return values[index];
}

bool fill_paths(libliui::core::Canvas &canvas,
                const std::vector<libliui::core::Path> &paths) {
    for (const libliui::core::Path &path : paths) {
        if (!libliui::core::fill_path(
                canvas, path,
                libliui::core::Color{0.85f, 0.38f, 0.18f, 1.0f})) {
            return false;
        }
    }
    return true;
}

bool build_paths(std::size_t count, float offset,
                 std::vector<libliui::core::Path> &paths) {
    paths.clear();
    paths.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        auto created = libliui::core::Path::create();
        if (!created) {
            return false;
        }
        const float x = 20.0f +
                        static_cast<float>(index % 8u) * 112.0f +
                        offset;
        const float y = 20.0f +
                        static_cast<float>(index / 8u) * 72.0f +
                        offset * 0.5f;
        if (!created->rounded_rect(
                libliui::core::Rect{x, y, 92.0f, 64.0f}, 14.0f)) {
            return false;
        }
        paths.push_back(std::move(*created));
    }
    return true;
}

} // namespace

int main(int argc, char **argv) {
    const std::string_view mode = argc > 1 ? argv[1] : "reuse";
    const bool capture_sync = mode == "capture-sync";
    const bool capture_async = mode == "capture-async";
    const bool capture_mode = capture_sync || capture_async;
    const bool material_filter = mode == "material-filter";
    const bool material_paint = mode == "material-paint";
    const bool material_churn = mode == "material-create";
    const bool material_mode =
        material_filter || material_paint || material_churn;
    if (mode != "reuse" && mode != "recreate" && mode != "new" &&
        !capture_mode && !material_mode) {
        std::fprintf(stderr,
                     "usage: %s reuse|recreate|new|capture-sync|"
                     "capture-async|material-filter|material-paint|"
                     "material-create [paths] [frames]\n",
                     argv[0]);
        return 2;
    }
    int path_count = argc > 2 ? std::atoi(argv[2]) : 64;
    int frame_count = argc > 3 ? std::atoi(argv[3]) : 60;
    if (path_count < 0 || path_count > 512 || frame_count < 1 ||
        frame_count > 600) {
        std::fprintf(stderr, "invalid paths/frames\n");
        return 2;
    }
    if (std::getenv("WAYLAND_DISPLAY") == nullptr &&
        std::getenv("WAYLAND_SOCKET") == nullptr) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    auto application =
        libliui::core::Application::create(libliui::core::Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "benchmark: application creation failed\n");
        return 1;
    }

    std::vector<libliui::core::Path> persistent_paths;
    if (mode == "reuse" &&
        !build_paths(static_cast<std::size_t>(path_count), 0.0f,
                     persistent_paths)) {
        std::fprintf(stderr, "benchmark: persistent path creation failed\n");
        return 1;
    }

    std::optional<libliui::core::Window> window;
    libliui::gfx::Renderer *renderer = nullptr;
    libliui::wl::Window *native_window = nullptr;
    std::vector<double> record_ms;
    std::vector<double> gpu_ms;
    std::vector<double> gpu_stencil_ms;
    std::vector<double> present_ms;
    std::vector<double> capture_cb_ms;
    std::vector<double> frame_interval_ms;
    bool capture_pending = false;
    std::optional<Clock::time_point> capture_request_time;
    std::optional<libliui::core::Material> material;
    std::optional<libliui::core::Layer> material_layer;
    std::optional<libliui::core::Path> material_path;
    constexpr std::size_t warmup_frames = 5;
    const std::size_t total_frames =
        warmup_frames + static_cast<std::size_t>(frame_count);
    std::size_t frame_index = 0;
    bool failed = false;
    std::optional<Clock::time_point> previous_start;

    const auto request_capture = [&]() {
        if (!window || capture_pending) {
            return true;
        }
        capture_pending = true;
        capture_request_time = Clock::now();
        auto callback = [&](std::uint32_t, std::uint32_t,
                            std::span<const std::uint8_t>) {
            capture_pending = false;
            if (capture_request_time) {
                capture_cb_ms.push_back(milliseconds(
                    Clock::now() - *capture_request_time));
            }
        };
        const auto requested =
            capture_sync ? window->capture_next(std::move(callback))
                         : window->capture_next_async(std::move(callback));
        if (!requested) {
            capture_pending = false;
            return false;
        }
        return true;
    };

    libliui::core::Window::Callbacks callbacks;
    callbacks.frame = [&](libliui::core::Canvas &canvas) {
        if (failed || frame_index >= total_frames) {
            return;
        }
        if (renderer != nullptr &&
            frame_index >= warmup_frames + 3) {
            if (const auto gpu = renderer->last_draw_gpu_ms();
                gpu.has_value()) {
                gpu_ms.push_back(*gpu);
            }
            if (const auto stencil = renderer->last_stencil_gpu_ms();
                stencil.has_value()) {
                gpu_stencil_ms.push_back(*stencil);
            }
            if (native_window != nullptr) {
                if (const auto present =
                        native_window->last_present_latency_ms();
                    present.has_value()) {
                    present_ms.push_back(*present);
                }
            }
        }
        const Clock::time_point start = Clock::now();
        if (previous_start && frame_index >= warmup_frames) {
            frame_interval_ms.push_back(
                milliseconds(start - *previous_start));
        }
        previous_start = start;

        const Clock::time_point draw_start = Clock::now();
        bool drawn = false;
        if (capture_mode) {
            drawn = true;
        } else if (material_mode) {
            if (!material && !material_churn) {
                auto created = libliui::core::Material::create(
                    canvas,
                    std::span<const std::uint8_t>(
                        material_swap_spv, sizeof material_swap_spv));
                if (!created) {
                    failed = true;
                    (void)application->stop();
                    return;
                }
                material.emplace(std::move(*created));
            }
            if (material_filter && !material_layer) {
                auto created = libliui::core::Layer::create(canvas);
                if (!created) {
                    failed = true;
                    (void)application->stop();
                    return;
                }
                material_layer.emplace(std::move(*created));
            }
            if ((material_filter || material_paint) && !material_path) {
                auto created = libliui::core::Path::create();
                if (!created ||
                    !created->rect(libliui::core::Rect{0.0f, 0.0f, 960.0f,
                                                       600.0f})) {
                    failed = true;
                    (void)application->stop();
                    return;
                }
                material_path.emplace(std::move(*created));
            }
            if (material_paint && material && material_path) {
                const libliui::core::Paint paint =
                    libliui::core::paint_from_material(*material);
                drawn = libliui::core::fill_path_paint(
                            canvas, *material_path, paint)
                            .has_value();
            } else if (material_filter && material && material_layer &&
                       material_path) {
                drawn =
                    libliui::core::set_layer_material(*material_layer,
                                                      *material)
                        .has_value() &&
                    libliui::core::begin_layer(
                        canvas, *material_layer,
                        libliui::core::Rect{0.0f, 0.0f, 960.0f, 600.0f})
                        .has_value() &&
                    libliui::core::fill_path(
                        canvas, *material_path,
                        libliui::core::Color{0.25f, 0.5f, 0.75f, 1.0f})
                        .has_value() &&
                    libliui::core::end_layer(canvas).has_value();
            } else if (material_churn) {
                drawn = true;
                for (int index = 0; index < path_count; ++index) {
                    auto created = libliui::core::Material::create(
                        canvas,
                        std::span<const std::uint8_t>(
                            material_swap_spv, sizeof material_swap_spv));
                    if (!created) {
                        drawn = false;
                        break;
                    }
                }
            }
        } else if (mode == "reuse") {
            drawn = fill_paths(canvas, persistent_paths);
        } else {
            std::vector<libliui::core::Path> frame_paths;
            const float offset =
                mode == "new"
                    ? static_cast<float>(frame_index) * 0.25f
                    : 0.0f;
            drawn = build_paths(static_cast<std::size_t>(path_count), offset,
                                frame_paths) &&
                    fill_paths(canvas, frame_paths);
        }
        const Clock::time_point draw_end = Clock::now();
        if (!drawn) {
            failed = true;
            (void)application->stop();
            return;
        }
        if (capture_mode && !request_capture()) {
            failed = true;
            (void)application->stop();
            return;
        }
        if (frame_index >= warmup_frames) {
            record_ms.push_back(milliseconds(draw_end - draw_start));
        }
        ++frame_index;

        if (frame_index >= total_frames) {
            (void)application->stop();
            return;
        }
        if (!window || !window->request_frame()) {
            failed = true;
            (void)application->stop();
        }
    };

    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{
            .width = 960, .height = 600,
            .title = "libliui window canvas benchmark"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "benchmark: window creation failed\n");
        return 1;
    }
    window.emplace(std::move(*created));
    if (window && window->native_handle() != nullptr &&
        window->native_handle()->app != nullptr &&
        window->native_handle()->app->wayland) {
        renderer = &window->native_handle()->app->wayland->renderer;
        renderer->set_gpu_timing_enabled(true);
        native_window = window->native_handle()->native.get();
    }

    std::jthread watchdog([&](std::stop_token stop) {
        const auto deadline = Clock::now() + std::chrono::seconds(60);
        while (!stop.stop_requested() && Clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!stop.stop_requested()) {
            (void)application->stop();
        }
    });
    const auto run_result = application->run();
    watchdog.request_stop();
    watchdog.join();
    window.reset();

    const bool enough =
        record_ms.size() == static_cast<std::size_t>(frame_count);
    if (!run_result || failed || !enough) {
        std::fprintf(
            stderr,
            "benchmark: incomplete (records=%zu/%d failed=%d)\n",
            record_ms.size(), frame_count, failed ? 1 : 0);
        return 1;
    }
    std::printf(
        "window canvas: mode=%-8s paths=%-3d frames=%-3d warmup=%zu "
        "record_median_ms=%.4f record_p95_ms=%.4f "
        "interval_median_ms=%.4f interval_p95_ms=%.4f\n",
        std::string(mode).c_str(), path_count, frame_count, warmup_frames,
        percentile(record_ms, 0.5), percentile(record_ms, 0.95),
        percentile(frame_interval_ms, 0.5),
        percentile(frame_interval_ms, 0.95));
    if (!gpu_ms.empty()) {
        std::printf(
            "window canvas gpu: mode=%-8s paths=%-3d draw_samples=%zu "
            "draw_gpu_median_ms=%.4f draw_gpu_p95_ms=%.4f "
            "stencil_samples=%zu stencil_gpu_median_ms=%.4f "
            "stencil_gpu_p95_ms=%.4f\n",
            std::string(mode).c_str(), path_count, gpu_ms.size(),
            percentile(gpu_ms, 0.5), percentile(gpu_ms, 0.95),
            gpu_stencil_ms.size(), percentile(gpu_stencil_ms, 0.5),
            percentile(gpu_stencil_ms, 0.95));
    }
    if (!present_ms.empty()) {
        std::printf(
            "window canvas present: mode=%-8s paths=%-3d samples=%zu "
            "present_latency_median_ms=%.4f present_latency_p95_ms=%.4f\n",
            std::string(mode).c_str(), path_count, present_ms.size(),
            percentile(present_ms, 0.5), percentile(present_ms, 0.95));
    }
    if (capture_mode) {
        std::printf(
            "window canvas capture: mode=%-13s frames=%-3d "
            "callback_samples=%zu callback_median_ms=%.4f\n",
            std::string(mode).c_str(), frame_count, capture_cb_ms.size(),
            percentile(capture_cb_ms, 0.5));
    }
    return 0;
}
