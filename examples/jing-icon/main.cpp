// Renders Jing's application icon with the public libliui Canvas API.
//
// The icon is drawn as vector shapes in normalized coordinates inside a
// real Wayland window frame, captured once through Window::capture_next and
// written as an exact-size PNG via libliui_desktop_encode_bgra8. It exists
// to prove the public Canvas path is enough to author a real desktop icon
// without any external rasterizer; regenerate the committed set in
// assets/jing-icon with scripts/render-jing-icons.sh.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/window.hpp"
#include "libliui/desktop/desktop.h"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Color;
using libliui::core::Paint;
using libliui::core::PaintFilter;
using libliui::core::Path;
using libliui::core::StrokeStyle;
using libliui::core::Window;

Color rgba(int red, int green, int blue, float alpha = 1.0f) {
    return Color{static_cast<float>(red) / 255.0f,
                 static_cast<float>(green) / 255.0f,
                 static_cast<float>(blue) / 255.0f, alpha};
}

// 景 = 离火烧出的第一块真实投影 / 一扇实现愿望的窗口.
//
// One rounded window tile (dark night-water gradient lit by a warm radial
// fire glow), an inner window frame, the 离 trigram (外阳内阴) as three
// glowing fire bars, and a single 坎 water line at the bottom. Every shape
// is expressed in 0..1 icon coordinates so the same drawing serves 16 px and
// 512 px icons.
bool draw_jing_icon(Canvas &canvas, float x0, float y0, float size) {
    if (size <= 0.0f) {
        return false;
    }
    const float s = size;
    const auto px = [&](float v) { return x0 + v * s; };
    const auto py = [&](float v) { return y0 + v * s; };
    const float tile_radius = s * 0.22f;

    Path tile;
    if (!tile.rounded_rect({px(0.0f), py(0.0f), s, s}, tile_radius)) {
        return false;
    }
    // Night sky over 坎水: deep blue gradient.
    const Paint night = Paint::linear_gradient(
        rgba(26, 45, 68), rgba(8, 14, 24), px(0.5f), py(0.0f),
        px(0.5f), py(1.0f));
    if (!libliui::core::fill_path_paint(canvas, tile, night)) {
        return false;
    }
    // Fire light glowing behind the trigram.
    const Paint glow = Paint::radial_gradient(
        rgba(255, 150, 58, 0.32f), rgba(255, 150, 58, 0.0f), px(0.5f),
        py(0.46f), s * 0.62f);
    if (!libliui::core::fill_path_paint(canvas, tile, glow)) {
        return false;
    }

    // Inner window frame: a quiet hint that 景 is a window.
    const float inset = 0.07f;
    Path frame;
    if (!frame.rounded_rect(
            {px(inset), py(inset), s * (1.0f - 2.0f * inset),
             s * (1.0f - 2.0f * inset)},
            std::max(1.0f, tile_radius - s * inset))) {
        return false;
    }
    const float frame_width = std::max(1.0f, s * 0.011f);
    if (!libliui::core::stroke_path_style(
            canvas, frame, rgba(214, 230, 244, 0.20f),
            StrokeStyle{.width = frame_width})) {
        return false;
    }

    // 离卦 ☲: solid, broken, solid. 外阳内阴, 离中虚.
    const float bar_width = 0.56f;
    const float bar_left = 0.5f - bar_width * 0.5f;
    const float bar_height = 0.104f;
    const float bar_gap = 0.085f;
    const float gap_width = 0.135f;
    const float trigram_height = bar_height * 3.0f + bar_gap * 2.0f;
    const float trigram_top = 0.455f - trigram_height * 0.5f;
    const float capsule = bar_height * 0.5f;
    const auto add_bar = [&](Path &path, float left, float top,
                             float width) {
        return path.rounded_rect(
            {px(left), py(top), width * s, bar_height * s},
            capsule * s);
    };
    Path trigram;
    if (!add_bar(trigram, bar_left, trigram_top, bar_width) ||
        !add_bar(trigram, bar_left, trigram_top + bar_height + bar_gap,
                 (bar_width - gap_width) * 0.5f) ||
        !add_bar(trigram,
                 bar_left + (bar_width + gap_width) * 0.5f,
                 trigram_top + bar_height + bar_gap,
                 (bar_width - gap_width) * 0.5f) ||
        !add_bar(trigram, bar_left,
                 trigram_top + (bar_height + bar_gap) * 2.0f,
                 bar_width)) {
        return false;
    }
    // Soft warm halo under the crisp bars.
    Paint halo = Paint::solid(rgba(255, 126, 46, 0.55f));
    halo.set_filter(PaintFilter::blur);
    halo.filter_radius = std::max(1.0f, s * 0.055f);
    if (!libliui::core::fill_path_paint(canvas, trigram, halo)) {
        return false;
    }
    // Fire: bright gold at the top, ember orange-red at the bottom.
    const Paint fire = Paint::linear_gradient(
        rgba(255, 222, 140), rgba(255, 104, 52), px(0.5f),
        py(trigram_top), px(0.5f), py(trigram_top + trigram_height));
    if (!libliui::core::fill_path_paint(canvas, trigram, fire)) {
        return false;
    }

    // 坎水: the hidden foundation line under the projection.
    Path water;
    const float water_width = 0.30f;
    const float water_height = 0.036f;
    if (!water.rounded_rect(
            {px(0.5f - water_width * 0.5f),
             py(0.832f - water_height * 0.5f), water_width * s,
             water_height * s},
            water_height * s * 0.5f)) {
        return false;
    }
    if (!libliui::core::fill_path(canvas, water,
                                  rgba(126, 180, 222, 0.66f))) {
        return false;
    }
    return true;
}

// Same continuous-curvature rounded-rectangle SDF the Canvas shader uses
// (shaders/ui.frag sd_rrect). The window frame composites over an opaque
// black clear, so the captured pixels are the tile premultiplied over black;
// recomputing the tile coverage restores the icon's alpha channel.
double tile_sd(double px, double py, double half, double radius) {
    const double min_half = half;
    const double r0 = std::clamp(radius, 0.0, min_half);
    const double dx = std::abs(px) - half;
    const double dy = std::abs(py) - half;
    if (r0 <= 0.0) {
        const double ox = std::max(dx, 0.0);
        const double oy = std::max(dy, 0.0);
        return std::min(std::max(dx, dy), 0.0) + std::hypot(ox, oy);
    }
    if (dx <= -r0 * 1.42 || dy <= -r0 * 1.42) {
        return std::max(dx, dy);
    }
    const double raw = 1.0 - r0 / min_half;
    const double t = std::clamp(raw / 0.4, 0.0, 1.0);
    const double s = t * t * (3.0 - 2.0 * t);
    const double n = 2.0 + s;
    const double a =
        s > 0.0 ? r0 * (1.0 - 0.70710678) / (1.0 - std::exp2(-1.0 / n))
                : r0;
    const double qx = dx + a;
    const double qy = dy + a;
    if (qx <= 0.0 || qy <= 0.0) {
        return std::max(qx, qy) - a;
    }
    if (s <= 0.0) {
        return std::hypot(qx, qy) - r0;
    }
    const double scale = std::max(qx, qy);
    const double ux = qx / scale;
    const double uy = qy / scale;
    const double norm_n =
        std::pow(std::pow(ux, n) + std::pow(uy, n), 1.0 / n);
    const double m = scale * norm_n;
    const double grad =
        std::hypot(std::pow(ux / norm_n, n - 1.0),
                   std::pow(uy / norm_n, n - 1.0));
    const double blend = std::clamp(m / a, 0.0, 1.0);
    return (m - a) / (1.0 + (grad - 1.0) * blend);
}

// Rebuilds premultiplied BGRA plus alpha from the captured opaque pixels.
void apply_tile_alpha(std::vector<std::uint8_t> &pixels,
                      std::uint32_t width, std::uint32_t height) {
    const double half = static_cast<double>(width) * 0.5;
    const double radius = half * 0.44;  // 0.22 of the tile side
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const double px = static_cast<double>(x) + 0.5 - half;
            const double py = static_cast<double>(y) + 0.5 - half;
            // Shader coverage: pixel-space signed distance, 1px linear AA.
            const double coverage =
                std::clamp(0.5 - tile_sd(px, py, half, radius), 0.0, 1.0);
            const std::size_t offset =
                (static_cast<std::size_t>(y) * width + x) * 4u;
            const auto alpha = static_cast<std::uint8_t>(
                std::clamp(std::lround(coverage * 255.0), 0L, 255L));
            pixels[offset + 3] = alpha;
            if (alpha == 0) {
                pixels[offset] = 0;
                pixels[offset + 1] = 0;
                pixels[offset + 2] = 0;
            }
        }
    }
}

// Box-filter one premultiplied BGRA8 image down to a square target size.
std::vector<std::uint8_t> downscale_premultiplied(
    std::span<const std::uint8_t> pixels, std::uint32_t width,
    std::uint32_t height, std::uint32_t target) {
    std::vector<std::uint8_t> output(
        static_cast<std::size_t>(target) * target * 4u, 0u);
    for (std::uint32_t y = 0; y < target; ++y) {
        const std::uint64_t y0 =
            static_cast<std::uint64_t>(y) * height / target;
        const std::uint64_t y1 = std::max<std::uint64_t>(
            y0 + 1,
            static_cast<std::uint64_t>(y + 1) * height / target);
        for (std::uint32_t x = 0; x < target; ++x) {
            const std::uint64_t x0 =
                static_cast<std::uint64_t>(x) * width / target;
            const std::uint64_t x1 = std::max<std::uint64_t>(
                x0 + 1,
                static_cast<std::uint64_t>(x + 1) * width / target);
            std::uint64_t sums[4]{0, 0, 0, 0};
            std::uint64_t count = 0;
            for (std::uint64_t sy = y0; sy < y1 && sy < height; ++sy) {
                for (std::uint64_t sx = x0; sx < x1 && sx < width; ++sx) {
                    const std::size_t offset =
                        static_cast<std::size_t>((sy * width + sx) * 4u);
                    for (int channel = 0; channel < 4; ++channel) {
                        sums[channel] += pixels[offset + channel];
                    }
                    ++count;
                }
            }
            if (count == 0) {
                continue;
            }
            const std::size_t offset =
                (static_cast<std::size_t>(y) * target + x) * 4u;
            for (int channel = 0; channel < 4; ++channel) {
                output[offset + channel] =
                    static_cast<std::uint8_t>(sums[channel] / count);
            }
        }
    }
    return output;
}

// PNG stores straight alpha; captured window frames are premultiplied BGRA8.
void unpremultiply_bgra(std::vector<std::uint8_t> &pixels) {
    for (std::size_t offset = 0; offset + 3 < pixels.size();
         offset += 4) {
        const unsigned alpha = pixels[offset + 3];
        if (alpha == 0 || alpha == 255) {
            continue;
        }
        for (int channel = 0; channel < 3; ++channel) {
            const unsigned value = pixels[offset + channel];
            pixels[offset + channel] = static_cast<std::uint8_t>(
                std::min(255u, (value * 255u + alpha / 2u) / alpha));
        }
    }
}

bool save_png(std::vector<std::uint8_t> captured_bgra,
              std::uint32_t width, std::uint32_t height,
              std::uint32_t target, const std::string &path) {
    if (width == 0 || height == 0 || width != height || target == 0 ||
        captured_bgra.size() !=
            static_cast<std::size_t>(width) * height * 4u) {
        return false;
    }
    apply_tile_alpha(captured_bgra, width, height);
    std::vector<std::uint8_t> pixels;
    if (width == target) {
        pixels = std::move(captured_bgra);
    } else {
        pixels = downscale_premultiplied(captured_bgra, width, height,
                                         target);
    }
    unpremultiply_bgra(pixels);
    libliui_desktop_encode_options options{};
    options.struct_size = sizeof(options);
    options.encoding = LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG;
    libliui_desktop_encoded_image encoded{};
    encoded.struct_size = sizeof(encoded);
    const libliui_result result = libliui_desktop_encode_bgra8(
        pixels.data(), target, target, target * 4u, &options, &encoded);
    if (result != LIBLIUI_RESULT_OK || encoded.data == nullptr ||
        encoded.size == 0) {
        return false;
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    const bool written =
        stream && (stream.write(reinterpret_cast<const char *>(encoded.data),
                                static_cast<std::streamsize>(encoded.size)),
                   stream.good());
    libliui_desktop_encoded_image_free(&encoded);
    return written;
}

struct CaptureState {
    std::atomic<bool> called{false};
    std::atomic<bool> valid{false};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> bgra;
};

void print_usage(const char *name) {
    std::fprintf(stderr,
                 "usage: %s --out FILE --size N [--quit-after-ms N]\n",
                 name);
}

} // namespace

int main(int argc, char **argv) {
    std::string output;
    std::uint32_t size = 512;
    std::uint32_t quit_after_ms = 8000;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        if (argument == "--out" && index + 1 < argc) {
            output = argv[++index];
        } else if (argument == "--size" && index + 1 < argc) {
            const long parsed = std::strtol(argv[++index], nullptr, 10);
            if (parsed <= 0 || parsed > 4096) {
                print_usage(argv[0]);
                return 2;
            }
            size = static_cast<std::uint32_t>(parsed);
        } else if (argument == "--quit-after-ms" && index + 1 < argc) {
            const long parsed = std::strtol(argv[++index], nullptr, 10);
            if (parsed <= 0) {
                print_usage(argv[0]);
                return 2;
            }
            quit_after_ms = static_cast<std::uint32_t>(parsed);
        } else {
            print_usage(argv[0]);
            return 2;
        }
    }
    if (output.empty()) {
        print_usage(argv[0]);
        return 2;
    }
    if (std::getenv("WAYLAND_DISPLAY") == nullptr) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    auto application = Application::create(Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "jing-icon: no Wayland application\n");
        return 1;
    }

    CaptureState capture;
    bool draw_ok = true;
    bool capture_requested = false;
    std::optional<Window> window;

    Window::Callbacks callbacks;
    callbacks.frame = [&](Canvas &canvas) {
        if (!draw_ok || capture_requested) {
            return;
        }
        const auto canvas_size = canvas.size();
        if (!canvas_size) {
            draw_ok = false;
            return;
        }
        const float side = std::min(canvas_size->width, canvas_size->height);
        const float left = (canvas_size->width - side) * 0.5f;
        const float top = (canvas_size->height - side) * 0.5f;
        if (!draw_jing_icon(canvas, left, top, side) || !window) {
            draw_ok = false;
            return;
        }
        auto requested = window->capture_next(
            [&](std::uint32_t width, std::uint32_t height,
                std::span<const std::uint8_t> pixels) {
                capture.width = width;
                capture.height = height;
                capture.bgra.assign(pixels.begin(), pixels.end());
                capture.valid =
                    width != 0 && height != 0 &&
                    pixels.size() ==
                        static_cast<std::size_t>(width) * height * 4u;
                capture.called.store(true, std::memory_order_release);
            });
        capture_requested = requested.has_value();
        if (!capture_requested) {
            draw_ok = false;
        }
    };
    auto created = Window::create(
        *application,
        Window::Options{.width = size, .height = size,
                        .title = "景 · 图标"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "jing-icon: window creation failed\n");
        return 1;
    }
    window.emplace(std::move(*created));
    (void)window->set_app_id("libliui-jing-icon");
    (void)window->set_decoration_mode(
        libliui::core::DecorationMode::server_side);
    (void)window->request_frame();

    std::jthread watchdog([&](std::stop_token stop) {
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(quit_after_ms);
        while (!stop.stop_requested() &&
               !capture.called.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (!stop.stop_requested()) {
            (void)application->stop();
        }
    });

    const auto run = application->run();
    watchdog.request_stop();
    watchdog.join();
    if (!run || !draw_ok) {
        std::fprintf(stderr, "jing-icon: drawing failed\n");
        return 1;
    }
    if (!capture.called.load(std::memory_order_acquire) ||
        !capture.valid.load(std::memory_order_acquire)) {
        std::fprintf(stderr, "jing-icon: capture did not complete\n");
        return 1;
    }
    if (!save_png(capture.bgra, capture.width, capture.height, size,
                  output)) {
        std::fprintf(stderr, "jing-icon: PNG encoding failed\n");
        return 1;
    }
    std::printf("wrote %s (%ux%u from %ux%u capture)\n", output.c_str(),
                size, size, capture.width, capture.height);
    return 0;
}
