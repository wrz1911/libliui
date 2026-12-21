#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/font.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_core_backend {
    LIBLIUI_CORE_BACKEND_HEADLESS = 1,
    LIBLIUI_CORE_BACKEND_WAYLAND = 2
} libliui_core_backend;

/* Callback invoked once on the event-loop thread. It must not throw or block. */
typedef void (LIBLIUI_CALL *libliui_core_task_fn)(void *userdata);

typedef struct libliui_core_application libliui_core_application;

typedef struct libliui_core_application_desc {
    /* Set to sizeof(libliui_core_application_desc); larger future structs are accepted. */
    uint32_t struct_size;
    uint32_t backend;
} libliui_core_application_desc;

/*
 * Creates an application and its event loop. `out` is set to NULL on failure.
 * LIBLIUI_CORE_BACKEND_HEADLESS is usable for tests and non-visual tasks.
 * LIBLIUI_CORE_BACKEND_WAYLAND requires a running Wayland compositor and the
 * Linux implementation; environment failures are reported as
 * LIBLIUI_RESULT_PLATFORM instead of terminating the process.
 */
LIBLIUI_API libliui_result
libliui_core_application_create(const libliui_core_application_desc *desc,
                                libliui_core_application **out);

/*
 * Replaces the application's font-family selection. Passing NULL restores the
 * built-in defaults. Before the event loop starts the change is immediate; if
 * the application is already running (with or without windows) the font state
 * is rebuilt on the next window frame, so callers must request a frame and
 * invalidate any text layout caches they own. On a headless application this
 * returns LIBLIUI_RESULT_UNSUPPORTED.
 */
LIBLIUI_API libliui_result
libliui_core_application_set_fonts(libliui_core_application *app,
                                   const libliui_core_font_desc *fonts);

/* The application must not be running. Passing NULL is a no-op. */
LIBLIUI_API void libliui_core_application_destroy(libliui_core_application *app);

/*
 * Runs the event loop until stop() is requested. Must be called once, from the
 * thread that created the application. Callbacks run on this thread.
 *
 * A lost Vulkan logical device is rebuilt internally when possible; a frame
 * that hit it is retried after rebuilding targets and internal caches.
 * Public GPU resource handles created before recovery (texture, image,
 * material, layer) are stale afterwards and must be recreated. If recovery
 * itself fails, run() ends with LIBLIUI_RESULT_PLATFORM.
 */
LIBLIUI_API libliui_result libliui_core_application_run(libliui_core_application *app);

/* Thread-safe. Idempotent; wakes the event loop if it is running. */
LIBLIUI_API libliui_result libliui_core_application_stop(libliui_core_application *app);

/*
 * Thread-safe. If the loop is not running yet, the task is queued for the next
 * run. Returns INVALID_STATE after run() has returned.
 */
LIBLIUI_API libliui_result
libliui_core_application_post(libliui_core_application *app,
                              libliui_core_task_fn task,
                              void *userdata);

#ifdef __cplusplus
}
#endif
