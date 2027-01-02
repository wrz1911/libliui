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

/*
 * Event-source flags. READ/WRITE are the readiness requested in watch_fd();
 * ERROR/HANGUP may additionally be reported in a watched-fd callback. Unknown
 * bits are rejected.
 */
typedef enum libliui_core_event_flags {
    LIBLIUI_CORE_EVENT_READ = 1u << 0,
    LIBLIUI_CORE_EVENT_WRITE = 1u << 1,
    LIBLIUI_CORE_EVENT_ERROR = 1u << 2,
    LIBLIUI_CORE_EVENT_HANGUP = 1u << 3
} libliui_core_event_flags;

typedef struct libliui_core_event_source libliui_core_event_source;

/* Called on the event-loop thread while a watched fd is ready. Must not throw
 * or block. `events` is a bitmask of libliui_core_event_flags. */
typedef void (LIBLIUI_CALL *libliui_core_fd_event_fn)(void *userdata, uint32_t events);

/* Called on the event-loop thread when a timer fires. Must not throw or block. */
typedef void (LIBLIUI_CALL *libliui_core_timer_fn)(void *userdata);

/*
 * Desktop color-scheme preference from the XDG desktop portal
 * (org.freedesktop.appearance color-scheme). Values match the portal:
 * 0 = no preference, 1 = prefer dark, 2 = prefer light.
 */
typedef enum libliui_core_color_scheme {
    LIBLIUI_CORE_COLOR_SCHEME_NO_PREFERENCE = 0,
    LIBLIUI_CORE_COLOR_SCHEME_DARK = 1,
    LIBLIUI_CORE_COLOR_SCHEME_LIGHT = 2
} libliui_core_color_scheme;

/* Called on the event-loop thread when the color-scheme preference changes.
 * `color_scheme` is a libliui_core_color_scheme value; must not throw or block. */
typedef void (LIBLIUI_CALL *libliui_core_color_scheme_fn)(void *userdata,
                                                          uint32_t color_scheme);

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

/*
 * Watches `fd` for readiness. `events` must be READ and/or WRITE; callbacks may
 * additionally report ERROR/HANGUP. Callbacks run on the application's
 * event-loop thread. The application may be created but not yet running. Only
 * one watcher per application per fd is allowed; a duplicate fd returns
 * INVALID_STATE. The caller keeps ownership of `fd` and must keep it valid
 * until the source is canceled. Must be called on the event-loop thread. On
 * failure `*out` is NULL; on success the caller owns the source until cancel
 * or application destroy.
 */
LIBLIUI_API libliui_result
libliui_core_application_watch_fd(libliui_core_application *app, int fd,
                                  uint32_t events, libliui_core_fd_event_fn fn,
                                  void *userdata,
                                  libliui_core_event_source **out);

/*
 * Adds a timer on the application's event loop. `delay_ns` is the first delay;
 * `interval_ns > 0` makes it periodic (the next interval starts after the
 * callback returns), `interval_ns == 0` fires once. Delays above INT64_MAX are
 * rejected. A one-shot timer stays a valid handle after firing (with no more
 * callbacks) until canceled. Must be called on the event-loop thread. On failure
 * `*out` is NULL; on success the caller owns the source until cancel or
 * application destroy.
 */
LIBLIUI_API libliui_result
libliui_core_application_add_timer(libliui_core_application *app,
                                   uint64_t delay_ns, uint64_t interval_ns,
                                   libliui_core_timer_fn fn, void *userdata,
                                   libliui_core_event_source **out);

/*
 * Reads the desktop color-scheme preference
 * (org.freedesktop.portal.Settings org.freedesktop.appearance color-scheme)
 * into `color_scheme`, normalized to libliui_core_color_scheme. Returns
 * LIBLIUI_RESULT_PLATFORM when the user bus or portal Settings is unavailable,
 * LIBLIUI_RESULT_INVALID_ARGUMENT when `color_scheme` is NULL. The call opens
 * its own user-bus connection and blocks up to the portal method timeout
 * (currently 1 second), so it does not require an Application and may be used
 * before run(). The library does not map the value to a theme.
 */
LIBLIUI_API libliui_result
libliui_core_color_scheme_read(uint32_t *color_scheme);

/*
 * Watches the color-scheme preference on the application's event loop. The
 * callback runs on the loop thread and fires only when the color-scheme value
 * actually changes (reduced-motion or contrast changes do not fire it). Must
 * be called on the event-loop thread before or during run(). On failure `*out`
 * is NULL. Returns LIBLIUI_RESULT_PLATFORM when the user bus or portal watcher
 * cannot be created, LIBLIUI_RESULT_INVALID_STATE when called off the
 * event-loop thread or after run() returned. On success the caller owns the
 * returned event source until libliui_core_event_source_cancel() or
 * application destroy.
 */
LIBLIUI_API libliui_result
libliui_core_application_watch_color_scheme(libliui_core_application *app,
                                            libliui_core_color_scheme_fn fn,
                                            void *userdata,
                                            libliui_core_event_source **out);

/*
 * Cancels and releases an event source. Must be called from the application's
 * event-loop thread; safe inside the source's own callback. The handle is
 * invalid after cancel. Canceling after run() has returned is allowed while
 * the application still exists. A fired one-shot timer can be canceled to
 * release its handle.
 */
LIBLIUI_API libliui_result
libliui_core_event_source_cancel(libliui_core_event_source *source);

/*
 * Logical geometry of a compositor output. x/y are global logical pixels
 * (the coordinate space used by Wayland output positions); width/height are
 * logical content pixels derived from the current mode, scale and transform.
 * On compositors using fractional scale without integer wl_output.scale,
 * width/height are integer approximations; x/y remain exact.
 */
typedef struct libliui_core_output_info {
    uint32_t struct_size; /* caller fills sizeof(libliui_core_output_info) */
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t scale; /* integer buffer scale reported by wl_output (>= 1) */
} libliui_core_output_info;

/*
 * Queries output `index` from the same output list as
 * libliui_core_application_output_count / output_name. Must run on the
 * application's event-loop thread. Returns INVALID_ARGUMENT for NULL args or
 * out-of-range index, INVALID_STATE off the owner thread or for headless
 * applications (with out_info left untouched).
 */
LIBLIUI_API libliui_result
libliui_core_application_get_output_info(
    libliui_core_application *application, uint32_t index,
    libliui_core_output_info *out_info);

#ifdef __cplusplus
}
#endif
