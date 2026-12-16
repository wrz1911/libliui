#include "internal.hpp"

#include <array>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "core/log.hpp"
#include "libliui/core/window.h"
#include "ui/painter.hpp"

namespace {

libliui_core_window *find_window(libliui_core_application *app, std::uint64_t id) noexcept {
    if (app == nullptr) {
        return nullptr;
    }
    const auto it = app->windows.find(id);
    return it == app->windows.end() ? nullptr : it->second.get();
}

void schedule_window_render(libliui_core_application *app, std::uint64_t id) noexcept;
void render_window(libliui_core_application *app, libliui_core_window *window) noexcept;

libliui::wl::Window::Callbacks window_callbacks(libliui_core_application *app, std::uint64_t id) {
    return libliui::wl::Window::Callbacks{
        .configure =
            [app, id](std::optional<bool>) {
                if (libliui_core_window *window = find_window(app, id)) {
                    window->dirty = true;
                    if (window->ready) {
                        schedule_window_render(app, id);
                    }
                }
            },
        .close =
            [app, id] {
                libliui_core_window *window = find_window(app, id);
                if (window == nullptr) {
                    return;
                }
                if (window->callbacks.close != nullptr) {
                    try {
                        window->callbacks.close(window->callbacks.close_userdata);
                    } catch (...) {
                        // C callbacks must not propagate exceptions across the ABI.
                    }
                } else {
                    (void)libliui_core_application_stop(app);
                }
            },
        .frame =
            [app, id] {
                if (libliui_core_window *window = find_window(app, id)) {
                    if (window->dirty && window->ready) {
                        schedule_window_render(app, id);
                    }
                }
            },
        .pointer = [](const libliui::wl::PointerEvent &) {},
        .key = [](const libliui::wl::KeyEvent &) {},
        .focus = [](bool) {},
        .text_input = [](const libliui::wl::TextInputEvent &) {},
    };
}

void schedule_window_render(libliui_core_application *app, std::uint64_t id) noexcept {
    if (app == nullptr || app->loop == nullptr) {
        return;
    }
    libliui_core_window *window = find_window(app, id);
    if (window == nullptr) {
        return;
    }
    window->dirty = true;
    if (!window->ready || window->native == nullptr || window->render_scheduled) {
        return;
    }
    if (window->native->frame_pending()) {
        return;
    }

    window->render_scheduled = true;
    try {
        app->loop->defer([app, id] {
            libliui_core_window *scheduled = find_window(app, id);
            if (scheduled == nullptr) {
                return;
            }
            scheduled->render_scheduled = false;
            if (!scheduled->dirty || !scheduled->ready || scheduled->native == nullptr) {
                return;
            }
            if (scheduled->native->frame_pending()) {
                return;
            }
            render_window(app, scheduled);
        });
    } catch (...) {
        window->render_scheduled = false;
        app->faulted.store(true, std::memory_order_release);
    }
}

void render_window(libliui_core_application *app, libliui_core_window *window) noexcept {
    if (app == nullptr || app->wayland == nullptr || window == nullptr ||
        window->native == nullptr || window->target == nullptr) {
        return;
    }

    WaylandState &state = *app->wayland;
    window->dirty = false;

    try {
        const std::uint32_t bw = window->native->buffer_width();
        const std::uint32_t bh = window->native->buffer_height();
        if (bw == 0 || bh == 0) {
            window->dirty = true;
            return;
        }

        state.renderer.resize(*window->target, bw, bh);
        state.atlas.begin_frame();
        state.shaper.begin_frame(libliui::text::Shaper::Surface::window);

        libliui::ui::Painter painter{state.atlas, state.shaper, state.fonts};
        painter.begin(static_cast<float>(window->native->scale()),
                      static_cast<float>(window->native->margin()),
                      static_cast<float>(window->native->margin()));

        libliui_core_canvas canvas{
            .painter = &painter,
            .width = static_cast<float>(window->native->width()),
            .height = static_cast<float>(window->native->height()),
            .scale = static_cast<float>(window->native->scale()),
            .active = true,
        };

        if (window->callbacks.frame != nullptr) {
            try {
                window->callbacks.frame(window, &canvas, window->callbacks.frame_userdata);
            } catch (const std::exception &error) {
                canvas.active = false;
                app->faulted.store(true, std::memory_order_release);
                app->loop->quit();
                libliui::log::error("window frame callback failed: {}", error.what());
                return;
            } catch (...) {
                canvas.active = false;
                app->faulted.store(true, std::memory_order_release);
                app->loop->quit();
                return;
            }
        }
        canvas.active = false;

        const std::array<float, 4> clear{0.0f, 0.0f, 0.0f, 1.0f};
        state.renderer.draw(*window->target, painter.prims(), clear, [window] {
            window->native->prepare_present();
        });

        if (window->dirty) {
            schedule_window_render(app, window->id);
        }
    } catch (const std::bad_alloc &) {
        app->faulted.store(true, std::memory_order_release);
        app->loop->quit();
    } catch (const std::exception &error) {
        libliui::log::error("window render failed: {}", error.what());
        app->faulted.store(true, std::memory_order_release);
        app->loop->quit();
    } catch (...) {
        app->faulted.store(true, std::memory_order_release);
        app->loop->quit();
    }
}

} // namespace

libliui_core_window::~libliui_core_window() {
    if (target != nullptr && app != nullptr && app->wayland != nullptr) {
        app->wayland->renderer.destroy_target(target);
        target = nullptr;
    }
}

extern "C" libliui_result
libliui_core_window_create(libliui_core_application *application,
                           const libliui_core_window_desc *desc,
                           const libliui_core_window_callbacks *callbacks,
                           libliui_core_window **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    if (application == nullptr || desc == nullptr || desc->struct_size < sizeof(*desc)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (application->wayland == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (application->owner != std::this_thread::get_id() ||
        application->finished.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (desc->width == 0 || desc->height == 0 ||
        desc->width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        desc->height > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->title == nullptr && desc->title_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (callbacks != nullptr && callbacks->struct_size < sizeof(*callbacks)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    try {
        auto window = std::make_unique<libliui_core_window>();
        window->app = application;
        window->id = application->next_window_id++;
        if (callbacks != nullptr) {
            window->callbacks = *callbacks;
        }

        libliui_core_window *raw = window.get();
        const std::uint64_t id = window->id;
        application->windows.emplace(id, std::move(window));

        try {
            raw->native = std::make_unique<libliui::wl::Window>(
                application->wayland->display,
                window_callbacks(application, id),
                static_cast<int>(desc->width),
                static_cast<int>(desc->height));

            if (desc->title != nullptr && desc->title_length != 0) {
                raw->native->set_title(std::string(desc->title, desc->title_length));
            }

            raw->target = application->wayland->renderer.create_target(
                application->wayland->display.display, raw->native->surface());
            raw->ready = true;
            schedule_window_render(application, id);
        } catch (...) {
            application->windows.erase(id);
            throw;
        }

        *out = raw;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_create failed: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_core_window_destroy(libliui_core_window *window) {
    if (window == nullptr) {
        return;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr) {
        return;
    }
    const auto it = app->windows.find(window->id);
    if (it != app->windows.end() && it->second.get() == window) {
        app->windows.erase(it);
    }
}

extern "C" libliui_result libliui_core_window_request_frame(libliui_core_window *window) {
    if (window == nullptr || window->app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window || !window->ready) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    schedule_window_render(app, window->id);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_window_set_title(libliui_core_window *window,
                               const char *utf8,
                               std::uint32_t utf8_length) {
    if (window == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *app = window->app;
    if (app == nullptr || app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (find_window(app, window->id) != window) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        window->native->set_title(utf8 == nullptr ? std::string{} : std::string(utf8, utf8_length));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_window_set_title: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
