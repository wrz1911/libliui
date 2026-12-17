#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <sys/epoll.h>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "a11y/atspi_bridge.hpp"
#include "core/loop.hpp"
#include "gfx/context.hpp"
#include "gfx/renderer.hpp"
#include "text/atlas.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/pointer_input.hpp"
#include "ui/tablet_pointer.hpp"
#include "ui/theme.hpp"
#include "ui/touch_pointer.hpp"
#include "ui/ui.hpp"
#include "wl/clipboard.hpp"
#include "wl/display.hpp"
#include "wl/window.hpp"

namespace {

using libliui::ui::Align;
using libliui::ui::ButtonKind;
using libliui::ui::Color;
using libliui::ui::FrameInput;
using libliui::ui::Id;
using libliui::ui::Painter;
using libliui::ui::Rect;
using libliui::ui::TextStyle;
using libliui::ui::Theme;

struct NotepadState {
    std::string path = "notes.txt";
    std::string text;
    std::string saved_text;
    std::string status = "就绪";
    bool dark = false;
    bool title_shadow = true;
    float oversample = 2.0f;
};

bool read_file(const std::string &path, std::string &text, std::string &error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "无法打开 " + path;
        return false;
    }
    text.assign(std::istreambuf_iterator<char>(input),
                std::istreambuf_iterator<char>());
    if (!input.good() && !input.eof()) {
        error = "读取失败 " + path;
        return false;
    }
    return true;
}

bool write_file(const std::string &path, std::string_view text,
                std::string &error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = "无法保存 " + path;
        return false;
    }
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) {
        error = "写入失败 " + path;
        return false;
    }
    return true;
}

std::string count_text(std::string_view text) {
    const std::size_t lines =
        static_cast<std::size_t>(
            std::count(text.begin(), text.end(), '\n')) +
        1;
    return std::to_string(text.size()) + " 字节 · " +
           std::to_string(lines) + " 行";
}

} // namespace

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    bool atspi_requested = false;
    std::string initial_path = "notes.txt";
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
            continue;
        }
        if (argument == "--atspi") {
            atspi_requested = true;
            continue;
        }
        if (!argument.empty() && argument.front() == '-') {
            std::fprintf(stderr,
                         "usage: %s [--quit-after-ms N] [--atspi] [file]\n",
                         argv[0]);
            return 2;
        }
        initial_path = std::string(argument);
    }

    try {
        NotepadState state;
        state.path = initial_path;
        std::string error;
        if (std::filesystem::exists(state.path)) {
            if (read_file(state.path, state.text, error)) {
                state.saved_text = state.text;
                state.status = "已打开 " + state.path;
            } else {
                state.status = error;
            }
        } else if (state.path == "notes.txt") {
            state.text =
                "Notepad · 原生切片\n\n"
                "这是一个用 libliui 构建的记事本 Demo。\n\n"
                "它使用：\n"
                "· Canvas 自绘标题与布局\n"
                "· 字形 1–4× 内部超采样\n"
                "· 预模糊字形阴影\n"
                "· IME / 剪贴板 / 文本选择\n\n"
                "Ctrl+S 保存 · Ctrl+O 打开 · Ctrl+N 新建\n"
                "Ctrl+T 切换主题 · Ctrl+W 切换字影\n";
            state.saved_text = state.text;
            state.status = "新建文档";
        }

        libliui::Loop loop;
        libliui::wl::Display display(loop);
        libliui::gfx::Context gpu(display.display);
        libliui::gfx::Renderer renderer(gpu);
        libliui::text::Fonts fonts{libliui::text::FontSpec{}};
        libliui::text::Shaper shaper(fonts);
        libliui::text::Atlas atlas(renderer, fonts);
        Painter painter(atlas, shaper, fonts);
        libliui::ui::Ui ui;
        libliui::ui::PointerInput pointer_input;
        libliui::ui::TouchPointer touch_pointer;
        libliui::ui::TabletPointer tablet_pointer;

        std::unique_ptr<libliui::ui::a11y::AtspiBridge> atspi;
        if (atspi_requested) {
            ui.set_accessibility_enabled(true);
            atspi = std::make_unique<libliui::ui::a11y::AtspiBridge>();
            std::string bridge_error;
            if (!atspi->start(&bridge_error, "libliui notepad")) {
                std::fprintf(stderr, "atspi unavailable: %s\n",
                             bridge_error.c_str());
                atspi.reset();
                ui.set_accessibility_enabled(false);
            }
        }

        FrameInput input;
        const Theme dark_base = Theme::dark_theme();
        const Theme light_base = Theme::light();
        const auto epoch = std::chrono::steady_clock::now();
        const auto now_seconds = [&] {
            return std::chrono::duration<double>(
                       std::chrono::steady_clock::now() - epoch)
                .count();
        };

        bool dirty = true;
        bool render_scheduled = false;
        std::string last_title;
        std::optional<std::string> pending_paste;
        std::unique_ptr<libliui::wl::Window> window;
        libliui::gfx::Target *target = nullptr;
        std::function<void()> schedule_render;
        std::function<void()> render_frame;

        const auto save = [&] {
            std::string save_error;
            state.status = write_file(state.path, state.text, save_error)
                               ? "已保存 " + state.path
                               : save_error;
            if (state.status.starts_with("已保存")) {
                state.saved_text = state.text;
            }
            if (window) {
                schedule_render();
            }
        };
        const auto open = [&] {
            std::string next;
            std::string open_error;
            if (read_file(state.path, next, open_error)) {
                state.text = std::move(next);
                state.saved_text = state.text;
                state.status = "已打开 " + state.path;
            } else {
                state.status = open_error;
            }
            if (window) {
                schedule_render();
            }
        };
        const auto new_document = [&] {
            state.text.clear();
            state.saved_text.clear();
            state.status = "新建文档";
            if (window) {
                schedule_render();
            }
        };
        const auto toggle_theme = [&] {
            state.dark = !state.dark;
            if (window) {
                schedule_render();
            }
        };
        const auto toggle_shadow = [&] {
            state.title_shadow = !state.title_shadow;
            if (window) {
                schedule_render();
            }
        };
        const auto cycle_oversample = [&] {
            const float next = state.oversample + 1.0f;
            state.oversample = next > 4.0f ? 1.0f : next;
            if (window) {
                schedule_render();
            }
        };

        libliui::wl::Window::Callbacks callbacks{
            .configure = [&](std::optional<bool>) {},
            .close = [&] { loop.quit(); },
            .frame = [&] {
                if (dirty) {
                    schedule_render();
                }
            },
            .pointer = [&](const libliui::wl::PointerEvent &event) {
                libliui::wl::PointerEvent local = event;
                if (window) {
                    const float margin = static_cast<float>(window->margin());
                    local.x -= margin;
                    local.y -= margin;
                }
                pointer_input.on_pointer(local);
                schedule_render();
            },
            .key = [&](const libliui::wl::KeyEvent &event) {
                if (event.pressed && (event.mods & libliui::wl::mod_ctrl)) {
                    if (event.keysym == XKB_KEY_s) {
                        save();
                        return;
                    }
                    if (event.keysym == XKB_KEY_o) {
                        open();
                        return;
                    }
                    if (event.keysym == XKB_KEY_n) {
                        new_document();
                        return;
                    }
                    if (event.keysym == XKB_KEY_t) {
                        toggle_theme();
                        return;
                    }
                    if (event.keysym == XKB_KEY_w) {
                        toggle_shadow();
                        return;
                    }
                }
                input.keys.push_back(event);
                schedule_render();
            },
            .focus = [&](bool) {},
            .text_input = [&](const libliui::wl::TextInputEvent &event) {
                input.delete_before += event.delete_before;
                input.delete_after += event.delete_after;
                input.commit += event.commit;
                if (event.preedit.empty()) {
                    input.preedit.reset();
                    input.preedit_cursor = -1;
                } else {
                    input.preedit = event.preedit;
                    input.preedit_cursor = event.preedit_cursor;
                }
                schedule_render();
            },
            .touch = [&](const libliui::wl::TouchEvent &event) {
                libliui::wl::TouchEvent local = event;
                if (window) {
                    const float margin = static_cast<float>(window->margin());
                    local.x -= margin;
                    local.y -= margin;
                }
                touch_pointer.on_touch(local);
                schedule_render();
            },
            .tablet = [&](const libliui::wl::TabletEvent &event) {
                libliui::wl::TabletEvent local = event;
                if (window) {
                    const float margin = static_cast<float>(window->margin());
                    local.x -= margin;
                    local.y -= margin;
                }
                tablet_pointer.on_tablet(local);
                schedule_render();
            },
            .tablet_pad = [&](const libliui::wl::TabletPadEvent &) {},
            .drag = [&](const libliui::wl::DragEvent &) {},
            .drag_source = [&](const libliui::wl::DragSourceEvent &) {},
            .pointer_constraint =
                [&](const libliui::wl::PointerConstraintEvent &) {},
        };

        window = std::make_unique<libliui::wl::Window>(
            display, std::move(callbacks), 1100, 720);
        window->set_app_id("libliui-notepad");
        window->set_title("Notepad · 原生切片");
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
            shaper.begin_frame(libliui::text::Shaper::Surface::window);
            painter.begin(static_cast<float>(window->scale()),
                          static_cast<float>(window->margin()),
                          static_cast<float>(window->margin()));
            painter.set_text_oversample(state.oversample);
            const Theme &theme = state.dark ? dark_base : light_base;
            const float w = static_cast<float>(window->width());
            const float h = static_cast<float>(window->height());
            const Rect toolbar{28.0f, 64.0f, w - 56.0f, 36.0f};
            const Rect editor{28.0f, 114.0f, w - 56.0f, h - 168.0f};
            const bool is_dirty = state.text != state.saved_text;

            painter.rect({0.0f, 0.0f, w, h}, theme.bg, 0.0f);
            TextStyle title = theme.style(libliui::ui::type::display, theme.text);
            if (state.title_shadow) {
                title.shadow_color = Color{0.0f, 0.0f, 0.0f, 0.45f};
                title.shadow_offset_x = 0.0f;
                title.shadow_offset_y = 2.0f;
                title.shadow_blur = 4.0f;
            }
            painter.text(28.0f, 48.0f, "Notepad", title);

            input.actions.clear();
            input.mods = display.input ? display.input->mods() : 0;
            if (pending_paste) {
                input.paste = std::move(*pending_paste);
                pending_paste.reset();
            }
            pointer_input.apply(input);
            touch_pointer.apply(input);
            tablet_pointer.apply(input);
            ui.begin(painter, theme, w, h, now_seconds(), input);
            ui.accessibility_window(ui.id("notepad-window"), {0, 0, w, h},
                                    "Notepad · 原生切片");
            ui.push_id(ui.id("notepad"));
            bool changed = false;
            if (ui.button(ui.id("new"), {toolbar.x, toolbar.y, 72.0f,
                                         toolbar.h},
                          "新建")) {
                new_document();
                changed = true;
            }
            if (ui.button(ui.id("open"), {toolbar.x + 78.0f, toolbar.y,
                                           72.0f, toolbar.h},
                          "打开")) {
                open();
                changed = true;
            }
            if (ui.button(ui.id("save"), {toolbar.x + 156.0f, toolbar.y,
                                           72.0f, toolbar.h},
                          "保存")) {
                save();
                changed = true;
            }
            const Rect path_rect{toolbar.x + 242.0f, toolbar.y,
                                 std::max(160.0f, w - 28.0f - 242.0f - 310.0f),
                                 toolbar.h};
            (void)ui.text_box(ui.id("path"), path_rect, state.path,
                              "文件路径");
            if (ui.button(ui.id("theme"), {w - 292.0f, toolbar.y, 104.0f,
                                            toolbar.h},
                          state.dark ? "主题：暗" : "主题：亮")) {
                toggle_theme();
                changed = true;
            }
            if (ui.button(ui.id("shadow"), {w - 182.0f, toolbar.y, 72.0f,
                                             toolbar.h},
                          "字影")) {
                toggle_shadow();
                changed = true;
            }
            if (ui.button(ui.id("oversample"), {w - 104.0f, toolbar.y,
                                                76.0f, toolbar.h},
                          "超采 " +
                              std::to_string(int(state.oversample)) +
                              "×")) {
                cycle_oversample();
                changed = true;
            }
            ui.text_area(ui.id("editor"), editor, state.text,
                         "开始写作……", true);
            ui.label({28.0f, h - 42.0f, w - 56.0f, 24.0f},
                     state.status + "  ·  " + count_text(state.text) +
                         (is_dirty ? "  ·  未保存" : ""),
                     theme.style(libliui::ui::type::caption, theme.text_dim));
            ui.pop_id();
            ui.end();
            if (atspi) {
                atspi->update(ui.accessibility());
            }
            if (ui.copy) {
                if (display.clipboard) {
                    (void)display.clipboard->set_text(
                        *ui.copy, display.input ? display.input->serial() : 0);
                }
                ui.copy.reset();
            }
            if (ui.want_paste) {
                ui.want_paste = false;
                if (display.clipboard) {
                    display.clipboard->get_text([&](std::string value) {
                        pending_paste = std::move(value);
                        schedule_render();
                    });
                }
            }
            if (display.input) {
                (void)display.input->set_text_input(ui.text_input);
                display.input->set_cursor(ui.cursor);
            }
            input.consumed();
            const std::array<float, 4> clear{0.0f, 0.0f, 0.0f, 1.0f};
            renderer.draw(*target, painter.prims(), clear, [&] {
                window->prepare_present();
            });
            const std::string window_title =
                "Notepad · " + state.path + (is_dirty ? " *" : "");
            if (window_title != last_title) {
                window->set_title(window_title);
                last_title = window_title;
            }
            if (changed || ui.needs_redraw() || ui.animating()) {
                schedule_render();
            }
            const double wake = ui.wake_at();
            if (std::isfinite(wake)) {
                const double delay = std::max(0.001, wake - now_seconds());
                loop.after(
                    std::chrono::milliseconds(
                        static_cast<std::int64_t>(delay * 1000.0)),
                    [&] { schedule_render(); });
            }
        };

        schedule_render = [&] {
            dirty = true;
            if (!window || target == nullptr || render_scheduled ||
                window->frame_pending()) {
                return;
            }
            render_scheduled = true;
            loop.defer([&] {
                render_scheduled = false;
                if (!dirty || !window || target == nullptr ||
                    window->frame_pending()) {
                    return;
                }
                render_frame();
            });
        };

        if (atspi) {
            loop.watch(atspi->activation_fd(), EPOLLIN, [&](std::uint32_t) {
                for (const std::uint64_t id : atspi->take_activation_requests()) {
                    ui.request_activate(static_cast<Id>(id));
                }
                schedule_render();
            });
            loop.watch(atspi->value_fd(), EPOLLIN, [&](std::uint32_t) {
                for (const auto &request : atspi->take_value_requests()) {
                    ui.request_value(static_cast<Id>(request.id), request.value);
                }
                schedule_render();
            });
            loop.watch(atspi->text_selection_fd(), EPOLLIN,
                       [&](std::uint32_t) {
                           for (const auto &request :
                                atspi->take_text_selection_requests()) {
                               ui.request_text_selection(
                                   static_cast<Id>(request.id),
                                   request.caret, request.anchor);
                           }
                           schedule_render();
                       });
            loop.watch(atspi->text_scroll_fd(), EPOLLIN,
                       [&](std::uint32_t) {
                           for (const auto &request :
                                atspi->take_text_scroll_requests()) {
                               ui.request_text_scroll(
                                   static_cast<Id>(request.id), request.start,
                                   request.end, request.to_point,
                                   static_cast<libliui::ui::TextScrollType>(
                                       request.type),
                                   static_cast<float>(request.x),
                                   static_cast<float>(request.y));
                           }
                           schedule_render();
                       });
        }

        if (quit_after_ms > 0) {
            loop.after(std::chrono::milliseconds(quit_after_ms),
                       [&] { loop.quit(); });
        }
        schedule_render();
        loop.run();
        if (target != nullptr) {
            renderer.destroy_target(target);
            target = nullptr;
        }
        window.reset();
        return 0;
    } catch (const std::exception &exception) {
        std::fprintf(stderr, "notepad failed: %s\n", exception.what());
        return 1;
    }
}
