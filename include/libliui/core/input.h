#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Modifier bit flags used by pointer and key events. */
typedef enum libliui_core_modifier {
    LIBLIUI_CORE_MODIFIER_SHIFT = 1u << 0,
    LIBLIUI_CORE_MODIFIER_CTRL = 1u << 1,
    LIBLIUI_CORE_MODIFIER_ALT = 1u << 2,
    LIBLIUI_CORE_MODIFIER_SUPER = 1u << 3
} libliui_core_modifier;

typedef enum libliui_core_pointer_event_type {
    LIBLIUI_CORE_POINTER_MOVE = 0,
    LIBLIUI_CORE_POINTER_ENTER,
    LIBLIUI_CORE_POINTER_LEAVE,
    LIBLIUI_CORE_POINTER_PRESS,
    LIBLIUI_CORE_POINTER_RELEASE,
    LIBLIUI_CORE_POINTER_SCROLL,
    LIBLIUI_CORE_POINTER_RELATIVE_MOVE
} libliui_core_pointer_event_type;

/* A pointer button. NONE is used for events other than press/release. */
typedef enum libliui_core_pointer_button {
    LIBLIUI_CORE_POINTER_BUTTON_NONE = 0,
    LIBLIUI_CORE_POINTER_BUTTON_LEFT,
    LIBLIUI_CORE_POINTER_BUTTON_RIGHT,
    LIBLIUI_CORE_POINTER_BUTTON_MIDDLE,
    LIBLIUI_CORE_POINTER_BUTTON_OTHER
} libliui_core_pointer_button;

typedef enum libliui_core_cursor {
    LIBLIUI_CORE_CURSOR_HIDDEN = 0,
    LIBLIUI_CORE_CURSOR_ARROW,
    LIBLIUI_CORE_CURSOR_POINTER,
    LIBLIUI_CORE_CURSOR_TEXT,
    LIBLIUI_CORE_CURSOR_GRABBING,
    LIBLIUI_CORE_CURSOR_N_RESIZE,
    LIBLIUI_CORE_CURSOR_S_RESIZE,
    LIBLIUI_CORE_CURSOR_E_RESIZE,
    LIBLIUI_CORE_CURSOR_W_RESIZE,
    LIBLIUI_CORE_CURSOR_NE_RESIZE,
    LIBLIUI_CORE_CURSOR_NW_RESIZE,
    LIBLIUI_CORE_CURSOR_SE_RESIZE,
    LIBLIUI_CORE_CURSOR_SW_RESIZE
} libliui_core_cursor;

/*
 * Pointer event. x/y are logical pixels relative to the window content area,
 * with y growing downward. For scroll events, scroll_x/scroll_y carry the
 * scroll distance; wheel is true for mouse wheel notches. The event and all
 * strings are valid only during the callback.
 */
typedef struct libliui_core_pointer_event {
    uint32_t struct_size; /* sizeof(libliui_core_pointer_event) */
    uint32_t type;        /* libliui_core_pointer_event_type */
    uint32_t button;      /* libliui_core_pointer_button */
    uint32_t mods;        /* libliui_core_modifier bits */
    float x;
    float y;
    float scroll_x;
    float scroll_y;
    uint32_t time;        /* compositor timestamp in milliseconds */
    bool wheel;
    bool stop;            /* touchpad fingers lifted */
    /*
     * Set on press events only: consecutive left-button presses ending at
     * this press (1..4), detecting clicks within 0.4s and 6 logical pixels.
     * Non-left presses and other event types report 0.
     */
    uint32_t click_count;
    bool double_click;    /* true when a press event's click_count is at least 2 */
    /*
     * Set on synthetic release events generated when pointer focus is lost
     * while buttons are pressed. Clear pressed state and cancel drags; normal
     * events report false.
     */
    bool cancelled;
    /* Relative-pointer deltas for RELATIVE_MOVE; zero for other events. */
    float relative_x;
    float relative_y;
} libliui_core_pointer_event;

typedef enum libliui_core_pointer_constraint {
    LIBLIUI_CORE_POINTER_CONSTRAINT_NONE = 0,
    LIBLIUI_CORE_POINTER_CONSTRAINT_CONFINED,
    LIBLIUI_CORE_POINTER_CONSTRAINT_LOCKED
} libliui_core_pointer_constraint;

typedef enum libliui_core_pointer_constraint_event_type {
    LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_LOCKED = 0,
    LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_UNLOCKED,
    LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_CONFINED,
    LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_UNCONFINED
} libliui_core_pointer_constraint_event_type;

typedef struct libliui_core_pointer_constraint_event {
    uint32_t struct_size; /* sizeof(libliui_core_pointer_constraint_event) */
    uint32_t type;        /* libliui_core_pointer_constraint_event_type */
} libliui_core_pointer_constraint_event;

typedef enum libliui_core_touch_event_type {
    LIBLIUI_CORE_TOUCH_DOWN = 0,
    LIBLIUI_CORE_TOUCH_MOVE,
    LIBLIUI_CORE_TOUCH_UP,
    LIBLIUI_CORE_TOUCH_CANCEL
} libliui_core_touch_event_type;

/*
 * Touch event. x/y are logical pixels relative to the window content area,
 * with y growing downward. DOWN carries the compositor serial; MOVE, UP and
 * per-point CANCEL reuse the touch point id. A wl_touch cancel is delivered as
 * one CANCEL event for every active point, so callers can finalize that id;
 * CANCEL has last known coordinates and serial 0. The event is valid only
 * during the callback.
 */
typedef struct libliui_core_touch_event {
    uint32_t struct_size; /* sizeof(libliui_core_touch_event) */
    uint32_t type;        /* libliui_core_touch_event_type */
    uint32_t id;          /* touch point id */
    float x;
    float y;
    uint32_t serial;      /* DOWN/UP serial; 0 for MOVE/CANCEL */
    uint32_t time;        /* compositor timestamp in milliseconds */
} libliui_core_touch_event;

typedef enum libliui_core_tablet_event_type {
    LIBLIUI_CORE_TABLET_PROXIMITY_IN = 0,
    LIBLIUI_CORE_TABLET_PROXIMITY_OUT,
    LIBLIUI_CORE_TABLET_DOWN,
    LIBLIUI_CORE_TABLET_UP,
    LIBLIUI_CORE_TABLET_MOTION,
    LIBLIUI_CORE_TABLET_PRESSURE,
    LIBLIUI_CORE_TABLET_DISTANCE,
    LIBLIUI_CORE_TABLET_TILT,
    LIBLIUI_CORE_TABLET_ROTATION,
    LIBLIUI_CORE_TABLET_SLIDER,
    LIBLIUI_CORE_TABLET_WHEEL,
    LIBLIUI_CORE_TABLET_BUTTON
} libliui_core_tablet_event_type;

typedef enum libliui_core_tablet_tool_type {
    LIBLIUI_CORE_TABLET_TOOL_TYPE_UNKNOWN = 0,
    LIBLIUI_CORE_TABLET_TOOL_TYPE_PEN = 0x140,
    LIBLIUI_CORE_TABLET_TOOL_TYPE_ERASER = 0x141,
    LIBLIUI_CORE_TABLET_TOOL_TYPE_BRUSH = 0x142,
    LIBLIUI_CORE_TABLET_TOOL_TYPE_PENCIL = 0x143,
    LIBLIUI_CORE_TABLET_TOOL_TYPE_AIRBRUSH = 0x144,
    LIBLIUI_CORE_TABLET_TOOL_TYPE_FINGER = 0x145,
    LIBLIUI_CORE_TABLET_TOOL_TYPE_MOUSE = 0x146,
    LIBLIUI_CORE_TABLET_TOOL_TYPE_LENS = 0x147
} libliui_core_tablet_tool_type;

/*
 * Graphics-tablet tool event (zwp_tablet_tool_v2). Events are queued until
 * the protocol's frame event and then delivered in arrival order with the
 * same compositor timestamp. x/y are logical pixels relative to the window
 * content area, with y growing downward. tool is a stable per-tool id assigned
 * by the library; tool_type uses libliui_core_tablet_tool_type values.
 * serial is set for PROXIMITY_IN, DOWN and BUTTON events. pressure and
 * distance are normalized to 0..1, tilt/rotation are degrees, slider is
 * normalized to -1..1, wheel_degrees is the wheel delta in degrees,
 * wheel_clicks is the discrete wheel delta, and button is the raw Linux input
 * event code. The event is valid only during the callback.
 */
typedef struct libliui_core_tablet_event {
    uint32_t struct_size; /* sizeof(libliui_core_tablet_event) */
    uint32_t type;        /* libliui_core_tablet_event_type */
    uint64_t tool;        /* stable tool id */
    uint32_t tool_type;   /* libliui_core_tablet_tool_type */
    uint32_t serial;
    uint32_t time;        /* frame timestamp in milliseconds */
    float x;
    float y;
    float pressure;
    float distance;
    float tilt_x;
    float tilt_y;
    float rotation;
    float slider;
    float wheel_degrees;
    int32_t wheel_clicks;
    uint32_t button;      /* raw Linux input event code */
    bool pressed;
} libliui_core_tablet_event;

typedef enum libliui_core_tablet_pad_event_type {
    LIBLIUI_CORE_TABLET_PAD_BUTTON = 0,
    LIBLIUI_CORE_TABLET_PAD_RING,
    LIBLIUI_CORE_TABLET_PAD_STRIP,
    LIBLIUI_CORE_TABLET_PAD_DIAL,
    LIBLIUI_CORE_TABLET_PAD_MODE_SWITCH
} libliui_core_tablet_pad_event_type;

/*
 * Graphics-tablet pad event (zwp_tablet_pad_v2 and its groups/rings/strips/
 * dials). pad is a stable id; group/control are zero-based indices assigned in
 * event order. BUTTON uses button as the zero-based pad button index.
 * MODE_SWITCH carries serial and the new mode; all group events carry the
 * current group mode. Ring uses value as degrees, strip uses value normalized
 * to 0..1, and dial uses value120 as the delta; source is the raw tablet-v2
 * source enum. stop is set for ring/strip stop events. The event is valid only
 * during the callback.
 */
typedef struct libliui_core_tablet_pad_event {
    uint32_t struct_size; /* sizeof(libliui_core_tablet_pad_event) */
    uint32_t type;        /* libliui_core_tablet_pad_event_type */
    uint64_t pad;         /* stable pad id */
    uint32_t group;
    uint32_t control;
    uint32_t time;
    uint32_t serial;      /* MODE_SWITCH */
    uint32_t button;      /* BUTTON: zero-based pad button index */
    bool pressed;
    uint32_t mode;
    uint32_t source;
    float value;
    int32_t value120;
    bool stop;
} libliui_core_tablet_pad_event;

typedef enum libliui_core_drag_event_type {
    LIBLIUI_CORE_DRAG_ENTER = 0,
    LIBLIUI_CORE_DRAG_MOTION,
    LIBLIUI_CORE_DRAG_LEAVE,
    LIBLIUI_CORE_DRAG_DROP
} libliui_core_drag_event_type;

/*
 * Drag-and-drop target event. x/y are logical pixels relative to the window
 * content area, with y growing downward. A window that registers drag accepts
 * text/uri-list offers, or text/plain offers when no URI list is available.
 * ENTER/MOTION carry the accepted mime type; DROP carries the selected mime
 * type and the raw payload (for example a URI list). LEAVE terminates the drag.
 * mime/text are valid only during the callback.
 */
typedef struct libliui_core_drag_event {
    uint32_t struct_size; /* sizeof(libliui_core_drag_event) */
    uint32_t type;        /* libliui_core_drag_event_type */
    float x;
    float y;
    uint32_t serial;      /* ENTER serial */
    const char *mime;
    uint32_t mime_length;
    const char *text;
    uint32_t text_length;
} libliui_core_drag_event;

typedef enum libliui_core_drag_source_event_type {
    LIBLIUI_CORE_DRAG_SOURCE_DROP_PERFORMED = 0,
    LIBLIUI_CORE_DRAG_SOURCE_FINISHED,
    LIBLIUI_CORE_DRAG_SOURCE_CANCELLED
} libliui_core_drag_source_event_type;

/*
 * Outbound drag lifecycle event. DROP_PERFORMED means the destination accepted
 * the drop; FINISHED follows when the drag session ends; CANCELLED means the
 * drag was rejected or aborted. The event is valid only during the callback.
 */
typedef struct libliui_core_drag_source_event {
    uint32_t struct_size; /* sizeof(libliui_core_drag_source_event) */
    uint32_t type;        /* libliui_core_drag_source_event_type */
} libliui_core_drag_source_event;

/*
 * Key event. keysym is an xkbcommon keysym value. text is the UTF-8 text the
 * key produces, or NULL/0 for control keys. The event and text are valid only
 * during the callback.
 */
typedef struct libliui_core_key_event {
    uint32_t struct_size; /* sizeof(libliui_core_key_event) */
    uint32_t keysym;
    uint32_t mods;        /* libliui_core_modifier bits */
    uint32_t serial;
    bool pressed;
    bool repeat;
    const char *text;
    uint32_t text_length;
} libliui_core_key_event;

/* Text-input content hint bits; values mirror zwp_text_input_v3. */
typedef enum libliui_core_text_input_content_hint {
    LIBLIUI_CORE_TEXT_INPUT_HINT_NONE = 0,
    LIBLIUI_CORE_TEXT_INPUT_HINT_COMPLETION = 1u << 0,
    LIBLIUI_CORE_TEXT_INPUT_HINT_SPELLCHECK = 1u << 1,
    LIBLIUI_CORE_TEXT_INPUT_HINT_AUTO_CAPITALIZATION = 1u << 2,
    LIBLIUI_CORE_TEXT_INPUT_HINT_LOWERCASE = 1u << 3,
    LIBLIUI_CORE_TEXT_INPUT_HINT_UPPERCASE = 1u << 4,
    LIBLIUI_CORE_TEXT_INPUT_HINT_TITLECASE = 1u << 5,
    LIBLIUI_CORE_TEXT_INPUT_HINT_HIDDEN_TEXT = 1u << 6,
    LIBLIUI_CORE_TEXT_INPUT_HINT_SENSITIVE_DATA = 1u << 7,
    LIBLIUI_CORE_TEXT_INPUT_HINT_LATIN = 1u << 8,
    LIBLIUI_CORE_TEXT_INPUT_HINT_MULTILINE = 1u << 9,
    LIBLIUI_CORE_TEXT_INPUT_HINT_ON_SCREEN_INPUT_PROVIDED = 1u << 10,
    LIBLIUI_CORE_TEXT_INPUT_HINT_NO_EMOJI = 1u << 11,
    LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN = 1u << 12
} libliui_core_text_input_content_hint;

typedef enum libliui_core_text_input_content_purpose {
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL = 0,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_ALPHA = 1,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_DIGITS = 2,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NUMBER = 3,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_PHONE = 4,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_URL = 5,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_EMAIL = 6,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NAME = 7,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_PASSWORD = 8,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_PIN = 9,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_DATE = 10,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_TIME = 11,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_DATETIME = 12,
    LIBLIUI_CORE_TEXT_INPUT_PURPOSE_TERMINAL = 13
} libliui_core_text_input_content_purpose;

typedef enum libliui_core_text_input_change_cause {
    LIBLIUI_CORE_TEXT_INPUT_CAUSE_INPUT_METHOD = 0,
    LIBLIUI_CORE_TEXT_INPUT_CAUSE_OTHER = 1
} libliui_core_text_input_change_cause;

typedef enum libliui_core_text_input_action {
    LIBLIUI_CORE_TEXT_INPUT_ACTION_NONE = 0,
    LIBLIUI_CORE_TEXT_INPUT_ACTION_SUBMIT = 1
} libliui_core_text_input_action;

typedef enum libliui_core_text_input_action_flag {
    LIBLIUI_CORE_TEXT_INPUT_ACTION_FLAG_NONE = 0,
    LIBLIUI_CORE_TEXT_INPUT_ACTION_FLAG_SUBMIT = 1u << 0
} libliui_core_text_input_action_flag;

typedef enum libliui_core_text_input_preedit_style {
    LIBLIUI_CORE_TEXT_INPUT_PREEDIT_WHOLE = 1,
    LIBLIUI_CORE_TEXT_INPUT_PREEDIT_SELECTION = 2,
    LIBLIUI_CORE_TEXT_INPUT_PREEDIT_PREDICTION = 3,
    LIBLIUI_CORE_TEXT_INPUT_PREEDIT_PREFIX = 4,
    LIBLIUI_CORE_TEXT_INPUT_PREEDIT_SUFFIX = 5,
    LIBLIUI_CORE_TEXT_INPUT_PREEDIT_SPELLING_ERROR = 6,
    LIBLIUI_CORE_TEXT_INPUT_PREEDIT_COMPOSE_ERROR = 7
} libliui_core_text_input_preedit_style;

typedef struct libliui_core_text_input_preedit_hint {
    uint32_t struct_size; /* sizeof(libliui_core_text_input_preedit_hint) */
    uint32_t start;       /* byte offset in preedit */
    uint32_t end;         /* byte offset in preedit */
    uint32_t style;       /* libliui_core_text_input_preedit_style */
} libliui_core_text_input_preedit_hint;

/*
 * One text-input-v3 "done" batch from the input method. preedit replaces the
 * previous preedit; commit bytes are inserted into the text. preedit_cursor is
 * a byte offset within preedit, or -1 to hide the cursor; preedit_cursor_end is
 * the other end of a highlighted preedit range (equal to preedit_cursor when
 * there is only a caret). The event and strings are valid only during the
 * callback. An all-empty batch may be delivered when text-input focus leaves a
 * window: it means "clear display-only preedit", not a document edit.
 * preedit_hints, action and action_serial are appended for text-input v2.
 */
typedef struct libliui_core_text_input_event {
    uint32_t struct_size; /* sizeof(libliui_core_text_input_event) */
    int32_t preedit_cursor;
    uint32_t delete_before;
    uint32_t delete_after;
    const char *preedit;
    uint32_t preedit_length;
    const char *commit;
    uint32_t commit_length;
    int32_t preedit_cursor_end; /* appended; -1 hides the cursor */
    uint32_t action;            /* appended; libliui_core_text_input_action */
    uint32_t action_serial;
    const libliui_core_text_input_preedit_hint *preedit_hints;
    uint32_t preedit_hint_count;
} libliui_core_text_input_event;

/*
 * Result of an asynchronous libliui_core_window_request_paste_text call.
 * text is the clipboard UTF-8 text, or NULL/0 when it holds no text. The event
 * and text are valid only during the callback.
 */
typedef enum libliui_core_paste_source {
    LIBLIUI_CORE_PASTE_REGULAR = 0,
    LIBLIUI_CORE_PASTE_PRIMARY
} libliui_core_paste_source;

typedef struct libliui_core_paste_event {
    uint32_t struct_size; /* sizeof(libliui_core_paste_event) */
    const char *text;
    uint32_t text_length;
    uint32_t source; /* libliui_core_paste_source; appended */
} libliui_core_paste_event;

/*
 * What the focused text field tells the input method. x/y/w/h is the caret box
 * in logical pixels relative to the window content area; cursor and anchor are
 * byte offsets into surrounding. Passing a NULL state disables text input.
 * Appended fields describe the editable field: content_hint is
 * libliui_core_text_input_content_hint bits, content_purpose is
 * libliui_core_text_input_content_purpose, change_cause is
 * libliui_core_text_input_change_cause, available_actions is
 * libliui_core_text_input_action_flag bits, and field_id identifies the
 * focused editable field (a changed nonzero/fresh id re-enables text input).
 */
typedef struct libliui_core_text_input_state {
    uint32_t struct_size; /* sizeof(libliui_core_text_input_state) */
    bool enabled;
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    const char *surrounding;
    uint32_t surrounding_length;
    int32_t cursor;
    int32_t anchor;
    uint32_t content_hint;      /* appended */
    uint32_t content_purpose;   /* appended */
    uint32_t change_cause;      /* appended */
    uint32_t available_actions; /* appended */
    uint64_t field_id;          /* appended */
} libliui_core_text_input_state;

#ifdef __cplusplus
}
#endif
