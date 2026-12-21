#include "internal.hpp"

#include <atomic>
#include <cstdint>
#include <exception>
#include <new>
#include <thread>
#include <utility>

#include "core/log.hpp"
#include "libliui/core/application.h"

static_assert(sizeof(libliui_core_application_desc) == 8,
              "the initial application desc ABI is two 32-bit fields");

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
        libliui::log::error("libliui_core_application_run failed: {}", error.what());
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
