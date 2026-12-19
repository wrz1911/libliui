// Measures libliui_canvas_agency_sync on a real Wayland window frame callback.
// It times the CPU-side sync call, not GPU completion: FIFO frame pacing can
// hide sub-refresh render cost in frame intervals. See PERFORMANCE.md.

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "libliui/agency/agency.h"
#include "libliui/canvas_agency/projection.h"
#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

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

int run(const int object_count, const std::size_t measured_frames) {
    if (std::getenv("WAYLAND_DISPLAY") == nullptr &&
        std::getenv("WAYLAND_SOCKET") == nullptr) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    constexpr std::size_t warmup_frames = 10;
    const std::size_t total_frames = warmup_frames + measured_frames;

    auto application =
        libliui::core::Application::create(libliui::core::Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "benchmark: application creation failed\n");
        return 1;
    }

    libliui_agency_world_desc world_desc{};
    world_desc.struct_size = sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
    world_desc.app_name = "libliui canvas-agency benchmark";
    world_desc.app_version = "0.1";
    libliui_agency_world *world = nullptr;
    if (libliui_agency_world_create(&world_desc, &world) !=
            LIBLIUI_RESULT_OK ||
        world == nullptr) {
        std::fprintf(stderr, "benchmark: World creation failed\n");
        return 1;
    }

    libliui_canvas_agency_desc bridge_desc{};
    bridge_desc.struct_size = sizeof(bridge_desc);
    bridge_desc.id_prefix = "bench";
    libliui_canvas_agency *bridge = nullptr;
    if (libliui_canvas_agency_create(world, &bridge_desc, &bridge) !=
            LIBLIUI_RESULT_OK ||
        bridge == nullptr) {
        std::fprintf(stderr, "benchmark: CanvasAgency creation failed\n");
        libliui_agency_world_destroy(world);
        return 1;
    }

    std::vector<std::string> ids;
    std::vector<std::string> names;
    std::vector<libliui_canvas_agency_object> objects;
    ids.reserve(static_cast<std::size_t>(object_count));
    names.reserve(static_cast<std::size_t>(object_count));
    objects.reserve(static_cast<std::size_t>(object_count));
    for (int index = 0; index < object_count; ++index) {
        ids.push_back("object-" + std::to_string(index));
        names.push_back("Region " + std::to_string(index));
    }
    for (int index = 0; index < object_count; ++index) {
        libliui_canvas_agency_object object{};
        object.struct_size = sizeof(object);
        object.id = ids[static_cast<std::size_t>(index)].c_str();
        object.role = "region";
        object.name = names[static_cast<std::size_t>(index)].c_str();
        object.bounds = {
            static_cast<float>((index % 32) * 16),
            static_cast<float>((index / 32) * 16),
            12.0f,
            8.0f};
        objects.push_back(object);
    }
    if (libliui_canvas_agency_set_objects(
            bridge, objects.empty() ? nullptr : objects.data(),
            static_cast<std::uint32_t>(objects.size())) != LIBLIUI_RESULT_OK) {
        std::fprintf(stderr, "benchmark: set_objects failed\n");
        libliui_canvas_agency_destroy(bridge);
        libliui_agency_world_destroy(world);
        return 1;
    }

    std::optional<libliui::core::Window> window;
    std::vector<double> sync_ms;
    std::vector<double> frame_intervals_ms;
    std::size_t frame_index = 0;
    bool failed = false;
    std::uint64_t seq_before = 0;
    std::uint64_t seq_after = 0;
    bool measured_started = false;
    std::optional<Clock::time_point> previous_frame;

    libliui::core::Window::Callbacks callbacks;
    callbacks.frame = [&](libliui::core::Canvas &canvas) {
        const Clock::time_point start = Clock::now();
        if (previous_frame) {
            frame_intervals_ms.push_back(
                milliseconds(start - *previous_frame));
        }
        previous_frame = start;

        if (frame_index >= warmup_frames && !measured_started) {
            seq_before = libliui_agency_world_seq(world);
            measured_started = true;
        }
        const Clock::time_point sync_start = Clock::now();
        const libliui_result result = libliui_canvas_agency_sync(
            bridge, canvas.native_handle());
        const Clock::time_point sync_end = Clock::now();
        if (result != LIBLIUI_RESULT_OK) {
            failed = true;
            (void)application->stop();
            return;
        }
        if (frame_index >= warmup_frames) {
            sync_ms.push_back(milliseconds(sync_end - sync_start));
        }
        if (frame_index + 1 >= total_frames) {
            seq_after = libliui_agency_world_seq(world);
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
            .title = "libliui canvas-agency benchmark"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "benchmark: window creation failed\n");
        libliui_canvas_agency_destroy(bridge);
        libliui_agency_world_destroy(world);
        return 1;
    }
    window.emplace(std::move(*created));

    std::jthread watchdog([&](std::stop_token stop) {
        const auto deadline = Clock::now() + std::chrono::seconds(20);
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
    const bool enough_frames =
        frame_index >= total_frames && sync_ms.size() == measured_frames;
    if (!run_result) {
        std::fprintf(stderr, "benchmark: application run failed\n");
    }
    if (failed || !enough_frames) {
        std::fprintf(
            stderr,
            "benchmark: incomplete (%zu/%zu frames); failed=%d\n",
            frame_index, total_frames, failed ? 1 : 0);
        libliui_canvas_agency_destroy(bridge);
        libliui_agency_world_destroy(world);
        return 1;
    }

    const double sync_median = percentile(sync_ms, 0.5);
    const double sync_p95 = percentile(sync_ms, 0.95);
    const double interval_median = percentile(frame_intervals_ms, 0.5);
    std::printf(
        "CanvasAgency window-sync: objects=%-4d frames=%zu "
        "sync_median_ms=%.4f sync_p95_ms=%.4f "
        "frame_interval_median_ms=%.4f world_seq_delta=%" PRIu64 "\n",
        object_count, measured_frames, sync_median, sync_p95,
        interval_median, seq_after - seq_before);

    libliui_canvas_agency_destroy(bridge);
    libliui_agency_world_destroy(world);
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    int object_count = 64;
    if (argc > 1) {
        object_count = std::atoi(argv[1]);
    }
    if (object_count < 0 || object_count > 4096) {
        std::fprintf(stderr, "usage: %s [objects 0..4096] [frames]\n", argv[0]);
        return 2;
    }
    std::size_t frames = 90;
    if (argc > 2) {
        const int value = std::atoi(argv[2]);
        if (value > 0) {
            frames = static_cast<std::size_t>(value);
        }
    }
    return run(object_count, frames);
}
