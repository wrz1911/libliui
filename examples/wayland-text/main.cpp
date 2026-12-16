#include <algorithm>
#include <array>
#include <chrono>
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
#include "ui/painter.hpp"
#include "wl/display.hpp"
#include "wl/window.hpp"

namespace {

using libliui::ui::Align;
using libliui::ui::Color;
using libliui::ui::Painter;
using libliui::ui::Rect;
using libliui::ui::TextStyle;

Color rgb(std::uint32_t value, float alpha = 1.0f) {
    return Color{
        static_cast<float>((value >> 16) & 0xffu) / 255.0f,
        static_cast<float>((value >> 8) & 0xffu) / 255.0f,
        static_cast<float>(value & 0xffu) / 255.0f,
        alpha,
    };
}

TextStyle style(float size, Color color) {
    return TextStyle{.size = size, .color = color, .features = 0, .silhouette = false, .face = libliui::text::no_face};
}

struct Palette {
    Color window;
    Color surface;
    Color border;
    Color text;
    Color text_muted;
    Color accent;
    Color on_accent;
};

void draw_card(Painter &p, Rect card, const Palette &palette, std::string_view label, std::string_view title) {
    p.rect(card, palette.surface, 18.0f, palette.border, 1.0f);

    const float x = card.x + 28.0f;
    p.text(x, card.y + 48.0f, label, style(14.0f, palette.text_muted));
    p.text(x, card.y + 122.0f, title, style(42.0f, palette.accent));
    p.text(x, card.y + 172.0f, "天地玄黄，宇宙洪荒。", style(18.0f, palette.text));
    p.text(x, card.y + 204.0f, "日月盈昃，辰宿列张。", style(18.0f, palette.text));
    p.text(x, card.y + 252.0f, "HarfBuzz + FreeType + Fontconfig", style(14.0f, palette.text_muted));
    p.text(x, card.y + 280.0f, "Vulkan 1.3 · Wayland · sd-event", style(14.0f, palette.text_muted));

    const Rect button{card.x + 28.0f, card.y + card.h - 78.0f, 160.0f, 40.0f};
    p.rect(button, palette.accent, 20.0f);
    p.text_in(button, "原生窗口", style(16.0f, palette.on_accent), Align::center);
}

void draw_scene(Painter &p, int width, int height, bool dark) {
    const Palette dark_palette{
        .window = rgb(0x08080a),
        .surface = rgb(0x111114),
        .border = rgb(0x26262e),
        .text = rgb(0xf5f5f7),
        .text_muted = rgb(0x8e8e98),
        .accent = rgb(0xe4e4ea),
        .on_accent = rgb(0x08080a),
    };
    const Palette light_palette{
        .window = rgb(0xededf2),
        .surface = rgb(0xfafafc),
        .border = rgb(0xdfdfe8),
        .text = rgb(0x141419),
        .text_muted = rgb(0x666674),
        .accent = rgb(0xc4323b),
        .on_accent = rgb(0xffffff),
    };
    const Palette &background = dark ? dark_palette : light_palette;

    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    p.rect({0.0f, 0.0f, w, h}, background.window, 0.0f);

    p.text(32.0f, 54.0f, "libliui · 离为火", style(28.0f, background.text));
    p.text(32.0f, 84.0f, "Linux 库层原型 · 原生 Wayland + Vulkan 1.3", style(14.0f, background.text_muted));

    const float gap = 24.0f;
    const float top = 112.0f;
    const float bottom = h - 32.0f;
    const float card_w = (w - 64.0f - gap) * 0.5f;
    const float card_h = std::max(220.0f, bottom - top);

    draw_card(p, {32.0f, top, card_w, card_h}, dark_palette, "Dark · Obsidian", "暗色");
    draw_card(p, {32.0f + card_w + gap, top, card_w, card_h}, light_palette, "Light · Paper", "亮色");
}

void write_ppm_bgra(const std::string &path, const std::uint8_t *bgra, std::uint32_t width, std::uint32_t height) {
    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        std::fprintf(stderr, "cannot open capture path %s\n", path.c_str());
        return;
    }
    std::fprintf(file, "P6\n%u %u\n255\n", width, height);
    std::string row;
    row.resize(static_cast<size_t>(width) * 3);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t *src = bgra + static_cast<size_t>(y) * width * 4;
        for (std::uint32_t x = 0; x < width; ++x) {
            row[static_cast<size_t>(x) * 3 + 0] = static_cast<char>(src[x * 4 + 2]);
            row[static_cast<size_t>(x) * 3 + 1] = static_cast<char>(src[x * 4 + 1]);
            row[static_cast<size_t>(x) * 3 + 2] = static_cast<char>(src[x * 4 + 0]);
        }
        std::fwrite(row.data(), 1, row.size(), file);
    }
    std::fclose(file);
}

} // namespace

int main(int argc, char **argv) {
    std::uint64_t quit_after_ms = 0;
    std::string capture_path;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            quit_after_ms = std::strtoull(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0') {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            continue;
        }
        if (arg == "--capture" && i + 1 < argc) {
            capture_path = argv[++i];
            continue;
        }
        std::fprintf(stderr, "usage: %s [--quit-after-ms N] [--capture FILE.ppm]\n", argv[0]);
        return 2;
    }

    try {
        libliui::Loop loop;
        libliui::wl::Display display(loop);
        libliui::gfx::Context gpu(display.display);
        libliui::gfx::Renderer renderer(gpu);

        libliui::text::Fonts fonts{libliui::text::FontSpec{}};
        libliui::text::Shaper shaper{fonts};
        libliui::text::Atlas atlas{renderer, fonts};
        libliui::ui::Painter painter{atlas, shaper, fonts};

        bool dirty = true;
        bool render_scheduled = false;
        std::unique_ptr<libliui::wl::Window> window;
        libliui::gfx::Target *target = nullptr;
        std::function<void()> schedule_render;
        std::function<void()> render_frame;

        libliui::wl::Window::Callbacks callbacks{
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
            .pointer = [&](const libliui::wl::PointerEvent &) {},
            .key =
                [&](const libliui::wl::KeyEvent &event) {
                    if (event.pressed && event.keysym == XKB_KEY_Escape) {
                        loop.quit();
                    }
                },
            .focus = [&](bool) {},
            .text_input = [&](const libliui::wl::TextInputEvent &) {},
        };

        window = std::make_unique<libliui::wl::Window>(display, std::move(callbacks), 960, 600);
        window->set_title("libliui · 离为火");
        target = renderer.create_target(display.display, window->surface());
        if (!capture_path.empty()) {
            renderer.capture_next(*target, [capture_path](std::uint8_t *bgra, std::uint32_t width, std::uint32_t height) {
                write_ppm_bgra(capture_path, bgra, width, height);
            });
        }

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
            painter.begin(static_cast<float>(window->scale()),
                          static_cast<float>(window->margin()),
                          static_cast<float>(window->margin()));
            draw_scene(painter, window->width(), window->height(), true);

            const std::array<float, 4> clear{0.0f, 0.0f, 0.0f, 1.0f};
            renderer.draw(*target, painter.prims(), clear, [&] {
                window->prepare_present();
            });

            if (dirty) {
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
                if (!dirty || !window || target == nullptr) {
                    return;
                }
                if (window->frame_pending()) {
                    return;
                }
                render_frame();
            });
        };

        if (quit_after_ms > 0) {
            loop.after(std::chrono::milliseconds(quit_after_ms), [&] {
                loop.quit();
            });
        }

        schedule_render();
        loop.run();

        if (target != nullptr) {
            renderer.destroy_target(target);
            target = nullptr;
        }
        window.reset();
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "libliui wayland text demo failed: %s\n", error.what());
        return 1;
    }
}
