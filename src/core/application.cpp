#include "libliui/core/application.h"

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <systemd/sd-event.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <deque>
#include <mutex>
#include <new>
#include <thread>

namespace {

struct Task {
    libliui_core_task_fn fn = nullptr;
    void *userdata = nullptr;
};

static_assert(sizeof(libliui_core_application_desc) == 8,
              "the initial application desc ABI is two 32-bit fields");

} // namespace

struct libliui_core_application {
    sd_event *event = nullptr;
    sd_event_source *wake_source = nullptr;
    int wake_fd = -1;
    std::thread::id owner;
    std::mutex tasks_mutex;
    std::deque<Task> tasks;
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> started{false};
    std::atomic<bool> finished{false};
};

namespace {

libliui_result platform_error(int rc) noexcept {
    switch (-rc) {
    case ENOMEM:
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    case EINVAL:
        return LIBLIUI_RESULT_INTERNAL;
    default:
        return LIBLIUI_RESULT_PLATFORM;
    }
}

void destroy_application(libliui_core_application *app) noexcept {
    if (app == nullptr) {
        return;
    }
    if (app->wake_source != nullptr) {
        sd_event_source_unref(app->wake_source);
    }
    if (app->event != nullptr) {
        sd_event_unref(app->event);
    }
    if (app->wake_fd >= 0) {
        ::close(app->wake_fd);
    }
    delete app;
}

bool wake(libliui_core_application *app) noexcept {
    const std::uint64_t one = 1;
    for (;;) {
        const ssize_t written = ::write(app->wake_fd, &one, sizeof(one));
        if (written == static_cast<ssize_t>(sizeof(one))) {
            return true;
        }
        if (written < 0 && errno == EINTR) {
            continue;
        }
        // An already-readable eventfd is equivalent to a successful wake.
        if (written < 0 && errno == EAGAIN) {
            return true;
        }
        return false;
    }
}

void drain_wakeup(int fd) noexcept {
    for (;;) {
        std::uint64_t value = 0;
        const ssize_t read_count = ::read(fd, &value, sizeof(value));
        if (read_count == static_cast<ssize_t>(sizeof(value))) {
            continue;
        }
        if (read_count < 0 && errno == EINTR) {
            continue;
        }
        return;
    }
}

int on_wakeup(sd_event_source *, int fd, uint32_t, void *userdata) {
    auto *app = static_cast<libliui_core_application *>(userdata);
    drain_wakeup(fd);

    for (;;) {
        std::deque<Task> batch;
        {
            std::lock_guard lock(app->tasks_mutex);
            if (app->tasks.empty()) {
                break;
            }
            batch.swap(app->tasks);
        }

        for (const Task &task : batch) {
            if (task.fn == nullptr) {
                continue;
            }
            try {
                task.fn(task.userdata);
            } catch (...) {
                // C callbacks must not throw across the ABI. Do not let one
                // broken callback take down the event loop.
            }
        }

        if (app->stop_requested.load(std::memory_order_acquire)) {
            break;
        }
    }
    return 0;
}

} // namespace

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
    if (desc->backend == LIBLIUI_CORE_BACKEND_WAYLAND) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (desc->backend != LIBLIUI_CORE_BACKEND_HEADLESS) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    libliui_core_application *app = nullptr;
    try {
        app = new libliui_core_application();
        app->owner = std::this_thread::get_id();
        app->wake_fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (app->wake_fd < 0) {
            destroy_application(app);
            return LIBLIUI_RESULT_PLATFORM;
        }

        const int event_rc = sd_event_new(&app->event);
        if (event_rc < 0) {
            const libliui_result result = platform_error(event_rc);
            destroy_application(app);
            return result;
        }

        const int source_rc = sd_event_add_io(
            app->event, &app->wake_source, app->wake_fd, EPOLLIN, on_wakeup, app);
        if (source_rc < 0) {
            const libliui_result result = platform_error(source_rc);
            destroy_application(app);
            return result;
        }

        *out = app;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        destroy_application(app);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        destroy_application(app);
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_core_application_destroy(libliui_core_application *app) {
    destroy_application(app);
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
        while (!app->stop_requested.load(std::memory_order_acquire)) {
            const int rc = sd_event_run(app->event, UINT64_MAX);
            if (rc < 0) {
                result = platform_error(rc);
                break;
            }
        }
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
    app->stop_requested.store(true, std::memory_order_release);
    if (!wake(app)) {
        return LIBLIUI_RESULT_PLATFORM;
    }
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

    try {
        {
            std::lock_guard lock(app->tasks_mutex);
            if (app->finished.load(std::memory_order_acquire)) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            app->tasks.push_back(Task{task, userdata});
        }
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }

    if (!wake(app)) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    return LIBLIUI_RESULT_OK;
}
