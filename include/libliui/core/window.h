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

typedef void (LIBLIUI_CALL *libliui_core_window_text_input_language_fn)(
    libliui_core_window *window,
    const char *language,
    uint32_t language_length,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_paste_fn)(
    libliui_core_window *window,
    const libliui_core_paste_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_touch_fn)(
    libliui_core_window *window,
    const libliui_core_touch_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_tablet_fn)(
    libliui_core_window *window,
    const libliui_core_tablet_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_tablet_pad_fn)(
    libliui_core_window *window,
    const libliui_core_tablet_pad_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_drag_fn)(
    libliui_core_window *window,
    const libliui_core_drag_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_drag_source_fn)(
    libliui_core_window *window,
    const libliui_core_drag_source_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_window_pointer_constraint_fn)(
    libliui_core_window *window,
    const libliui_core_pointer_constraint_event *event,
    void *userdata);

/*
 * Color-management image-description modes. DEFAULT removes the explicit
 * description; SCRGB_LINEAR selects Windows-scRGB (extended linear sRGB);
 * BT2100_PQ selects Windows-BT.2100 (BT.2020 primaries + ST.2084 PQ);
 * DISPLAY_P3 selects Display P3 primaries with gamma 2.2. The three built-in
 * non-default modes also select an RGBA16F window buffer and encode rendered
 * content for that description through a linear BT.2020 working space and a
 * final composition pass; HDR modes use 203 cd/m² as sRGB white. CUSTOM and
 * ICC API calls currently set the image description only; content must already
 * match that description.
 */
typedef enum libliui_core_color_mode {
    LIBLIUI_CORE_COLOR_MODE_DEFAULT = 0,
    LIBLIUI_CORE_COLOR_MODE_SCRGB_LINEAR = 1,
    LIBLIUI_CORE_COLOR_MODE_BT2100_PQ = 2,
    LIBLIUI_CORE_COLOR_MODE_DISPLAY_P3 = 3,
    LIBLIUI_CORE_COLOR_MODE_CUSTOM = 4,
    LIBLIUI_CORE_COLOR_MODE_ICC = 5
} libliui_core_color_mode;

typedef enum libliui_core_color_description_flag {
    LIBLIUI_CORE_COLOR_DESCRIPTION_FLAG_LUMINANCES = 1u << 0
} libliui_core_color_description_flag;

/*
 * Custom parametric image description using named primaries and a named
 * transfer function. When FLAG_LUMINANCES is set, the primary color volume
 * luminance values are sent via set_luminances; otherwise compositor defaults
 * apply.
 */
typedef struct libliui_core_color_description {
    uint32_t struct_size; /* sizeof(libliui_core_color_description) */
    uint32_t primaries;   /* libliui_core_color_primaries */
    uint32_t transfer;    /* libliui_core_color_transfer_function */
    uint32_t flags;       /* libliui_core_color_description_flag bits */
    uint32_t min_luminance_x10000;
    uint32_t max_luminance;
    uint32_t reference_luminance;
} libliui_core_color_description;

typedef enum libliui_core_color_event_type {
    LIBLIUI_CORE_COLOR_EVENT_APPLIED = 0,
    LIBLIUI_CORE_COLOR_EVENT_FAILED = 1
} libliui_core_color_event_type;

typedef struct libliui_core_color_event {
    uint32_t struct_size; /* sizeof(libliui_core_color_event) */
    uint32_t mode;        /* libliui_core_color_mode */
    uint32_t type;        /* libliui_core_color_event_type */
    uint32_t cause;       /* image description failed cause (0 otherwise) */
} libliui_core_color_event;

typedef void (LIBLIUI_CALL *libliui_core_window_color_fn)(
    libliui_core_window *window,
    const libliui_core_color_event *event,
    void *userdata);

/*
 * Window state flags returned by libliui_core_window_get_state and the state
 * callback. Bits not understood by the caller must be ignored.
 */
typedef enum libliui_core_window_state_flag {
    LIBLIUI_CORE_WINDOW_STATE_MAXIMIZED = 1u << 0,
    LIBLIUI_CORE_WINDOW_STATE_FULLSCREEN = 1u << 1,
    LIBLIUI_CORE_WINDOW_STATE_ACTIVATED = 1u << 2,
    LIBLIUI_CORE_WINDOW_STATE_TILED = 1u << 3,
    LIBLIUI_CORE_WINDOW_STATE_CLIENT_SIDE_DECORATIONS = 1u << 4
} libliui_core_window_state_flag;

/*
 * Compositor window state. width and height are logical content-area pixels;
 * scale is the current buffer scale. The state callback receives the current
 * values on configure, scale and effective decoration-mode changes; a state is
 * valid only for the call.
 */
typedef struct libliui_core_window_state {
    uint32_t struct_size; /* caller fills sizeof(...) */
    uint32_t flags;       /* libliui_core_window_state_flag bits */
    float scale;
    uint32_t width;
    uint32_t height;
} libliui_core_window_state;

typedef void (LIBLIUI_CALL *libliui_core_window_state_fn)(
    libliui_core_window *window,
    const libliui_core_window_state *state,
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
    /* Appended in window lifecycle support; older callers may omit these. */
    libliui_core_window_state_fn state;
    void *state_userdata;
    /* Appended for touch input; older callers may omit these. */
    libliui_core_window_touch_fn touch;
    void *touch_userdata;
    /* Appended for graphics-tablet tool input; older callers may omit these. */
    libliui_core_window_tablet_fn tablet;
    void *tablet_userdata;
    /* Appended for graphics-tablet pad input; older callers may omit these. */
    libliui_core_window_tablet_pad_fn tablet_pad;
    void *tablet_pad_userdata;
    /* Appended for drag-and-drop targets; older callers may omit these. */
    libliui_core_window_drag_fn drag;
    void *drag_userdata;
    /* Appended for outbound drag lifecycle; older callers may omit these. */
    libliui_core_window_drag_source_fn drag_source;
    void *drag_source_userdata;
    /* Appended for pointer constraint state; older callers may omit these. */
    libliui_core_window_pointer_constraint_fn pointer_constraint;
    void *pointer_constraint_userdata;
    /* Appended for HDR/color-management state; older callers may omit these. */
    libliui_core_window_color_fn color;
    void *color_userdata;
    /* Appended for text-input-v3 version 2 language events. */
    libliui_core_window_text_input_language_fn text_input_language;
    void *text_input_language_userdata;
} libliui_core_window_callbacks;

/*
 * Creates a native window on a Wayland application. The call must run on the
 * application's event-loop thread, outside window frame/close/input callbacks. The application
 * owns the window handle until it is explicitly destroyed or the application
 * is destroyed. Window creation is not available on the headless backend.
 */
typedef enum libliui_core_window_popup_adjustment {
    LIBLIUI_CORE_WINDOW_POPUP_ADJUST_NONE = 0,
    LIBLIUI_CORE_WINDOW_POPUP_ADJUST_SLIDE_X = 1u << 0,
    LIBLIUI_CORE_WINDOW_POPUP_ADJUST_SLIDE_Y = 1u << 1,
    LIBLIUI_CORE_WINDOW_POPUP_ADJUST_FLIP_X = 1u << 2,
    LIBLIUI_CORE_WINDOW_POPUP_ADJUST_FLIP_Y = 1u << 3,
    LIBLIUI_CORE_WINDOW_POPUP_ADJUST_RESIZE_X = 1u << 4,
    LIBLIUI_CORE_WINDOW_POPUP_ADJUST_RESIZE_Y = 1u << 5
} libliui_core_window_popup_adjustment;

typedef struct libliui_core_window_popup_desc {
    uint32_t struct_size; /* sizeof(libliui_core_window_popup_desc) */
    int32_t anchor_x;
    int32_t anchor_y;
    int32_t anchor_width;
    int32_t anchor_height;
    int32_t offset_x;
    int32_t offset_y;
    uint32_t adjustment; /* libliui_core_window_popup_adjustment bits */
} libliui_core_window_popup_desc;

LIBLIUI_API void libliui_core_window_popup_desc_init(
    libliui_core_window_popup_desc *desc);

LIBLIUI_API libliui_result
libliui_core_window_create(libliui_core_application *application,
                           const libliui_core_window_desc *desc,
                           const libliui_core_window_callbacks *callbacks,
                           libliui_core_window **out);

LIBLIUI_API libliui_result
libliui_core_window_create_popup(
    libliui_core_window *parent,
    const libliui_core_window_popup_desc *popup,
    const libliui_core_window_desc *desc,
    const libliui_core_window_callbacks *callbacks,
    libliui_core_window **out);

/* Last compositor-configured popup position in the parent's surface
 * coordinates. Returns INVALID_STATE for a toplevel. */
LIBLIUI_API libliui_result
libliui_core_window_popup_position(libliui_core_window *window,
                                   int32_t *out_x, int32_t *out_y);

/*
 * wlr-layer-shell window role. A layer window is a libliui_core_window created
 * from wlr-layer-shell instead of xdg-toplevel/xdg-popup; frame, input, focus,
 * text-input and lifecycle callbacks are shared with ordinary windows.
 */
typedef enum libliui_core_layer_role {
    LIBLIUI_CORE_LAYER_ROLE_BACKGROUND = 0,
    LIBLIUI_CORE_LAYER_ROLE_BOTTOM = 1,
    LIBLIUI_CORE_LAYER_ROLE_TOP = 2,
    LIBLIUI_CORE_LAYER_ROLE_OVERLAY = 3
} libliui_core_layer_role;

typedef enum libliui_core_layer_anchor {
    LIBLIUI_CORE_LAYER_ANCHOR_TOP = 1,
    LIBLIUI_CORE_LAYER_ANCHOR_BOTTOM = 2,
    LIBLIUI_CORE_LAYER_ANCHOR_LEFT = 4,
    LIBLIUI_CORE_LAYER_ANCHOR_RIGHT = 8
} libliui_core_layer_anchor;

typedef enum libliui_core_layer_keyboard_interactivity {
    LIBLIUI_CORE_LAYER_KEYBOARD_NONE = 0,
    LIBLIUI_CORE_LAYER_KEYBOARD_EXCLUSIVE = 1,
    LIBLIUI_CORE_LAYER_KEYBOARD_ON_DEMAND = 2
} libliui_core_layer_keyboard_interactivity;

/*
 * Layer window placement. All sizes and margins are logical pixels.
 * margins follow the compositor edge order (top/right/bottom/left) and negative
 * values are passed to the compositor. anchors = 0 leaves placement to the
 * compositor. exclusive_zone = -1 neither reserves nor avoids space.
 * name_space is the layer-shell scope/namespace (default "libliui" when NULL).
 * output_name is a wl_output name (for example "DP-1"); NULL or length 0 lets
 * the compositor pick the output. Strings must not contain embedded NUL bytes
 * and must not exceed 256 bytes. A non-empty output_name that does not match a
 * currently known output is rejected with LIBLIUI_RESULT_INVALID_ARGUMENT.
 */
typedef struct libliui_core_layer_window_desc {
    uint32_t struct_size; /* caller fills sizeof(libliui_core_layer_window_desc) */
    uint32_t layer;       /* libliui_core_layer_role */
    uint32_t anchors;     /* bitmask of libliui_core_layer_anchor */
    int32_t margin_top;
    int32_t margin_right;
    int32_t margin_bottom;
    int32_t margin_left;
    int32_t exclusive_zone;
    uint32_t keyboard_interactivity; /* libliui_core_layer_keyboard_interactivity */
    const char *name_space;
    uint32_t name_space_length;
    const char *output_name;
    uint32_t output_name_length;
} libliui_core_layer_window_desc;

LIBLIUI_API void libliui_core_layer_window_desc_init(
    libliui_core_layer_window_desc *desc);

/*
 * Creates a wlr-layer-shell window on the application's Wayland display.
 * Threading, ownership and lifetime rules match libliui_core_window_create.
 * desc supplies initial content width/height (both must be > 0) and optional
 * callbacks; desc->title is ignored because layer surfaces have no title.
 *
 * Returns LIBLIUI_RESULT_UNSUPPORTED when wlr-layer-shell is unavailable or
 * LIBLIUI_CORE_LAYER_KEYBOARD_ON_DEMAND is requested on a compositor binding
 * below version 4. Layer windows have no xdg decorations, shadow margins or
 * title; title/app_id/min_size/shadow/minimize/maximize/move/resize/show_menu/
 * fullscreen/activation and decoration setters return UNSUPPORTED.
 * libliui_core_window_set_size and libliui_core_window_request_frame work and
 * apply through layer configure. libliui_core_window_popup_position returns
 * LIBLIUI_RESULT_INVALID_STATE for a layer window.
 */
LIBLIUI_API libliui_result
libliui_core_window_create_layer(
    libliui_core_application *application,
    const libliui_core_layer_window_desc *layer_desc,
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

/*
 * Synthesizes pointer/key/touch input and focus changes through the same
 * Window callbacks as real compositor input. Coordinates are window-content
 * logical pixels; callers must run on the application thread. struct_size
 * must cover the full event. These are host-level hooks; Agency hosts expose
 * them through input.inject. inject_focus does not move the compositor's
 * keyboard focus; it only dispatches the focus callback.
 */
LIBLIUI_API libliui_result
libliui_core_window_inject_pointer(libliui_core_window *window,
                                   const libliui_core_pointer_event *event);
LIBLIUI_API libliui_result
libliui_core_window_inject_key(libliui_core_window *window,
                               const libliui_core_key_event *event);
LIBLIUI_API libliui_result
libliui_core_window_inject_focus(libliui_core_window *window, bool focused);
LIBLIUI_API libliui_result
libliui_core_window_inject_text_input(
    libliui_core_window *window,
    const libliui_core_text_input_event *event);
LIBLIUI_API libliui_result
libliui_core_window_inject_text_input_language(
    libliui_core_window *window, const char *language,
    uint32_t language_length);
LIBLIUI_API libliui_result
libliui_core_window_inject_touch(
    libliui_core_window *window,
    const libliui_core_touch_event *event);
typedef void (LIBLIUI_CALL *libliui_core_window_capture_fn)(
    void *userdata, const uint8_t *bgra, uint32_t width, uint32_t height);

/*
 * Requests a one-shot readback of the next rendered window frame. The callback
 * runs on the window owner thread after the frame is presented and receives
 * tightly packed premultiplied BGRA8 pixels for the whole window buffer. For
 * non-default built-in color modes the output encoding is converted back to
 * SDR sRGB using the same 203 cd/m² HDR reference white. The pointer is valid
 * only during the callback; the callback must not destroy the
 * window. If a capture is already pending or the window is not ready, returns
 * LIBLIUI_RESULT_INVALID_STATE.
 */
LIBLIUI_API libliui_result
libliui_core_window_capture_next(libliui_core_window *window,
                                 libliui_core_window_capture_fn callback,
                                 void *userdata);

/*
 * Asynchronous variant of capture_next: returns immediately after scheduling
 * the next frame. The same one-shot premultiplied BGRA8 callback is delivered
 * on the window owner thread when the readback is available (at a later
 * frame; no callback if the window is destroyed first). A capture already
 * pending/scheduled returns INVALID_STATE.
 */
LIBLIUI_API libliui_result
libliui_core_window_capture_next_async(
    libliui_core_window *window,
    libliui_core_window_capture_fn callback, void *userdata);

/* Replaces the window title. The title bytes need not be NUL-terminated. */
LIBLIUI_API libliui_result
libliui_core_window_set_title(libliui_core_window *window,
                               const char *utf8,
                               uint32_t utf8_length);

/*
 * Replaces the xdg_toplevel application id. Reverse-DNS desktop-entry ids are
 * recommended. xdg-shell allows updating it after the window is mapped.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_app_id(libliui_core_window *window,
                               const char *utf8,
                               uint32_t utf8_length);

/*
 * Sets the toplevel icon from an XDG icon-theme name (empty clears the
 * toplevel icon so the compositor falls back to its default). Returns
 * LIBLIUI_RESULT_UNSUPPORTED when the compositor lacks
 * xdg_toplevel_icon_manager_v1.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_icon_name(libliui_core_window *window,
                                  const char *utf8,
                                  uint32_t utf8_length);

/*
 * Sets a square, premultiplied ARGB8888 pixel icon. argb_pixels holds
 * width*height 32-bit words (0xAARRGGBB, native byte order); pixel_count must
 * equal width*height. The icon is copied into a wl_shm buffer and kept alive
 * until replaced or the window is destroyed. Returns INVALID_ARGUMENT for
 * invalid dimensions/counts and UNSUPPORTED when the compositor lacks
 * xdg_toplevel_icon_manager_v1 or wl_shm.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_icon_pixels(libliui_core_window *window,
                                    uint32_t width,
                                    uint32_t height,
                                    const uint32_t *argb_pixels,
                                    uint32_t pixel_count);

/*
 * Requests activation through xdg_activation_v1. When token/token_length are
 * empty, the library asks the compositor for a token using the latest input
 * serial; otherwise the supplied token is passed to the activate request.
 * Returns LIBLIUI_RESULT_UNSUPPORTED when the compositor lacks xdg_activation.
 * Must run on the event-loop thread.
 */
LIBLIUI_API libliui_result
libliui_core_window_request_activation(libliui_core_window *window,
                                       const char *token,
                                       uint32_t token_length);

/*
 * Queries the current compositor state. out->struct_size must be set to
 * sizeof(libliui_core_window_state); fields beyond the caller's struct_size
 * are not written. Must run on the application's event-loop thread.
 */
LIBLIUI_API libliui_result
libliui_core_window_get_state(libliui_core_window *window,
                              libliui_core_window_state *out);

/*
 * Sets the minimum content size in logical pixels. Zero on an axis removes
 * the minimum on that axis. The default is no minimum.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_min_size(libliui_core_window *window,
                                 uint32_t width,
                                 uint32_t height);

/*
 * Requests a new content size for a floating window. The compositor may
 * adjust it; width and height must be greater than zero.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_size(libliui_core_window *window,
                             uint32_t width,
                             uint32_t height);

/* Window actions. Must run on the application's event-loop thread. */
LIBLIUI_API libliui_result libliui_core_window_minimize(libliui_core_window *window);
LIBLIUI_API libliui_result libliui_core_window_toggle_maximize(libliui_core_window *window);

/*
 * Starts an interactive move (xdg_toplevel.move) with the latest input
 * serial. Call it from a pointer press handler so the compositor has a
 * valid serial. Must run on the application's event-loop thread.
 */
LIBLIUI_API libliui_result libliui_core_window_move(libliui_core_window *window);

/* Resize-edge bit mask accepted by libliui_core_window_resize. */
typedef enum libliui_core_window_resize_edge {
    LIBLIUI_CORE_WINDOW_RESIZE_EDGE_NONE = 0,
    LIBLIUI_CORE_WINDOW_RESIZE_EDGE_TOP = 1u << 0,
    LIBLIUI_CORE_WINDOW_RESIZE_EDGE_BOTTOM = 1u << 1,
    LIBLIUI_CORE_WINDOW_RESIZE_EDGE_LEFT = 1u << 2,
    LIBLIUI_CORE_WINDOW_RESIZE_EDGE_RIGHT = 1u << 3
} libliui_core_window_resize_edge;

/*
 * Starts an interactive resize (xdg_toplevel.resize) with the latest input
 * serial. edges is a non-zero mask of LIBLIUI_CORE_WINDOW_RESIZE_EDGE_*
 * values (edge bits may be combined for a corner). Call it from a pointer
 * press handler so the compositor has a valid serial; the compositor then
 * drives continuous configure events until the drag ends. Must run on the
 * application's event-loop thread.
 */
LIBLIUI_API libliui_result
libliui_core_window_resize(libliui_core_window *window, uint32_t edges);

/*
 * Shows the compositor window menu at window content coordinates (x, y),
 * in logical pixels. Must run on the application's event-loop thread.
 */
LIBLIUI_API libliui_result
libliui_core_window_show_menu(libliui_core_window *window, int32_t x, int32_t y);
LIBLIUI_API libliui_result
libliui_core_window_set_fullscreen(libliui_core_window *window, bool fullscreen);

typedef enum libliui_core_decoration_mode {
    LIBLIUI_CORE_DECORATION_CLIENT_SIDE = 0,
    LIBLIUI_CORE_DECORATION_SERVER_SIDE = 1
} libliui_core_decoration_mode;

/*
 * Requests a decoration mode through xdg-decoration. The effective mode is
 * reported by the state callback/flag; the compositor may override the
 * preference. Returns UNSUPPORTED when xdg-decoration is unavailable.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_decoration_mode(libliui_core_window *window,
                                        libliui_core_decoration_mode mode);

/*
 * Configures the client-side shadow margin and resize band (logical pixels;
 * margin <= 256 and resize_border <= margin). The margin applies only while
 * client-side decorations are active and disappears when maximized, tiled or
 * fullscreen. Margins affect the surface geometry on the next frame.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_shadow(libliui_core_window *window,
                               uint32_t margin,
                               uint32_t resize_border);

/*
 * Transparent frame clear. When enabled the frame is cleared to
 * premultiplied transparent black instead of opaque black, so undrawn
 * pixels (client-side shadow margins, rounded corners) blend with the
 * desktop; the swapchain already uses premultiplied alpha when the
 * compositor supports it. The window is opaque by default. Must run on the
 * application's event-loop thread.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_transparent(libliui_core_window *window,
                                    bool transparent);

/*
 * Requests compositor background blur behind the window content through
 * ext-background-effect-v1. The blur region is the window content (excluding
 * client-side shadow margins) and follows resize/maximize/restore geometry.
 * Blur is only requested while the window is transparent (set_transparent)
 * and the compositor advertises the blur capability; otherwise the call is a
 * no-op that returns OK and the window keeps plain transparency. The effect
 * is applied on the next present/commit. Must run on the application's
 * event-loop thread.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_background_blur(libliui_core_window *window,
                                        bool enabled);

/*
 * Sets the corner radius (logical pixels) used when building the background
 * blur region. With a positive radius the region is the union of rectangles
 * that approximates the rounded content corners, so blur does not extend into
 * the transparent corner areas; 0 restores the single full content rectangle.
 * The radius is clamped to half the content size when the region is built.
 * The radius is only used while blur is active; must run on the application's
 * event-loop thread and is applied on the next present/commit.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_background_blur_radius(libliui_core_window *window,
                                               float radius);

/*
 * Reports whether background blur is currently effective for the window:
 * blur was requested, the window is transparent and the bound compositor
 * advertises the blur capability. Returns false for null/invalid windows.
 */
LIBLIUI_API bool
libliui_core_window_background_blur_active(libliui_core_window *window);

/*
 * Sets the text-input/IME caret and surrounding-text state for a window.
 * Coordinates are relative to the window content area. Passing NULL disables
 * text input. The library copies the surrounding text before returning and
 * keeps the state per window, so another window's state is never sent to this
 * window's surface. A stale or oversized surrounding text is clamped to a
 * UTF-8 aligned window (cursor/anchor remapped) rather than leaving the
 * previous state active. With text-input-v3 version 2 the cursor rectangle is
 * applied on the next committed surface frame: call request_frame() after a
 * change made outside a frame callback.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_text_input(libliui_core_window *window,
                                   const libliui_core_text_input_state *state);

/*
 * Requests the compositor to show or hide the on-screen input panel for this
 * window's active text input. The request may be ignored by the compositor.
 * Returns UNSUPPORTED when text-input-v3 version 2 or newer is unavailable and
 * INVALID_STATE when the window is not the current text-input focus.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_input_panel_visible(libliui_core_window *window,
                                            bool visible);

/* Sets the pointer cursor while the pointer is over this window. */
LIBLIUI_API libliui_result
libliui_core_window_set_cursor(libliui_core_window *window,
                               libliui_core_cursor cursor);

/*
 * Requests a persistent pointer constraint on the window surface. NONE clears
 * the request. The compositor may activate lock/confine later; state changes
 * arrive through the pointer_constraint callback. Returns UNSUPPORTED when
 * zwp_pointer_constraints_v1 is not advertised.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_pointer_constraint(
    libliui_core_window *window,
    libliui_core_pointer_constraint constraint);

/*
 * Requests an image description for the window contents. Image description
 * creation is asynchronous; the color callback receives APPLIED after the
 * description is ready and set on the surface, or FAILED. DEFAULT unsets the
 * description, restores the sRGB window path and reports APPLIED. Built-in
 * non-default modes also select the corresponding GPU output encoding and
 * RGBA16F surface format. Returns UNSUPPORTED when the compositor lacks the
 * required color-management features; if the required Vulkan WSI format is
 * unavailable the renderer logs an error and falls back to the sRGB path.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_color_mode(libliui_core_window *window,
                                   libliui_core_color_mode mode);

/*
 * Starts an asynchronous custom parametric image description. The color
 * callback reports ColorEvent.mode == LIBLIUI_CORE_COLOR_MODE_CUSTOM on
 * applied/failed. Returns UNSUPPORTED when the compositor lacks parametric
 * support or the requested named primaries/transfer/luminances.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_color_description(
    libliui_core_window *window,
    const libliui_core_color_description *description);

/*
 * Starts an asynchronous ICC image description. The color callback reports
 * ColorEvent.mode == LIBLIUI_CORE_COLOR_MODE_ICC on applied/failed. The
 * compositor must advertise the icc_v2_v4 feature and validate the profile;
 * otherwise UNSUPPORTED is returned or FAILED is delivered.
 */
LIBLIUI_API libliui_result
libliui_core_window_set_color_icc(libliui_core_window *window,
                                  const void *icc_data,
                                  uint32_t icc_length);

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

/*
 * Replaces the primary selection text (middle-click selection). Requires an
 * existing input serial and zwp_primary_selection_device_manager_v1.
 */
LIBLIUI_API libliui_result
libliui_core_window_copy_text_primary(libliui_core_window *window,
                                      const char *utf8,
                                      uint32_t utf8_length);

/*
 * Requests the primary selection text asynchronously. The result is delivered
 * through the window's paste callback with source PASTE_PRIMARY.
 */
LIBLIUI_API libliui_result
libliui_core_window_request_paste_text_primary(libliui_core_window *window);

/*
 * Starts an outbound drag offering one MIME type from this window. The drag
 * requires an active pointer button press (the implicit-grab serial); it
 * returns INVALID_STATE when no pointer button is held or a drag is already
 * active, and UNSUPPORTED when no data device is available. The drag_source
 * callback reports drop/finish/cancel.
 */
LIBLIUI_API libliui_result
libliui_core_window_start_drag(libliui_core_window *window,
                               const char *mime,
                               uint32_t mime_length,
                               const char *data,
                               uint32_t data_length);

#ifdef __cplusplus
}
#endif
