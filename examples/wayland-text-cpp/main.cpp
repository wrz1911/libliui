#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

namespace {

using libliui::core::Canvas;
using libliui::core::Color;
using libliui::core::Rect;
using libliui::core::TextStyle;

Color rgb(unsigned value) {
    return Color{
        static_cast<float>((value >> 16) & 0xffu) / 255.0f,
        static_cast<float>((value >> 8) & 0xffu) / 255.0f,
        static_cast<float>(value & 0xffu) / 255.0f,
        1.0f,
    };
}

TextStyle style(float size, Color color) {
    return TextStyle{.size = size, .color = color};
}

struct Palette {
    Color window;
    Color surface;
    Color text;
    Color text_muted;
    Color accent;
    Color on_accent;
};

void draw_card(Canvas &canvas, Rect card, const Palette &palette, std::string_view label, std::string_view title) {
    (void)canvas.fill_rect(card, palette.surface, 18.0f);

    const float x = card.x + 28.0f;
    (void)canvas.draw_text(x, card.y + 48.0f, label, style(14.0f, palette.text_muted));
    (void)canvas.draw_text(x, card.y + 122.0f, title, style(42.0f, palette.accent));
    (void)canvas.draw_text(x, card.y + 172.0f, "天地玄黄，宇宙洪荒。", style(18.0f, palette.text));
    (void)canvas.draw_text(x, card.y + 204.0f, "日月盈昃，辰宿列张。", style(18.0f, palette.text));
    (void)canvas.draw_text(x, card.y + 252.0f, "HarfBuzz + FreeType + Fontconfig", style(14.0f, palette.text_muted));
    (void)canvas.draw_text(x, card.y + 280.0f, "Vulkan 1.3 · Wayland · sd-event", style(14.0f, palette.text_muted));

    const Rect button{card.x + 28.0f, card.y + card.height - 78.0f, 160.0f, 40.0f};
    (void)canvas.fill_rect(button, palette.accent, 20.0f);
    (void)canvas.draw_text(button.x + 34.0f, button.y + 26.0f, "原生窗口", style(16.0f, palette.on_accent));
}

void draw_scene(Canvas &canvas, float width, float height) {
    const Palette dark{
        .window = rgb(0x08080a),
        .surface = rgb(0x111114),
        .text = rgb(0xf5f5f7),
        .text_muted = rgb(0x8e8e98),
        .accent = rgb(0xe4e4ea),
        .on_accent = rgb(0x08080a),
    };
    const Palette light{
        .window = rgb(0xededf2),
        .surface = rgb(0xfafafc),
        .text = rgb(0x141419),
        .text_muted = rgb(0x666674),
        .accent = rgb(0xc4323b),
        .on_accent = rgb(0xffffff),
    };

    (void)canvas.fill_rect({0.0f, 0.0f, width, height}, dark.window, 0.0f);
    (void)canvas.draw_icon("qimen-mark", Rect{32.0f, 30.0f, 22.0f, 22.0f}, dark.accent);
    (void)canvas.draw_text(64.0f, 54.0f, "libliui · 离为火", style(28.0f, dark.text));
    (void)canvas.draw_text(64.0f, 84.0f, "Linux 库层原型 · 原生 Wayland + Vulkan 1.3", style(14.0f, dark.text_muted));

    const float gap = 24.0f;
    const float top = 112.0f;
    const float bottom = height - 32.0f;
    const float card_width = (width - 64.0f - gap) * 0.5f;
    const float card_height = bottom - top > 220.0f ? bottom - top : 220.0f;
    draw_card(canvas, {32.0f, top, card_width, card_height}, dark, "Dark · Obsidian", "暗色");
    draw_card(canvas, {32.0f + card_width + gap, top, card_width, card_height}, light, "Light · Paper", "亮色");
}

} // namespace

int main(int argc, char **argv) {
    constexpr std::string_view qimen_mark =
        R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><circle cx="12" cy="12" r="8"/><path d="M12 4v16M4 12h16"/></svg>)";
    unsigned quit_after_ms = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
            continue;
        }
        std::fprintf(stderr, "usage: %s [--quit-after-ms N]\n", argv[0]);
        return 2;
    }

    try {
        const auto icon = libliui::core::register_icon("qimen-mark", qimen_mark);
        if (!icon) {
            std::fprintf(stderr, "register_icon failed: %s\n",
                         std::string_view(icon.error().message).data());
            return 1;
        }

        auto application = libliui::core::Application::create(libliui::core::Backend::Wayland);
        if (!application) {
            std::fprintf(stderr, "application_create failed: %s\n",
                         std::string_view(application.error().message).data());
            return 1;
        }

        std::optional<libliui::core::Window> window;
        libliui::core::Window::Callbacks callbacks{
            .frame =
                [](Canvas &canvas) {
                    const auto size = canvas.size();
                    if (!size) {
                        return;
                    }
                    draw_scene(canvas, size->width, size->height);
                },
            .close = {},
            .pointer = {},
            .touch = {},
            .tablet = {},
            .tablet_pad = {},
            .drag = {},
            .drag_source = {},
            .pointer_constraint = {},
            .key =
                [&application](const libliui::core::KeyEvent &event) {
                    if (event.pressed && event.keysym == XKB_KEY_Escape) {
                        (void)application->stop();
                    }
                },
            .focus = {},
            .text_input = {},
            .paste = {},
            .state = {},
        };
        auto created = libliui::core::Window::create(
            *application,
            libliui::core::Window::Options{
                .width = 960,
                .height = 600,
                .title = "libliui · 离为火",
            },
            std::move(callbacks));
        if (!created) {
            std::fprintf(stderr, "window_create failed: %s\n",
                         std::string_view(created.error().message).data());
            return 1;
        }
        window.emplace(std::move(*created));

        std::optional<std::jthread> quit_thread;
        if (quit_after_ms > 0) {
            quit_thread.emplace([&application, quit_after_ms] {
                std::this_thread::sleep_for(std::chrono::milliseconds(quit_after_ms));
                (void)application->stop();
            });
        }

        const auto run_result = application->run();
        if (quit_thread) {
            quit_thread->join();
        }
        if (!run_result) {
            std::fprintf(stderr, "application_run failed: %s\n",
                         std::string_view(run_result.error().message).data());
            return 1;
        }
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "libliui C++ demo failed: %s\n", error.what());
        return 1;
    }
}
