#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/desktop/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_desktop_session libliui_desktop_session;
typedef struct libliui_desktop_frame libliui_desktop_frame;

typedef enum libliui_desktop_probe_flag {
    LIBLIUI_DESKTOP_PROBE_REFRESH = 1u << 0
} libliui_desktop_probe_flag;

typedef enum libliui_desktop_capability {
    LIBLIUI_DESKTOP_CAPTURE = 1u << 0,
    LIBLIUI_DESKTOP_INPUT_POINTER = 1u << 1,
    LIBLIUI_DESKTOP_INPUT_KEYBOARD = 1u << 2,
    LIBLIUI_DESKTOP_INPUT_TOUCH = 1u << 3
} libliui_desktop_capability;

typedef enum libliui_desktop_source_type {
    LIBLIUI_DESKTOP_SOURCE_MONITOR = 1u << 0,
    LIBLIUI_DESKTOP_SOURCE_WINDOW = 1u << 1,
    LIBLIUI_DESKTOP_SOURCE_VIRTUAL = 1u << 2
} libliui_desktop_source_type;

typedef enum libliui_desktop_cursor_mode {
    LIBLIUI_DESKTOP_CURSOR_HIDDEN = 1u << 0,
    LIBLIUI_DESKTOP_CURSOR_EMBEDDED = 1u << 1,
    LIBLIUI_DESKTOP_CURSOR_METADATA = 1u << 2
} libliui_desktop_cursor_mode;

typedef enum libliui_desktop_session_state {
    LIBLIUI_DESKTOP_SESSION_CLOSED = 0,
    LIBLIUI_DESKTOP_SESSION_OPENING = 1,
    LIBLIUI_DESKTOP_SESSION_READY = 2,
    LIBLIUI_DESKTOP_SESSION_CANCELLED = 3,
    LIBLIUI_DESKTOP_SESSION_ERROR = 4
} libliui_desktop_session_state;

typedef enum libliui_desktop_frame_format {
    LIBLIUI_DESKTOP_FRAME_BGRA8 = 1u
} libliui_desktop_frame_format;

typedef enum libliui_desktop_touch_phase {
    LIBLIUI_DESKTOP_TOUCH_DOWN = 0,
    LIBLIUI_DESKTOP_TOUCH_MOVE = 1,
    LIBLIUI_DESKTOP_TOUCH_UP = 2,
    LIBLIUI_DESKTOP_TOUCH_CANCEL = 3
} libliui_desktop_touch_phase;

typedef struct libliui_desktop_frame_info {
    uint32_t struct_size; /* sizeof(libliui_desktop_frame_info) */
    uint64_t seq;
    uint32_t stream_index;
    uint32_t width;
    uint32_t height;
    uint32_t logical_width;
    uint32_t logical_height;
    uint32_t stride;
    uint32_t format;
    uint64_t timestamp_ns;
    uint64_t dropped;
} libliui_desktop_frame_info;

typedef void (LIBLIUI_CALL *libliui_desktop_state_fn)(
    void *userdata, uint32_t state, uint32_t granted_capabilities);

typedef struct libliui_desktop_open_options {
    uint32_t struct_size; /* sizeof(libliui_desktop_open_options) */
    uint32_t capabilities;
    uint32_t source_types; /* 0 means monitor */
    uint32_t cursor_mode;  /* 0 means hidden */
    uint32_t persist_mode; /* 0..2 */
    const char *parent_window;
    const char *restore_token;
    libliui_desktop_state_fn state_changed;
    void *state_userdata;
} libliui_desktop_open_options;

/*
 * Start a user-authorized desktop portal session. The call returns immediately;
 * the worker thread advances state to READY/CANCELLED/ERROR and invokes the
 * optional state callback. The portal dialog is the authorization UI.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_open(const libliui_desktop_open_options *options,
                             libliui_desktop_session **out_session);

/*
 * Stop and destroy a session. Must not be called from the state callback.
 * The portal session is closed; waits for the worker thread and releases all
 * captured/worker resources.
 */
LIBLIUI_DESKTOP_API void
libliui_desktop_session_close(libliui_desktop_session *session);

LIBLIUI_DESKTOP_API libliui_desktop_session_state
libliui_desktop_session_get_state(const libliui_desktop_session *session);

LIBLIUI_DESKTOP_API uint32_t
libliui_desktop_session_granted_capabilities(
    const libliui_desktop_session *session);

/*
 * Runtime data-plane readiness bits (capture + granted input point/keyboard/
 * touch), not just portal authorization. Capture becomes ready after the
 * first normalized frame; input bits become ready after the matching EIS
 * device is resumed.
 */
LIBLIUI_DESKTOP_API uint32_t
libliui_desktop_session_data_plane_capabilities(
    const libliui_desktop_session *session);

/*
 * Last capture/EIS setup or runtime error. Copies a NUL-terminated message
 * into buffer; returns OK even when the message is empty, INVALID_ARGUMENT
 * for invalid arguments.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_capture_error(const libliui_desktop_session *session,
                                      char *buffer, uint32_t buffer_size);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_input_error(const libliui_desktop_session *session,
                                    char *buffer, uint32_t buffer_size);

/*
 * Copies the last error message into buffer (NUL-terminated). Returns
 * LIBLIUI_RESULT_OK when copied, INVALID_ARGUMENT for an invalid buffer.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_error(const libliui_desktop_session *session,
                              char *buffer, uint32_t buffer_size);

/*
 * JSON description of the portal streams selected for this session. Contains
 * stream_index, node_id, source_type/source_type_name, optional mapping_id,
 * and has_source_type. mapping_id pairs the stream with an EIS absolute-device
 * region when the portal exposes it; the JSON is only a read-only copy and
 * does not change capture or input selection. Release with
 * libliui_desktop_string_free.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_streams_json(const libliui_desktop_session *session,
                                     char **out_json);

/*
 * Latest-frame observation. observe returns the newest available frame;
 * wait_frame waits until a frame with seq > after_seq arrives. Frames are
 * immutable snapshots owned by the caller until frame_release. Pixel data
 * is normalized BGRA8 with the stride reported in the frame info. Timeout
 * or no frame returns LIBLIUI_RESULT_INVALID_STATE.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_observe(libliui_desktop_session *session,
                                libliui_desktop_frame **out_frame);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_wait_frame(libliui_desktop_session *session,
                                   uint64_t after_seq, int32_t timeout_ms,
                                   libliui_desktop_frame **out_frame);

LIBLIUI_DESKTOP_API void
libliui_desktop_frame_release(libliui_desktop_frame *frame);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_frame_get_info(const libliui_desktop_frame *frame,
                               libliui_desktop_frame_info *out_info);

LIBLIUI_DESKTOP_API const uint8_t *
libliui_desktop_frame_pixels(const libliui_desktop_frame *frame);

typedef enum libliui_desktop_image_encoding {
    LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG = 1u,
    LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG = 2u
} libliui_desktop_image_encoding;

/*
 * Encoded preview options. encoding 0 means PNG; max_width/max_height 0
 * means no limit (the image is never upscaled); quality is for JPEG and
 * 0 means the default (85).
 */
typedef struct libliui_desktop_encode_options {
    uint32_t struct_size; /* sizeof(libliui_desktop_encode_options) */
    uint32_t encoding;
    uint32_t max_width;
    uint32_t max_height;
    uint32_t quality;
} libliui_desktop_encode_options;

typedef struct libliui_desktop_encoded_image {
    uint32_t struct_size; /* sizeof(libliui_desktop_encoded_image) */
    uint32_t width;
    uint32_t height;
    uint32_t encoding;
    uint64_t size;
    uint8_t *data;
} libliui_desktop_encoded_image;

/*
 * Encode one BGRA8 frame (or raw BGRA8 pixels) to PNG/JPEG. The encoded
 * bytes own a malloc buffer released with
 * libliui_desktop_encoded_image_free. Downscaling uses a box filter and
 * preserves aspect ratio. These functions do not touch portal state.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_frame_encode(const libliui_desktop_frame *frame,
                             const libliui_desktop_encode_options *options,
                             libliui_desktop_encoded_image *out_image);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_encode_bgra8(const uint8_t *pixels, uint32_t width,
                             uint32_t height, uint32_t stride,
                             const libliui_desktop_encode_options *options,
                             libliui_desktop_encoded_image *out_image);

LIBLIUI_DESKTOP_API void
libliui_desktop_encoded_image_free(libliui_desktop_encoded_image *image);

/*
 * OCR of a BGRA8 frame (or raw pixels). Languages is a Tesseract language
 * specification such as "eng" or "chi_sim+eng"; NULL means "eng". The
 * returned UTF-8 text is malloc allocated and released with
 * libliui_desktop_string_free. Empty text is a successful result.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_frame_ocr(const libliui_desktop_frame *frame,
                          const char *languages, char **out_text);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_ocr_bgra8(const uint8_t *pixels, uint32_t width,
                          uint32_t height, uint32_t stride,
                          const char *languages, char **out_text);

/*
 * KWin window management through the KWin scripting D-Bus bridge.
 * Geometry and coordinates are KWin logical coordinates; compare the
 * desktop geometry with the captured frame size to obtain the scale.
 * The JSON result contains schema, backend, desktop, active_window_id and
 * windows. Release it with libliui_desktop_string_free.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_windows_json(char **out_json);

/*
 * Activate a window previously returned by libliui_desktop_windows_json.
 * Returns a JSON object with ok/error fields on a completed KWin script
 * transaction; infrastructure failures use the usual result codes.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_activate_window_json(const char *window_id,
                                     char **out_json);

/*
 * P2 input through the portal EIS connection. Coordinates are logical
 * pixels relative to the selected stream; button and keycode values use
 * Linux evdev codes. Events are accepted only after the EIS device is
 * resumed and the corresponding portal device capability was granted.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_pointer_motion_absolute(
    libliui_desktop_session *session, uint32_t stream_index, double x,
    double y);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_pointer_motion_relative(
    libliui_desktop_session *session, double x, double y);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_pointer_button(libliui_desktop_session *session,
                                       uint32_t button, int pressed);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_pointer_scroll(libliui_desktop_session *session,
                                       double x, double y, int finish);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_keycode(libliui_desktop_session *session,
                                uint32_t keycode, int pressed);

typedef enum libliui_desktop_text_mode {
    LIBLIUI_DESKTOP_TEXT_MODE_KEYBOARD = 1u,
    LIBLIUI_DESKTOP_TEXT_MODE_CLIPBOARD = 2u,
    LIBLIUI_DESKTOP_TEXT_MODE_TEXT = 3u
} libliui_desktop_text_mode;

/*
 * Key names use Linux input key names/aliases such as "a", "enter",
 * "ctrl", "shift", "f12", or punctuation. keycode_from_name returns the
 * physical keycode without applying modifiers. session_key maps a name and
 * forwards a press/release; session_keycombo handles names like
 * "ctrl+shift+a" by pressing modifiers, the last key, then releasing in
 * reverse. These APIs require the portal keyboard grant and a resumed EIS
 * keyboard device for delivery.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_keycode_from_name(const char *name,
                                  uint32_t *out_keycode);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_key(libliui_desktop_session *session,
                            const char *name, int pressed);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_keycombo(libliui_desktop_session *session,
                                 const char *combo);

/*
 * Insert text without touching the clipboard. KEYBOARD types ASCII using a US
 * layout and returns UNSUPPORTED for non-ASCII; TEXT sends a UTF-8 text event
 * through an EIS text-capable device (an equivalent text commit, not full IME
 * composition) and returns UNSUPPORTED when the compositor exposes no such
 * device. mode 0 chooses KEYBOARD for ASCII and TEXT for non-ASCII. The old
 * CLIPBOARD enum value is retained for source/ABI compatibility but now
 * returns UNSUPPORTED and never writes the user's clipboard.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_text(libliui_desktop_session *session,
                             const char *utf8, uint32_t mode);

LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_session_touch(libliui_desktop_session *session,
                              uint32_t id, double x, double y,
                              uint32_t phase);

/*
 * Probe backend capabilities without opening a portal session or showing a
 * dialog. The JSON report is process-cached (short TTL); pass
 * LIBLIUI_DESKTOP_PROBE_REFRESH to force a new probe. The report separates
 * protocol/environment availability from implementation readiness, so an
 * Agent can choose a mechanism without pretending an unimplemented path
 * works. Schema version is in the report's "schema" field.
 *
 * out_json must point to a NULL pointer initially; release the returned
 * string with libliui_desktop_string_free.
 */
LIBLIUI_DESKTOP_API libliui_result
libliui_desktop_probe_capabilities_json(uint32_t flags, char **out_json);

LIBLIUI_DESKTOP_API void
libliui_desktop_string_free(char *value);

#ifdef __cplusplus
}
#endif
