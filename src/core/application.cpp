#include "internal.hpp"

#include <sys/epoll.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <thread>
#include <utility>

#include <libliui/core/log.hpp>
#include "core/system_appearance.hpp"
#include "libliui/core/application.h"

static_assert(sizeof(libliui_core_application_desc) == 8,
              "the initial application desc ABI is two 32-bit fields");

struct libliui_core_event_source {
    libliui_core_application *app = nullptr;
    std::uint64_t id = 0;
    bool timer = false;
    bool active = true;
    bool in_callback = false;
    int fd = -1;
    libliui_core_fd_event_fn fd_fn = nullptr;
    libliui_core_timer_fn timer_fn = nullptr;
    void *userdata = nullptr;
    std::uint64_t interval_ns = 0;
    libliui::Clock::time_point next_due{};
    libliui::Loop::TimerId timer_id = 0;
    bool appearance = false;
    libliui_core_color_scheme_fn color_scheme_fn = nullptr;
    std::uint32_t last_color_scheme = 0;
    std::unique_ptr<libliui::system::AppearanceWatcher> appearance_watcher;
};

namespace {

std::uint32_t epoll_events_for(std::uint32_t events) {
    std::uint32_t result = 0;
    if ((events & LIBLIUI_CORE_EVENT_READ) != 0) {
        result |= EPOLLIN;
    }
    if ((events & LIBLIUI_CORE_EVENT_WRITE) != 0) {
        result |= EPOLLOUT;
    }
    return result;
}

std::uint32_t public_events_for(std::uint32_t events) {
    std::uint32_t result = 0;
    if ((events & (EPOLLIN | EPOLLRDNORM | EPOLLPRI)) != 0) {
        result |= LIBLIUI_CORE_EVENT_READ;
    }
    if ((events & (EPOLLOUT | EPOLLWRNORM)) != 0) {
        result |= LIBLIUI_CORE_EVENT_WRITE;
    }
    if ((events & EPOLLERR) != 0) {
        result |= LIBLIUI_CORE_EVENT_ERROR;
    }
    if ((events & EPOLLHUP) != 0) {
        result |= LIBLIUI_CORE_EVENT_HANGUP;
    }
    return result;
}

void fire_timer_source(libliui_core_event_source *source);

void deliver_color_scheme(libliui_core_event_source *source,
                          std::uint32_t color_scheme);

void erase_source(libliui_core_application *app, std::uint64_t id) {
    app->event_sources.erase(id);
}

void invoke_fd_source(libliui_core_event_source *source, std::uint32_t epoll_events) {
    if (source == nullptr || !source->active || source->fd_fn == nullptr) {
        return;
    }
    const std::uint32_t events = public_events_for(epoll_events);
    if (events == 0) {
        return;
    }
    const libliui_core_fd_event_fn fn = source->fd_fn;
    void *const userdata = source->userdata;
    source->in_callback = true;
    try {
        fn(userdata, events);
    } catch (...) {
        // A C callback must not take down the event loop with an exception.
    }
    source->in_callback = false;
    if (!source->active) {
        libliui_core_application *const app = source->app;
        const std::uint64_t id = source->id;
        erase_source(app, id);
    }
}

void fire_timer_source(libliui_core_event_source *source) {
    if (source == nullptr || !source->active || source->timer_fn == nullptr) {
        return;
    }
    source->timer_id = 0;
    const libliui_core_timer_fn fn = source->timer_fn;
    void *const userdata = source->userdata;
    source->in_callback = true;
    try {
        fn(userdata);
    } catch (...) {
        // A C callback must not take down the event loop with an exception.
    }
    source->in_callback = false;
    if (!source->active) {
        libliui_core_application *const app = source->app;
        const std::uint64_t id = source->id;
        erase_source(app, id);
        return;
    }
    if (source->interval_ns == 0) {
        // One-shot: the handle stays valid but inactive until canceled.
        return;
    }
    libliui::Loop::TimerId next = 0;
    try {
        const auto period =
            std::chrono::nanoseconds{static_cast<std::int64_t>(source->interval_ns)};
        // R11 AG-08：相位锚定 next_due += period 消除按 now+delay 重排导致的累积漂移；
        // 若执行耗时落后超过一个周期则跳到下一未来周期防追赶风暴。
        source->next_due += period;
        const auto now = libliui::Clock::now();
        if (source->next_due <= now) {
            const auto behind = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                    now - source->next_due).count();
            const auto intervals = behind / static_cast<std::int64_t>(source->interval_ns) + 1;
            source->next_due += period * intervals;
        }
        next = source->app->loop->at(
            source->next_due, [source] { fire_timer_source(source); });
    } catch (...) {
        next = 0;
    }
    if (next == 0) {
        libliui::log::error("libliui: could not re-arm periodic event timer");
        source->active = false;
        return;
    }
    source->timer_id = next;
}

void deliver_color_scheme(libliui_core_event_source *source,
                          std::uint32_t color_scheme) {
    if (source == nullptr || !source->active ||
        source->color_scheme_fn == nullptr) {
        return;
    }
    const libliui_core_color_scheme_fn fn = source->color_scheme_fn;
    void *const userdata = source->userdata;
    source->in_callback = true;
    try {
        fn(userdata, color_scheme);
    } catch (...) {
        // A C callback must not take down the event loop with an exception.
    }
    source->in_callback = false;
    if (!source->active) {
        // The AppearanceWatcher is on the stack of this sd-bus callback. Its
        // callback cannot be destroyed while it is running, so release the
        // source from a loop-deferred task after the watcher returns.
        libliui_core_application *const app = source->app;
        if (app != nullptr && app->loop != nullptr) {
            const std::uint64_t id = source->id;
            app->loop->defer([app, id] { app->event_sources.erase(id); });
        }
    }
}

} // namespace

libliui_core_application::~libliui_core_application() {
    if (loop != nullptr) {
        for (auto &entry : event_sources) {
            libliui_core_event_source *source = entry.second.get();
            if (source == nullptr) {
                continue;
            }
            if (source->timer) {
                if (source->timer_id != 0) {
                    loop->cancel(source->timer_id);
                    source->timer_id = 0;
                }
            } else if (source->fd >= 0) {
                loop->unwatch(source->fd);
            }
            // Appearance watchers are released by event_sources.clear() below;
            // they must not be destroyed from this loop scan.
            source->active = false;
            source->app = nullptr;
        }
    }
    event_sources.clear();
}

bool WaylandState::recover_gpu() {
    try {
        renderer.recover_device();
        atlas.reset_after_device_loss();
        path_masks.reset_after_device_loss();
        return true;
    } catch (const std::exception &error) {
        libliui::log::error("Vulkan GPU recovery failed: {}", error.what());
        return false;
    } catch (...) {
        libliui::log::error("Vulkan GPU recovery failed");
        return false;
    }
}

bool WaylandState::reconfigure_fonts(
    const libliui::text::FontSpec &font_spec) {
    try {
        fonts.reconfigure(font_spec);
        shaper.clear_cache();
        atlas.reset_after_device_loss();
        return true;
    } catch (const std::exception &error) {
        libliui::log::error("live font reconfigure failed: {}",
                            error.what());
        return false;
    } catch (...) {
        libliui::log::error("live font reconfigure failed");
        return false;
    }
}

extern "C" libliui_result
libliui_core_application_create(const libliui_core_application_desc *desc,
                                libliui_core_application **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    if (desc == nullptr || desc->struct_size < sizeof(*desc)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->backend != LIBLIUI_CORE_BACKEND_HEADLESS &&
        desc->backend != LIBLIUI_CORE_BACKEND_WAYLAND) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    try {
        auto app = std::make_unique<libliui_core_application>();
        app->owner = std::this_thread::get_id();
        app->loop = std::make_unique<libliui::Loop>();
        if (desc->backend == LIBLIUI_CORE_BACKEND_WAYLAND) {
            app->wayland = std::make_unique<WaylandState>(*app->loop);
            app->wayland->display.on_background_effect_changed = [raw = app.get()] {
                refresh_background_blur_windows(raw);
            };
        }
        *out = app.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_application_create failed: {}", error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_application_set_fonts(libliui_core_application *app,
                                   const libliui_core_font_desc *fonts) {
    if (app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id() ||
        app->finished.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    libliui::text::FontSpec spec;
    if (!font_spec_from_desc(fonts, spec)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->started.load(std::memory_order_acquire) ||
        !app->windows.empty()) {
        // Live switch: keep the display/GPU surfaces alive and rebuild the
        // font faces/caches on the next window frame. The caller must request
        // a frame; xun measurement contexts are updated separately.
        app->pending_fonts = std::move(spec);
        return LIBLIUI_RESULT_OK;
    }
    try {
        // Display's destructor clears the loop's single Wayland poll hook, so
        // the old state must be destroyed before the replacement registers
        // its own hook.
        app->wayland.reset();
        auto replacement =
            std::make_unique<WaylandState>(*app->loop, spec);
        replacement->display.on_background_effect_changed = [app] {
            refresh_background_blur_windows(app);
        };
        app->wayland = std::move(replacement);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::error("libliui_core_application_set_fonts failed: {}",
                            error.what());
        return LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_core_application_destroy(libliui_core_application *app) {
    delete app;
}

extern "C" libliui_result libliui_core_application_run(libliui_core_application *app) {
    if (app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    bool expected = false;
    if (!app->started.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel, std::memory_order_acquire)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    libliui_result result = LIBLIUI_RESULT_OK;
    try {
        app->loop->run();
        if (app->faulted.load(std::memory_order_acquire)) {
            result = LIBLIUI_RESULT_PLATFORM;
        }
    } catch (const std::bad_alloc &) {
        result = LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        libliui::log::ContextScope loop_ctx({}, {}, "core-event-loop");
        libliui::log::error_mod("core", "libliui_core_application_run failed: {}", error.what());
        result = LIBLIUI_RESULT_PLATFORM;
    } catch (...) {
        result = LIBLIUI_RESULT_INTERNAL;
    }
    app->finished.store(true, std::memory_order_release);
    return result;
}

extern "C" libliui_result libliui_core_application_stop(libliui_core_application *app) {
    if (app == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->loop == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    app->stop_requested.store(true, std::memory_order_release);
    app->loop->quit();
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_application_post(libliui_core_application *app,
                              libliui_core_task_fn task,
                              void *userdata) {
    if (app == nullptr || task == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->finished.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->loop == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        app->loop->post([task, userdata] {
            try {
                task(userdata);
            } catch (...) {
                // A C callback must not take down the event loop with an exception.
            }
        });
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_application_watch_fd(libliui_core_application *app, int fd,
                                  uint32_t events, libliui_core_fd_event_fn fn,
                                  void *userdata,
                                  libliui_core_event_source **out) {
    if (out != nullptr) {
        *out = nullptr;
    }
    constexpr uint32_t allowed = LIBLIUI_CORE_EVENT_READ | LIBLIUI_CORE_EVENT_WRITE;
    if (app == nullptr || out == nullptr || fn == nullptr || fd < 0 ||
        events == 0 || (events & ~allowed) != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id() ||
        app->finished.load(std::memory_order_acquire) || app->loop == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->loop->has_watch(fd)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        auto source = std::make_unique<libliui_core_event_source>();
        const std::uint64_t source_id = app->next_event_source_id++;
        source->app = app;
        source->id = source_id;
        source->fd = fd;
        source->fd_fn = fn;
        source->userdata = userdata;
        libliui_core_event_source *const raw = source.get();
        app->event_sources.emplace(source_id, std::move(source));
        if (!app->loop->add_watch(fd, epoll_events_for(events),
                                  [raw](std::uint32_t ready) {
                                      invoke_fd_source(raw, ready);
                                  })) {
            app->event_sources.erase(source_id);
            return LIBLIUI_RESULT_PLATFORM;
        }
        *out = raw;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_application_add_timer(libliui_core_application *app,
                                   uint64_t delay_ns, uint64_t interval_ns,
                                   libliui_core_timer_fn fn, void *userdata,
                                   libliui_core_event_source **out) {
    if (out != nullptr) {
        *out = nullptr;
    }
    const std::uint64_t max_ns =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    if (app == nullptr || out == nullptr || fn == nullptr ||
        delay_ns > max_ns || interval_ns > max_ns) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id() ||
        app->finished.load(std::memory_order_acquire) || app->loop == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }

    try {
        auto source = std::make_unique<libliui_core_event_source>();
        const std::uint64_t source_id = app->next_event_source_id++;
        source->app = app;
        source->id = source_id;
        source->timer = true;
        source->timer_fn = fn;
        source->userdata = userdata;
        source->interval_ns = interval_ns;
        source->next_due = libliui::Clock::now() +
            std::chrono::nanoseconds{static_cast<std::int64_t>(delay_ns)};
        libliui_core_event_source *const raw = source.get();
        app->event_sources.emplace(source_id, std::move(source));
        libliui::Loop::TimerId timer_id = 0;
        try {
            timer_id = app->loop->at(raw->next_due,
                                     [raw] { fire_timer_source(raw); });
        } catch (...) {
            timer_id = 0;
        }
        if (timer_id == 0) {
            app->event_sources.erase(source_id);
            return LIBLIUI_RESULT_PLATFORM;
        }
        raw->timer_id = timer_id;
        *out = raw;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_color_scheme_read(uint32_t *color_scheme) {
    if (color_scheme == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const auto appearance = libliui::system::read_appearance();
        if (!appearance) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        *color_scheme = appearance->color_scheme;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_application_watch_color_scheme(libliui_core_application *app,
                                            libliui_core_color_scheme_fn fn,
                                            void *userdata,
                                            libliui_core_event_source **out) {
    if (out != nullptr) {
        *out = nullptr;
    }
    if (app == nullptr || out == nullptr || fn == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id() ||
        app->finished.load(std::memory_order_acquire) || app->loop == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    try {
        const auto initial = libliui::system::read_appearance();
        libliui::system::Appearance start{};
        if (initial) {
            start = *initial;
        }
        auto source = std::make_unique<libliui_core_event_source>();
        const std::uint64_t source_id = app->next_event_source_id++;
        source->app = app;
        source->id = source_id;
        source->appearance = true;
        source->color_scheme_fn = fn;
        source->userdata = userdata;
        source->last_color_scheme = start.color_scheme;
        libliui_core_event_source *const raw = source.get();
        source->appearance_watcher = libliui::system::AppearanceWatcher::create(
            *app->loop, start,
            [raw](libliui::system::Appearance next) {
                if (raw == nullptr || !raw->active) {
                    return;
                }
                if (next.color_scheme == raw->last_color_scheme) {
                    return;
                }
                raw->last_color_scheme = next.color_scheme;
                deliver_color_scheme(raw, next.color_scheme);
            });
        if (!source->appearance_watcher) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        app->event_sources.emplace(source_id, std::move(source));
        *out = raw;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_event_source_cancel(libliui_core_event_source *source) {
    if (source == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_application *const app = source->app;
    if (app == nullptr || app->loop == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    source->active = false;
    if (source->timer) {
        if (source->timer_id != 0) {
            app->loop->cancel(source->timer_id);
            source->timer_id = 0;
        }
    } else if (source->fd >= 0) {
        app->loop->unwatch(source->fd);
    } else if (source->appearance && source->in_callback) {
        // Wait until deliver_color_scheme() returns to destroy the watcher.
        return LIBLIUI_RESULT_OK;
    }
    if (!source->in_callback) {
        const std::uint64_t id = source->id;
        app->event_sources.erase(id);
    }
    return LIBLIUI_RESULT_OK;
}
