#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <utility>

#include "gfx/color.hpp"
#include "internal.hpp"
#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/window.hpp"

int main(int argc, char **argv) {
    std::optional<libliui::core::ColorMode> mode;
    std::optional<libliui::gfx::OutputColorSpace> target_space;
    float level = -1.0f;
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--require-wayland") {
            require_wayland = true;
        } else if (arg == "--mode" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            if (value == "scrgb") {
                mode = libliui::core::ColorMode::scrgb_linear;
                target_space = libliui::gfx::OutputColorSpace::scrgb_linear;
            } else if (value == "bt2100") {
                mode = libliui::core::ColorMode::bt2100_pq;
                target_space = libliui::gfx::OutputColorSpace::bt2100_pq;
            } else if (value == "display-p3") {
                mode = libliui::core::ColorMode::display_p3;
                target_space = libliui::gfx::OutputColorSpace::display_p3;
            }
        } else if (arg == "--level" && i + 1 < argc) {
            level = std::strtof(argv[++i], nullptr);
        }
    }
    if (!mode || !target_space || !(level >= 0.0f && level <= 1.0f)) {
        std::fprintf(stderr,
                     "usage: %s --mode scrgb|bt2100|display-p3 "
                     "--level 0..1 [--require-wayland]\n",
                     argv[0]);
        return 2;
    }

    auto application =
        libliui::core::Application::create(
            libliui::core::Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "Wayland application creation failed\n");
            return 1;
        }
        std::printf("SKIP: Wayland unavailable\n");
        return 0;
    }

    std::atomic<bool> failed{false};
    std::optional<libliui::core::Window> window;
    libliui::core::Window::Callbacks callbacks;
    callbacks.frame = [&](libliui::core::Canvas &canvas) {
        const auto size = canvas.size();
        if (!size) {
            return;
        }
        (void)canvas.fill_rect(
            libliui::core::Rect{0.0f, 0.0f, size->width, size->height},
            libliui::core::Color{level, level, level, 1.0f}, 0.0f);
    };
    callbacks.color = [&](const libliui::core::ColorEvent &event) {
        if (event.type != libliui::core::ColorEventType::applied) {
            failed.store(true);
            (void)application->stop();
            return;
        }
        if (!window) {
            failed.store(true);
            (void)application->stop();
            return;
        }
        auto *raw_window = window->native_handle();
        auto *raw_application = application->native_handle();
        if (raw_window == nullptr || raw_window->target == nullptr ||
            raw_application == nullptr ||
            raw_application->wayland == nullptr) {
            failed.store(true);
            (void)application->stop();
            return;
        }
        auto *renderer = &raw_application->wayland->renderer;
        renderer->capture_next_raw(
            *raw_window->target,
            [&](const libliui::gfx::RawReadback &raw) {
                bool ok = raw.width > 0 && raw.height > 0 &&
                          raw.format ==
                              VK_FORMAT_R16G16B16A16_SFLOAT &&
                          raw.output_color_space == *target_space;
                std::array<float, 4> pixel{};
                if (ok &&
                    raw.pixels.size() >=
                        static_cast<std::size_t>(raw.width) *
                            raw.height * 8) {
                    const auto *half = reinterpret_cast<
                        const std::uint16_t *>(raw.pixels.data());
                    const std::size_t index =
                        (static_cast<std::size_t>(raw.height / 2) *
                             raw.width +
                         raw.width / 2) *
                        4;
                    for (std::size_t channel = 0; channel < 4;
                         ++channel) {
                        pixel[channel] =
                            libliui::gfx::half_to_float(
                                half[index + channel]);
                    }
                    const auto expected =
                        libliui::gfx::encode_output_color(
                            {level, level, level}, *target_space);
                    for (std::size_t channel = 0; channel < 3;
                         ++channel) {
                        ok = ok &&
                             std::abs(pixel[channel] -
                                      expected[channel]) <= 0.01f;
                    }
                    ok = ok && std::abs(pixel[3] - 1.0f) <= 0.01f;
                    const float nits =
                        libliui::gfx::output_luminance_nits(
                            {pixel[0], pixel[1], pixel[2]},
                            *target_space);
                    const float expected_nits =
                        libliui::gfx::sdr_reference_white_nits *
                        libliui::gfx::srgb_decode_component(level);
                    ok = ok &&
                         std::abs(nits - expected_nits) <= 0.5f;
                    std::printf(
                        "mode=%s level=%.3f format=RGBA16F "
                        "encoded=(%.4f,%.4f,%.4f,%.4f) "
                        "luminance=%.2f nits expected=%.2f nits\n",
                        mode == libliui::core::ColorMode::scrgb_linear
                            ? "scrgb"
                            : mode == libliui::core::ColorMode::bt2100_pq
                                  ? "bt2100"
                                  : "display-p3",
                        static_cast<double>(level),
                        static_cast<double>(pixel[0]),
                        static_cast<double>(pixel[1]),
                        static_cast<double>(pixel[2]),
                        static_cast<double>(pixel[3]),
                        static_cast<double>(nits),
                        static_cast<double>(expected_nits));
                } else {
                    ok = false;
                }
                if (!ok) {
                    failed.store(true);
                }
                (void)application->stop();
            });
        (void)window->request_frame();
    };

    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 400, .height = 300,
                                       .title = "libliui HDR raw verify"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    window.emplace(std::move(*created));
    const auto requested = window->set_color_mode(*mode);
    if (!requested) {
        std::fprintf(stderr, "set_color_mode failed: %s\n",
                     requested.error().message.data());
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
    if (!run || failed.load()) {
        std::fprintf(stderr, "HDR raw verification failed\n");
        return 1;
    }
    return 0;
}
