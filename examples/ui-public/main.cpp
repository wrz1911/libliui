#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/i18n.hpp"
#include "libliui/ui/theme.hpp"

namespace {

using libliui::core::Canvas;
using libliui::core::Color;
using libliui::core::PointerButton;
using libliui::core::PointerEvent;
using libliui::core::PointerEventType;
using libliui::core::Rect;
using libliui::core::TextStyle;
using libliui::ui::Catalog;
using libliui::ui::Locale;
using libliui::ui::MessageArgument;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;
using libliui::ui::ThemeKind;
using libliui::ui::ThemeMetric;

constexpr float window_width = 720.0f;
constexpr float window_height = 480.0f;
constexpr Rect toggle_button{48.0f, 392.0f, 190.0f, 40.0f};

Color color(const Theme &theme, ThemeColor token) {
    const auto value = theme.color(token);
    return value ? *value : Color{};
}

float metric(const Theme &theme, ThemeMetric token) {
    const auto value = theme.metric(token);
    return value ? *value : 0.0f;
}

std::string translated(const Catalog &catalog, const Locale &locale,
                       std::string_view key) {
    auto value = catalog.translate(locale, key);
    return value ? *value : std::string(key);
}

std::string formatted(const Catalog &catalog, const Locale &locale,
                      std::string_view key, std::string_view argument) {
    auto value = catalog.format(locale, key,
                                {MessageArgument::from_text(std::string(argument))});
    return value ? *value : std::string(key);
}

void draw(Canvas &canvas, const Theme &theme, const Catalog &catalog,
          const Locale &locale, bool dark) {
    const auto size = canvas.size();
    if (!size) {
        return;
    }
    const Color bg = color(theme, ThemeColor::bg);
    const Color surface = color(theme, ThemeColor::surface);
    const Color border = color(theme, ThemeColor::border);
    const Color text = color(theme, ThemeColor::text);
    const Color dim = color(theme, ThemeColor::text_dim);
    const Color accent = color(theme, ThemeColor::accent);
    const Color on_accent = color(theme, ThemeColor::on_accent);
    const float radius = metric(theme, ThemeMetric::radius);

    (void)canvas.fill_rect({0.0f, 0.0f, size->width, size->height}, bg, 0.0f);
    (void)canvas.draw_text(48.0f, 54.0f,
                           translated(catalog, locale, "title"),
                           TextStyle{.size = 28.0f, .color = text});
    (void)canvas.draw_text(48.0f, 82.0f,
                           translated(catalog, locale, "subtitle"),
                           TextStyle{.size = 14.0f, .color = dim});

    const Rect panel{48.0f, 112.0f, size->width - 96.0f, 244.0f};
    (void)canvas.fill_rect(panel, surface, radius * 1.2f);
    (void)canvas.stroke_rect(panel, border, radius * 1.2f, 1.0f);
    (void)canvas.draw_text(
        panel.x + 28.0f, panel.y + 46.0f,
        translated(catalog, locale, "greeting"),
        TextStyle{.size = 20.0f, .color = accent});
    (void)canvas.draw_text(
        panel.x + 28.0f, panel.y + 82.0f,
        formatted(catalog, locale, "greeting_format", "public UI"),
        TextStyle{.size = 15.0f, .color = text});
    (void)canvas.draw_text(
        panel.x + 28.0f, panel.y + 124.0f,
        translated(catalog, locale, "body"),
        TextStyle{.size = 14.0f, .color = dim});
    (void)canvas.draw_text(
        panel.x + 28.0f, panel.y + 172.0f,
        translated(catalog, locale,
                   dark ? "theme_dark" : "theme_light"),
        TextStyle{.size = 14.0f, .color = text});
    (void)canvas.draw_hairline(
        Rect{panel.x + 28.0f, panel.y + 198.0f, panel.width - 56.0f, 1.0f},
        color(theme, ThemeColor::line));
    (void)canvas.draw_text(
        panel.x + 28.0f, panel.y + 226.0f,
        "libliui_ui::Theme + libliui_ui::Locale",
        TextStyle{.size = 13.0f, .color = dim});

    (void)canvas.fill_rect(toggle_button, accent, radius);
    (void)canvas.draw_text(
        toggle_button.x + 28.0f, toggle_button.y + 26.0f,
        translated(catalog, locale, "toggle"),
        TextStyle{.size = 14.0f, .color = on_accent});
}

} // namespace

int main(int argc, char **argv) {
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
        auto application =
            libliui::core::Application::create(
                libliui::core::Backend::Wayland);
        if (!application) {
            std::fprintf(stderr, "application_create failed\n");
            return 1;
        }

        auto dark_theme = Theme::create(ThemeKind::dark);
        auto light_theme = Theme::create(ThemeKind::light);
        if (!dark_theme || !light_theme) {
            std::fprintf(stderr, "theme_create failed\n");
            return 1;
        }
        auto catalog = Catalog::create();
        auto locale = Locale::from_environment();
        if (!locale) {
            locale = Locale::parse("en-US");
        }
        if (!catalog || !locale) {
            std::fprintf(stderr, "locale/catalog setup failed\n");
            return 1;
        }
        if (!catalog->add("en", "title", "Public UI · libliui").has_value() ||
            !catalog->add("en", "subtitle",
                          "Theme + locale through the public libliui_ui ABI")
                 .has_value() ||
            !catalog->add("en", "greeting", "Public UI layer").has_value() ||
            !catalog->add("en", "greeting_format", "Hello, {0}!").has_value() ||
            !catalog->add("en", "body",
                          "This scene uses libliui_core Canvas and "
                          "libliui_ui::Theme/Locale only.")
                 .has_value() ||
            !catalog->add("en", "theme_dark",
                          "Current: Dark · Obsidian").has_value() ||
            !catalog->add("en", "theme_light",
                          "Current: Light · Paper").has_value() ||
            !catalog->add("en", "toggle", "Toggle theme").has_value() ||
            !catalog->add("zh-CN", "title", "公开 UI · libliui").has_value() ||
            !catalog->add("zh-CN", "subtitle",
                          "通过公开 libliui_ui ABI 使用主题与本地化")
                 .has_value() ||
            !catalog->add("zh-CN", "greeting", "公开 UI 层").has_value() ||
            !catalog->add("zh-CN", "greeting_format",
                          "你好，{0}！").has_value() ||
            !catalog->add("zh-CN", "body",
                          "本场景只使用 libliui_core Canvas 与 "
                          "libliui_ui::Theme/Locale。")
                 .has_value() ||
            !catalog->add("zh-CN", "theme_dark",
                          "当前：暗色 · Obsidian").has_value() ||
            !catalog->add("zh-CN", "theme_light",
                          "当前：亮色 · Paper").has_value() ||
            !catalog->add("zh-CN", "toggle", "切换主题").has_value()) {
            std::fprintf(stderr, "catalog setup failed\n");
            return 1;
        }

        bool dark_active = true;
        std::optional<libliui::core::Window> window;
        libliui::core::Window::Callbacks callbacks{
            .frame =
                [&](Canvas &canvas) {
                    draw(canvas, dark_active ? *dark_theme : *light_theme,
                         *catalog, *locale, dark_active);
                },
            .close = {},
            .pointer =
                [&](const PointerEvent &event) {
                    if (event.type == PointerEventType::release &&
                        event.button == PointerButton::left &&
                        !event.cancelled &&
                        event.x >= toggle_button.x &&
                        event.x < toggle_button.x + toggle_button.width &&
                        event.y >= toggle_button.y &&
                        event.y < toggle_button.y + toggle_button.height) {
                        dark_active = !dark_active;
                        if (window) {
                            (void)window->request_frame();
                        }
                    }
                },
            .touch = {},
            .tablet = {},
            .tablet_pad = {},
            .drag = {},
            .drag_source = {},
            .pointer_constraint = {},
            .key =
                [&](const libliui::core::KeyEvent &event) {
                    if (event.pressed &&
                        event.keysym == XKB_KEY_Escape) {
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
                .width = static_cast<std::uint32_t>(window_width),
                .height = static_cast<std::uint32_t>(window_height),
                .title = "libliui public UI demo",
            },
            std::move(callbacks));
        if (!created) {
            std::fprintf(stderr, "window_create failed\n");
            return 1;
        }
        window.emplace(std::move(*created));

        std::optional<std::jthread> quit_thread;
        if (quit_after_ms > 0) {
            quit_thread.emplace([&application, quit_after_ms] {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(quit_after_ms));
                (void)application->stop();
            });
        }

        const auto run_result = application->run();
        if (quit_thread) {
            quit_thread->join();
        }
        if (!run_result) {
            std::fprintf(stderr, "application_run failed\n");
            return 1;
        }
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "libliui public UI demo failed: %s\n",
                     error.what());
        return 1;
    }
}
