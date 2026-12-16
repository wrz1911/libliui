#pragma once

#include <stdint.h>

#include "libliui/core/application.h"
#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_window libliui_core_window;

/*
 * Called on the application's event-loop thread. The canvas is valid only
 * until the callback returns. A C++ exception must not cross this boundary.
 */
typedef void (LIBLIUI_CALL *libliui_core_window_frame_fn)(
    libliui_core_window *window,
    libliui_core_canvas *canvas,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_close_fn)(void *userdata);

typedef struct libliui_core_window_desc {
    uint32_t struct_size; /* sizeof(libliui_core_window_desc) */
    uint32_t width;       /* logical pixels, > 0 */
    uint32_t height;      /* logical pixels, > 0 */
    const char *title;    /* UTF-8, optional */
    uint32_t title_length;
} libliui_core_window_desc;

typedef struct libliui_core_window_callbacks {
    uint32_t struct_size; /* sizeof(libliui_core_window_callbacks) */
    libliui_core_window_frame_fn frame;
    void *frame_userdata;
    /*
     * If close is NULL, a compositor close request stops the application.
     * If close is non-NULL, it is called and the window remains valid.
     */
    libliui_core_window_close_fn close;
    void *close_userdata;
} libliui_core_window_callbacks;

/*
 * Creates a native window on a Wayland application. The call must run on the
 * application's event-loop thread, outside any frame callback. The application
 * owns the window handle until it is explicitly destroyed or the application
 * is destroyed. Window creation is not available on the headless backend.
 */
LIBLIUI_API libliui_result
libliui_core_window_create(libliui_core_application *application,
                           const libliui_core_window_desc *desc,
                           const libliui_core_window_callbacks *callbacks,
                           libliui_core_window **out);

/*
 * Destroys a window. Must run on the event-loop thread and not inside the
 * window's own frame or close callback. Passing NULL is a no-op.
 */
LIBLIUI_API void libliui_core_window_destroy(libliui_core_window *window);

/*
 * Marks the window dirty and schedules a frame. Safe to call from callbacks on
 * the event-loop thread; other threads are not supported yet.
 */
LIBLIUI_API libliui_result libliui_core_window_request_frame(libliui_core_window *window);

/* Replaces the window title. The title bytes need not be NUL-terminated. */
LIBLIUI_API libliui_result
libliui_core_window_set_title(libliui_core_window *window,
                               const char *utf8,
                               uint32_t utf8_length);

#ifdef __cplusplus
}
#endif
