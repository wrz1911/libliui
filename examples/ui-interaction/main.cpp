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

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/input.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/interaction.hpp"
#include "libliui/ui/theme.hpp"

namespace {

using libliui::core::Canvas;
using libliui::core::KeyEvent;
using libliui::core::PointerEvent;
using libliui::core::Rect;
using libliui::ui::ButtonDesc;
using libliui::ui::ButtonKind;
using libliui::ui::ButtonState;
using libliui::ui::InteractionContext;
using libliui::ui::InteractionFlags;
using libliui::ui::InteractionId;
using libliui::ui::InteractionInput;
using libliui::ui::InteractionState;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;
using libliui::ui::ThemeKind;
using libliui::ui::TextRole;

constexpr float window_width = 720.0f;
constexpr float window_height = 460.0f;

constexpr InteractionId theme_button = 1;
constexpr InteractionId count_button = 2;
constexpr InteractionId disabled_button = 3;

constexpr Rect theme_rect{48.0f, 152.0f, 220.0f, 44.0f};
constexpr Rect count_rect{48.0f, 208.0f, 220.0f, 44.0f};
constexpr Rect disabled_rect{48.0f, 264.0f, 220.0f, 44.0f};

constexpr InteractionFlags focusable_button =
    InteractionFlags::focusable | InteractionFlags::activatable;

struct State {
    InteractionContext interaction;
    std::vector<PointerEvent> pointer_events;
    std::vector<KeyEvent> key_events;
    bool dark = true;
    int count = 0;
};

ButtonState button_state(const InteractionState &state,
                         bool disabled = false) {
    ButtonState result = ButtonState::none;
    if (state.hovered) {
        result = result | ButtonState::hovered;
    }
    if (state.pressed || state.held) {
        result = result | ButtonState::pressed;
    }
    // Only keyboard/programmatic visible focus draws the ring.
    if (state.focused && state.focus_visible) {
        result = result | ButtonState::focused;
    }
    if (disabled) {
        result = result | ButtonState::disabled;
    }
    return result;
}

void draw(Canvas &canvas, const Theme &theme, const State &state,
          const InteractionState &theme_state,
          const InteractionState &count_state,
          const InteractionState &disabled_state) {
    const auto size = canvas.size();
    if (!size) {
        return;
    }
    libliui::ui::Canvas ui(canvas, theme);
    (void)ui.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                  ThemeColor::bg);

    (void)ui.draw_text(48.0f, 62.0f, "libliui interaction",
                       TextRole::title, ThemeColor::text);
    (void)ui.draw_text(
        48.0f, 92.0f,
        "一项互动能力：点击、Tab 焦点、Enter/Space 激活",
        TextRole::body, ThemeColor::text_dim);
    (void)ui.draw_text(
        48.0f, 116.0f,
        "只使用公开头文件；交互法由 InteractionContext 提供，视觉由应用决定。",
        TextRole::caption, ThemeColor::text_dim);

    (void)libliui::ui::draw_button(
        ui, theme_rect,
        ButtonDesc{.label = "切换主题", .kind = ButtonKind::primary,
                   .state = button_state(theme_state)});
    (void)libliui::ui::draw_button(
        ui, count_rect,
        ButtonDesc{.label = "计数 +1", .kind = ButtonKind::secondary,
                   .state = button_state(count_state)});
    (void)libliui::ui::draw_button(
        ui, disabled_rect,
        ButtonDesc{.label = "禁用按钮", .kind = ButtonKind::ghost,
                   .state = button_state(disabled_state, true)});

    const std::string count_text =
        "计数：" + std::to_string(state.count);
    (void)ui.draw_text(312.0f, 178.0f, count_text, TextRole::body,
                       ThemeColor::text);
    const std::string theme_text =
        state.dark ? "主题：暗色 · Obsidian" : "主题：亮色 · Paper";
    (void)ui.draw_text(312.0f, 206.0f, theme_text, TextRole::body,
                       ThemeColor::text_dim);
    (void)ui.draw_text(
        312.0f, 234.0f, "Tab 移动焦点 · Enter/Space 激活 · Esc 退出",
        TextRole::caption, ThemeColor::text_dim);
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
        auto application = libliui::core::Application::create(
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

        State app_state;
        std::optional<libliui::core::Window> window;

        libliui::core::Window::Callbacks callbacks{
            .frame =
                [&](Canvas &canvas) {
                    auto &state = app_state;
                    InteractionContext &interaction = state.interaction;
                    interaction.begin_frame(InteractionInput{
                        std::span<const PointerEvent>(state.pointer_events),
                        std::span<const KeyEvent>(state.key_events)});
                    state.pointer_events.clear();
                    state.key_events.clear();

                    const InteractionState theme_state =
                        interaction.interact(theme_button, theme_rect,
                                             focusable_button);
                    const InteractionState count_state =
                        interaction.interact(count_button, count_rect,
                                             focusable_button);
                    const InteractionState disabled_state =
                        interaction.interact(disabled_button, disabled_rect,
                                             focusable_button |
                                                 InteractionFlags::disabled);
                    if (theme_state.clicked) {
                        state.dark = !state.dark;
                    }
                    if (count_state.clicked) {
                        ++state.count;
                    }
                    interaction.end_frame();

                    const Theme &theme =
                        state.dark ? *dark_theme : *light_theme;
                    draw(canvas, theme, state, theme_state, count_state,
                         disabled_state);
                },
            .close = [&] { (void)application->stop(); },
            .pointer =
                [&](const PointerEvent &event) {
                    app_state.pointer_events.push_back(event);
                    if (window) {
                        (void)window->request_frame();
                    }
                },
            .key =
                [&](const KeyEvent &event) {
                    if (event.pressed &&
                        event.keysym == XKB_KEY_Escape) {
                        (void)application->stop();
                        return;
                    }
                    KeyEvent copy = event;
                    copy.text = {};
                    app_state.key_events.push_back(copy);
                    if (window) {
                        (void)window->request_frame();
                    }
                },
        };
        auto created = libliui::core::Window::create(
            *application,
            libliui::core::Window::Options{
                .width = static_cast<std::uint32_t>(window_width),
                .height = static_cast<std::uint32_t>(window_height),
                .title = "libliui interaction demo",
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
        std::fprintf(stderr, "libliui interaction demo failed: %s\n",
                     error.what());
        return 1;
    }
}
