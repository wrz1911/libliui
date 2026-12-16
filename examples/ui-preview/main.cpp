#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iterator>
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
#include "ui/layout.hpp"
#include "ui/painter.hpp"
#include "ui/theme.hpp"
#include "ui/ui.hpp"
#include "wl/display.hpp"
#include "wl/window.hpp"

namespace {

using namespace libliui;
using ui::Align;
using ui::ButtonKind;
using ui::Color;
using ui::FrameInput;
using ui::Id;
using ui::Painter;
using ui::Rect;
using ui::TextStyle;
using ui::Theme;
using ui::Ui;

namespace layout = libliui::ui::layout;

struct PanelState {
    std::string name;
    std::string notes;
    float value = 0.35f;
    bool enabled = true;
    int tab = 0;
    int segment = 1;
    std::string search;
};

void draw_panel(Ui &ui, const Theme &theme, Rect panel, Id base, PanelState &state, std::string_view mode, bool dark) {
    const Theme &saved = ui.use_theme(theme);
    ui.push_id(base);

    ui.label({panel.x + 24, panel.y + 26, panel.w - 48, 20}, mode, theme.style(ui::type::caption, theme.text_dim));
    ui.label({panel.x + 24, panel.y + 50, panel.w - 48, 38}, "通用控件", theme.style(ui::type::display, theme.accent));

    Rect r{panel.x + 24, panel.y + 100, panel.w - 48, panel.h - 124};
    struct ButtonSpec {
        const char *label;
        ButtonKind kind;
    };
    constexpr ButtonSpec button_specs[] = {
        {"保存", ButtonKind::primary},
        {"取消", ButtonKind::secondary},
        {"重置", ButtonKind::ghost},
        {"应用", ButtonKind::tonal},
    };
    const Rect buttons_area = ui::cut_top(r, 40);
    const std::array<layout::Item, std::size(button_specs)> button_items{{
        {.width = 88.0f, .height = 40.0f},
        {.width = 88.0f, .height = 40.0f},
        {.width = 88.0f, .height = 40.0f},
        {.width = 88.0f, .height = 40.0f},
    }};
    const layout::Result button_row = layout::flow(
        buttons_area,
        button_items,
        layout::FlowOptions{.wrap = true, .gap = 8.0f, .cross_gap = 8.0f});
    for (std::size_t i = 0; i < std::size(button_specs); ++i) {
        (void)ui.button(ui.id(button_specs[i].label), button_row.rects[i], button_specs[i].label,
                        button_specs[i].kind);
    }

    Rect row = ui::cut_top(r, 42);
    const Rect toggle_rect{row.x, row.y + 8, 38, 22};
    if (ui.toggle(ui.id("enabled"), toggle_rect, state.enabled)) {
    }
    ui.label({toggle_rect.x + 50, row.y + 8, 90, 24}, "启用动画", theme.style(ui::type::label, theme.text));
    const Rect slider_rect{row.x + 150, row.y + 11, std::max(80.0f, row.w - 160), 16};
    if (ui.slider(ui.id("value"), slider_rect, state.value)) {
    }

    Rect tabs_rect = ui::cut_top(r, 38);
    static constexpr std::array<std::string_view, 3> tab_labels{"概览", "动画", "输入"};
    if (ui.tabs(ui.id("tabs"), tabs_rect, tab_labels, state.tab)) {
    }
    Rect segments_rect = ui::cut_top(r, 38);
    static constexpr std::array<std::string_view, 3> segments{"小", "中", "大"};
    if (ui.segmented(ui.id("segments"), segments_rect, segments, state.segment)) {
    }

    Rect text_row = ui::cut_top(r, 44);
    (void)ui.text_box(ui.id("name"), text_row, state.name, "输入名称", "search", "Ctrl K");
    Rect search_row = ui::cut_top(r, 44);
    (void)ui.text_box(ui.id("search"), search_row, state.search, "搜索控件", "search");

    Rect area = ui::cut_top(r, 116);
    ui.text_area(ui.id("notes"), area, state.notes, "写下你的想法", true);

    Rect footer = ui::cut_top(r, 52);
    if (ui.icon_button(ui.id("settings"), ui::cut_left(footer, 40), "settings", 18, false, "设置")) {
    }
    (void)ui.chip(ui.id("chip-a"), ui::cut_left(footer, 88), "已选中", true, "check");
    (void)ui.chip(ui.id("chip-b"), ui::cut_left(footer, 84), "可切换", false);
    ui.spinner({footer.x + 8, footer.y + 10, 26, 26}, dark ? theme.accent : theme.accent, 2.0f);
    ui.skeleton({footer.x + 52, footer.y + 14, 120, 14}, 7.0f);
    (void)ui.link(ui.id("link"), {footer.x + 190, footer.y + 10, 120, 32}, "查看文档", theme.style(ui::type::label, theme.accent));

    if (state.tab == 0) {
        ui.label({panel.x + 24, panel.y + panel.h - 32, panel.w - 48, 18}, "HiDPI · CJK · Vulkan 1.3 · sd-event", theme.style(ui::type::caption, theme.faint()));
    }

    ui.pop_id();
    ui.use_theme(saved);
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
        Loop loop;
        wl::Display display(loop);
        gfx::Context gpu(display.display);
        gfx::Renderer renderer(gpu);

        text::Fonts fonts{text::FontSpec{}};
        text::Shaper shaper{fonts};
        text::Atlas atlas{renderer, fonts};
        Painter painter{atlas, shaper, fonts};
        Ui ui;
        FrameInput input;
        const Theme dark = Theme::dark_theme();
        const Theme light = Theme::light();
        PanelState left_state{.name = "", .notes = "天地玄黄，宇宙洪荒。\n日月盈昃，辰宿列张。"};
        PanelState right_state{.name = "奇门", .notes = "先画图，发现缺口，再补库级能力。", .value = 0.65f, .enabled = false, .tab = 1, .search = "动画"};
        const auto epoch = std::chrono::steady_clock::now();

        bool dirty = true;
        bool render_scheduled = false;
        std::unique_ptr<wl::Window> window;
        gfx::Target *target = nullptr;
        std::function<void()> schedule_render;
        std::function<void()> render_frame;

        wl::Window::Callbacks callbacks{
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
            .pointer = [&](const wl::PointerEvent &) {},
            .key =
                [&](const wl::KeyEvent &event) {
                    if (event.pressed && event.keysym == XKB_KEY_Escape) {
                        loop.quit();
                    }
                },
            .focus = [&](bool) {},
            .text_input = [&](const wl::TextInputEvent &) {},
        };

        window = std::make_unique<wl::Window>(display, std::move(callbacks), 1120, 680);
        window->set_title("libliui_ui · 通用控件预览");
        target = renderer.create_target(display.display, window->surface());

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
            shaper.begin_frame(text::Shaper::Surface::window);
            painter.begin(static_cast<float>(window->scale()),
                          static_cast<float>(window->margin()),
                          static_cast<float>(window->margin()));

            const float w = static_cast<float>(window->width());
            const float h = static_cast<float>(window->height());
            painter.rect({0, 0, w, h}, dark.bg, 0.0f);
            painter.text(28.0f, 48.0f, "libliui_ui", dark.style(ui::type::display, dark.text));
            painter.text(28.0f, 74.0f, "即时模式 · 动画 · 控件 · 文本编辑 · 只保留通用能力", dark.style(ui::type::caption, dark.text_dim));

            const float margin = 24.0f;
            const float gap = 20.0f;
            const float top = 94.0f;
            const float panel_w = (w - margin * 2.0f - gap) * 0.5f;
            const float panel_h = h - top - margin;
            const Rect left{margin, top, panel_w, panel_h};
            const Rect right{margin + panel_w + gap, top, panel_w, panel_h};
            painter.rect(left, dark.surface, dark.radius_window(0.0f), dark.line(1.2f), 1.0f);
            painter.rect(right, light.surface, light.radius_window(0.0f), light.line(1.2f), 1.0f);

            input.mods = 0;
            ui.begin(painter, dark, w, h, std::chrono::duration<double>(std::chrono::steady_clock::now() - epoch).count(), input);
            draw_panel(ui, dark, left, ui.id("left"), left_state, "Dark · Obsidian", true);
            draw_panel(ui, light, right, ui.id("right"), right_state, "Light · Paper", false);
            ui.end();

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
                if (!dirty || !window || target == nullptr || window->frame_pending()) {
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
        std::fprintf(stderr, "libliui UI preview failed: %s\n", error.what());
        return 1;
    }
}
