#pragma once

#include <stdint.h>

#include "libliui/core/application.h"
#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/input.h"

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

/*
 * Input callbacks run on the application's event-loop thread. Event structs
 * and their strings are valid only during the callback. Input event
 * coordinates are relative to the window content area.
 */
typedef void (LIBLIUI_CALL *libliui_core_window_pointer_fn)(
    libliui_core_window *window,
    const libliui_core_pointer_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_key_fn)(
    libliui_core_window *window,
    const libliui_core_key_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_focus_fn)(
    libliui_core_window *window,
    bool focused,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_text_input_fn)(
    libliui_core_window *window,
    const libliui_core_text_input_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_paste_fn)(
    libliui_core_window *window,
    const libliui_core_paste_event *event,
    void *userdata);

typedef struct libliui_core_window_desc {
    uint32_t struct_size; /* sizeof(libliui_core_window_desc) */
    uint32_t width;       /* logical pixels, > 0 */
    uint32_t height;      /* logical pixels, > 0 */
    const char *title;    /* UTF-8, optional */
    uint32_t title_length;
} libliui_core_window_desc;

typedef struct libliui_core_window_callbacks {
    /*
     * Set to sizeof(libliui_core_window_callbacks). Smaller sizes from callers
     * compiled against an older header are accepted; appended fields they do
     * not cover are treated as absent.
     */
    uint32_t struct_size;
    libliui_core_window_frame_fn frame;
    void *frame_userdata;
    /*
     * If close is NULL, a compositor close request stops the application.
     * If close is non-NULL, it is called and the window remains valid.
     */
    libliui_core_window_close_fn close;
    void *close_userdata;
    /* Appended in 0.1.0 input/IME support; older callers may omit these. */
    libliui_core_window_pointer_fn pointer;
    void *pointer_userdata;
    libliui_core_window_key_fn key;
    void *key_userdata;
    libliui_core_window_focus_fn focus;
    void *focus_userdata;
    libliui_core_window_text_input_fn text_input;
    void *text_input_userdata;
    libliui_core_window_paste_fn paste;
    void *paste_userdata;
} libliui_core_window_callbacks;

/*
 * Creates a native window on a Wayland application. The call must run on the
 * application's event-loop thread, outside window frame/close/input callbacks. The application
 * owns the window handle until it is explicitly destroyed or the application
 * is destroyed. Window creation is not available on the headless backend.
 */
LIBLIUI_API libliui_result
libliui_core_window_create(libliui_core_application *application,
                           const libliui_core_window_desc *desc,
                           const libliui_core_window_callbacks *callbacks,
                           libliui_core_window **out);

/*
 * Destroys a window. Must run on the event-loop thread and not inside any of
 * the window's own frame, close, or input callbacks. Passing NULL is a no-op.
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

/*
 * Sets the text-input/IME caret and surrounding-text state for a window.
 * Coordinates are relative to the window content area. Passing NULL disables
 * text input. The library copies the surrounding text before returning.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_text_input(libliui_core_window *window,
                                   const libliui_core_text_input_state *state);

/* Sets the pointer cursor while the pointer is over this window. */
LIBLIUI_API libliui_result
libliui_core_window_set_cursor(libliui_core_window *window,
                               libliui_core_cursor cursor);

/*
 * Replaces the regular clipboard text. Requires an existing input serial and
 * a Wayland data device. Must run on the application's event-loop thread.
 */
LIBLIUI_API libliui_result
libliui_core_window_copy_text(libliui_core_window *window,
                              const char *utf8,
                              uint32_t utf8_length);

/*
 * Requests the regular clipboard text asynchronously. The result is delivered
 * through the window's paste callback on the event-loop thread; if the window
 * is destroyed first, no callback is delivered. Requires a paste callback.
 */
LIBLIUI_API libliui_result
libliui_core_window_request_paste_text(libliui_core_window *window);

#ifdef __cplusplus
}
#endif
