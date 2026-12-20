// Real-window static resource benchmark: one gradient/image reused across
// frames versus recreated in every frame. It times frame-callback recording
// only; frame intervals are scheduling context, not GPU completion.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/gradient.hpp"
#include "libliui/core/image.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/window.hpp"

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kImageWidth = 92;
constexpr int kImageHeight = 64;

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

bool build_panels(std::size_t count, std::vector<libliui::core::Path> &paths,
                  std::vector<libliui::core::Rect> &rects) {
    paths.clear();
    rects.clear();
    paths.reserve(count);
    rects.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        auto created = libliui::core::Path::create();
        if (!created) {
            return false;
        }
        const float x = 20.0f +
                        static_cast<float>(index % 8u) * 112.0f;
        const float y = 20.0f +
                        static_cast<float>(index / 8u) * 72.0f;
        const libliui::core::Rect rect{x, y, 92.0f, 64.0f};
        if (!created->rounded_rect(rect, 14.0f)) {
            return false;
        }
        paths.push_back(std::move(*created));
        rects.push_back(rect);
    }
    return true;
}

std::vector<std::uint8_t> make_image_pixels() {
    std::vector<std::uint8_t> pixels(
        static_cast<std::size_t>(kImageWidth) * kImageHeight * 4u);
    for (int y = 0; y < kImageHeight; ++y) {
        for (int x = 0; x < kImageWidth; ++x) {
            const std::size_t offset =
                (static_cast<std::size_t>(y) * kImageWidth +
                 static_cast<std::size_t>(x)) *
                4u;
            pixels[offset] = static_cast<std::uint8_t>(x * 255 / kImageWidth);
            pixels[offset + 1] = static_cast<std::uint8_t>(
                y * 255 / kImageHeight);
            pixels[offset + 2] = static_cast<std::uint8_t>(
                (x + y) * 255 / (kImageWidth + kImageHeight));
            pixels[offset + 3] = 255u;
        }
    }
    return pixels;
}

bool draw_gradient(libliui::core::Canvas &canvas,
                   const std::vector<libliui::core::Path> &paths,
                   const std::vector<libliui::core::Rect> &rects,
                   const libliui::core::Gradient &gradient) {
    for (std::size_t index = 0; index < paths.size(); ++index) {
        const libliui::core::Rect &rect = rects[index];
        const libliui::core::Paint paint =
            libliui::core::Paint::linear_gradient(
                gradient, rect.x, rect.y, rect.x + rect.width,
                rect.y + rect.height);
        if (!libliui::core::fill_path_paint(canvas, paths[index], paint)) {
            return false;
        }
    }
    return true;
}

bool draw_image(libliui::core::Canvas &canvas,
                const std::vector<libliui::core::Path> &paths,
                const std::vector<libliui::core::Rect> &rects,
                const libliui::core::Image &image) {
    for (std::size_t index = 0; index < paths.size(); ++index) {
        const libliui::core::Paint paint =
            libliui::core::Paint::from_image(image, rects[index]);
        if (!libliui::core::fill_path_paint(canvas, paths[index], paint)) {
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char **argv) {
    const std::string_view mode = argc > 1 ? argv[1] : "gradient-reuse";
    const bool gradient_mode =
        mode == "gradient-reuse" || mode == "gradient-recreate";
    const bool image_mode =
        mode == "image-reuse" || mode == "image-recreate";
    const bool recreate =
        mode == "gradient-recreate" || mode == "image-recreate";
    if ((!gradient_mode && !image_mode) || (!recreate &&
                                            mode != "gradient-reuse" &&
                                            mode != "image-reuse")) {
        std::fprintf(
            stderr,
            "usage: %s gradient-reuse|gradient-recreate|"
            "image-reuse|image-recreate [panels] [frames]\n",
            argv[0]);
        return 2;
    }
    int panel_count = argc > 2 ? std::atoi(argv[2]) : 8;
    int frame_count = argc > 3 ? std::atoi(argv[3]) : 30;
    if (panel_count < 1 || panel_count > 64 || frame_count < 1 ||
        frame_count > 600) {
        std::fprintf(stderr, "invalid panels/frames\n");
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

    std::vector<libliui::core::Path> panels;
    std::vector<libliui::core::Rect> panel_rects;
    if (!build_panels(static_cast<std::size_t>(panel_count), panels,
                      panel_rects)) {
        std::fprintf(stderr, "benchmark: panel creation failed\n");
        return 1;
    }
    const std::vector<std::uint8_t> pixels = make_image_pixels();
    const std::vector<libliui::core::GradientStop> stops{
        {0.0f, {0.08f, 0.10f, 0.22f, 1.0f}},
        {0.55f, {0.24f, 0.12f, 0.34f, 1.0f}},
        {1.0f, {0.72f, 0.22f, 0.18f, 1.0f}}};

    std::optional<libliui::core::Gradient> gradient;
    std::optional<libliui::core::Image> image;
    std::optional<libliui::core::Window> window;
    std::vector<double> record_ms;
    std::vector<double> frame_interval_ms;
    constexpr std::size_t warmup_frames = 5;
    const std::size_t total_frames =
        warmup_frames + static_cast<std::size_t>(frame_count);
    std::size_t frame_index = 0;
    bool failed = false;
    std::optional<Clock::time_point> previous_start;

    libliui::core::Window::Callbacks callbacks;
    callbacks.frame = [&](libliui::core::Canvas &canvas) {
        if (failed || frame_index >= total_frames) {
            return;
        }
        const Clock::time_point start = Clock::now();
        if (previous_start && frame_index >= warmup_frames) {
            frame_interval_ms.push_back(
                milliseconds(start - *previous_start));
        }
        previous_start = start;

        const Clock::time_point draw_start = Clock::now();
        bool drawn = false;
        if (gradient_mode) {
            if (recreate) {
                auto created =
                    libliui::core::Gradient::create(canvas, stops);
                if (created) {
                    drawn = draw_gradient(canvas, panels, panel_rects,
                                          *created);
                }
            } else {
                if (!gradient) {
                    auto created =
                        libliui::core::Gradient::create(canvas, stops);
                    if (created) {
                        gradient.emplace(std::move(*created));
                    }
                }
                if (gradient) {
                    drawn = draw_gradient(canvas, panels, panel_rects,
                                          *gradient);
                }
            }
        } else if (recreate) {
            auto created = libliui::core::Image::create(
                canvas, kImageWidth, kImageHeight, pixels, 0,
                libliui::core::ImageFilter::linear);
            if (created) {
                drawn = draw_image(canvas, panels, panel_rects, *created);
            }
        } else {
            if (!image) {
                auto created = libliui::core::Image::create(
                    canvas, kImageWidth, kImageHeight, pixels, 0,
                    libliui::core::ImageFilter::linear);
                if (created) {
                    image.emplace(std::move(*created));
                }
            }
            if (image) {
                drawn = draw_image(canvas, panels, panel_rects, *image);
            }
        }
        const Clock::time_point draw_end = Clock::now();
        if (!drawn) {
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
            .title = "libliui window resource benchmark"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "benchmark: window creation failed\n");
        return 1;
    }
    window.emplace(std::move(*created));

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
    gradient.reset();
    image.reset();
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
        "window resource: mode=%-18s panels=%-2d frames=%-3d warmup=%zu "
        "record_median_ms=%.4f record_p95_ms=%.4f "
        "interval_median_ms=%.4f\n",
        std::string(mode).c_str(), panel_count, frame_count, warmup_frames,
        percentile(record_ms, 0.5), percentile(record_ms, 0.95),
        percentile(frame_interval_ms, 0.5));
    return 0;
}
