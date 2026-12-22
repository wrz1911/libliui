#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "libliui/core/input.h"

namespace libliui::core {

enum class PointerEventType : std::uint32_t {
    move = LIBLIUI_CORE_POINTER_MOVE,
    enter = LIBLIUI_CORE_POINTER_ENTER,
    leave = LIBLIUI_CORE_POINTER_LEAVE,
    press = LIBLIUI_CORE_POINTER_PRESS,
    release = LIBLIUI_CORE_POINTER_RELEASE,
    scroll = LIBLIUI_CORE_POINTER_SCROLL,
    relative_motion = LIBLIUI_CORE_POINTER_RELATIVE_MOVE,
};

enum class PointerButton : std::uint32_t {
    none = LIBLIUI_CORE_POINTER_BUTTON_NONE,
    left = LIBLIUI_CORE_POINTER_BUTTON_LEFT,
    right = LIBLIUI_CORE_POINTER_BUTTON_RIGHT,
    middle = LIBLIUI_CORE_POINTER_BUTTON_MIDDLE,
    other = LIBLIUI_CORE_POINTER_BUTTON_OTHER,
};

enum class Cursor : std::uint32_t {
    hidden = LIBLIUI_CORE_CURSOR_HIDDEN,
    arrow = LIBLIUI_CORE_CURSOR_ARROW,
    pointer = LIBLIUI_CORE_CURSOR_POINTER,
    text = LIBLIUI_CORE_CURSOR_TEXT,
    grabbing = LIBLIUI_CORE_CURSOR_GRABBING,
    n_resize = LIBLIUI_CORE_CURSOR_N_RESIZE,
    s_resize = LIBLIUI_CORE_CURSOR_S_RESIZE,
    e_resize = LIBLIUI_CORE_CURSOR_E_RESIZE,
    w_resize = LIBLIUI_CORE_CURSOR_W_RESIZE,
    ne_resize = LIBLIUI_CORE_CURSOR_NE_RESIZE,
    nw_resize = LIBLIUI_CORE_CURSOR_NW_RESIZE,
    se_resize = LIBLIUI_CORE_CURSOR_SE_RESIZE,
    sw_resize = LIBLIUI_CORE_CURSOR_SW_RESIZE,
};

inline constexpr std::uint32_t modifier_shift = LIBLIUI_CORE_MODIFIER_SHIFT;
inline constexpr std::uint32_t modifier_ctrl = LIBLIUI_CORE_MODIFIER_CTRL;
inline constexpr std::uint32_t modifier_alt = LIBLIUI_CORE_MODIFIER_ALT;
inline constexpr std::uint32_t modifier_super = LIBLIUI_CORE_MODIFIER_SUPER;

struct PointerEvent {
    PointerEventType type = PointerEventType::move;
    PointerButton button = PointerButton::none;
    std::uint32_t mods = 0;
    float x = 0;
    float y = 0;
    float scroll_x = 0;
    float scroll_y = 0;
    std::uint32_t time = 0;
    bool wheel = false;
    bool stop = false;
    std::uint32_t click_count = 0;
    bool double_click = false;
    bool cancelled = false; // synthetic release after pointer focus loss
    float relative_x = 0;
    float relative_y = 0;
};

enum class PointerConstraint : std::uint32_t {
    none = LIBLIUI_CORE_POINTER_CONSTRAINT_NONE,
    confined = LIBLIUI_CORE_POINTER_CONSTRAINT_CONFINED,
    locked = LIBLIUI_CORE_POINTER_CONSTRAINT_LOCKED,
};

enum class PointerConstraintEventType : std::uint32_t {
    locked = LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_LOCKED,
    unlocked = LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_UNLOCKED,
    confined = LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_CONFINED,
    unconfined = LIBLIUI_CORE_POINTER_CONSTRAINT_EVENT_UNCONFINED,
};

struct PointerConstraintEvent {
    PointerConstraintEventType type = PointerConstraintEventType::unlocked;
};

enum class TouchEventType : std::uint32_t {
    down = LIBLIUI_CORE_TOUCH_DOWN,
    move = LIBLIUI_CORE_TOUCH_MOVE,
    up = LIBLIUI_CORE_TOUCH_UP,
    cancel = LIBLIUI_CORE_TOUCH_CANCEL,
};

struct TouchEvent {
    TouchEventType type = TouchEventType::move;
    std::uint32_t id = 0;
    float x = 0;
    float y = 0;
    std::uint32_t serial = 0;
    std::uint32_t time = 0;
};

enum class TabletEventType : std::uint32_t {
    proximity_in = LIBLIUI_CORE_TABLET_PROXIMITY_IN,
    proximity_out = LIBLIUI_CORE_TABLET_PROXIMITY_OUT,
    down = LIBLIUI_CORE_TABLET_DOWN,
    up = LIBLIUI_CORE_TABLET_UP,
    motion = LIBLIUI_CORE_TABLET_MOTION,
    pressure = LIBLIUI_CORE_TABLET_PRESSURE,
    distance = LIBLIUI_CORE_TABLET_DISTANCE,
    tilt = LIBLIUI_CORE_TABLET_TILT,
    rotation = LIBLIUI_CORE_TABLET_ROTATION,
    slider = LIBLIUI_CORE_TABLET_SLIDER,
    wheel = LIBLIUI_CORE_TABLET_WHEEL,
    button = LIBLIUI_CORE_TABLET_BUTTON,
};

enum class TabletToolType : std::uint32_t {
    unknown = LIBLIUI_CORE_TABLET_TOOL_TYPE_UNKNOWN,
    pen = LIBLIUI_CORE_TABLET_TOOL_TYPE_PEN,
    eraser = LIBLIUI_CORE_TABLET_TOOL_TYPE_ERASER,
    brush = LIBLIUI_CORE_TABLET_TOOL_TYPE_BRUSH,
    pencil = LIBLIUI_CORE_TABLET_TOOL_TYPE_PENCIL,
    airbrush = LIBLIUI_CORE_TABLET_TOOL_TYPE_AIRBRUSH,
    finger = LIBLIUI_CORE_TABLET_TOOL_TYPE_FINGER,
    mouse = LIBLIUI_CORE_TABLET_TOOL_TYPE_MOUSE,
    lens = LIBLIUI_CORE_TABLET_TOOL_TYPE_LENS,
};

struct TabletEvent {
    TabletEventType type = TabletEventType::motion;
    std::uint64_t tool = 0;
    TabletToolType tool_type = TabletToolType::unknown;
    std::uint32_t serial = 0;
    std::uint32_t time = 0;
    float x = 0;
    float y = 0;
    float pressure = 0;
    float distance = 0;
    float tilt_x = 0;
    float tilt_y = 0;
    float rotation = 0;
    float slider = 0;
    float wheel_degrees = 0;
    std::int32_t wheel_clicks = 0;
    std::uint32_t button = 0;
    bool pressed = false;
};

enum class TabletPadEventType : std::uint32_t {
    button = LIBLIUI_CORE_TABLET_PAD_BUTTON,
    ring = LIBLIUI_CORE_TABLET_PAD_RING,
    strip = LIBLIUI_CORE_TABLET_PAD_STRIP,
    dial = LIBLIUI_CORE_TABLET_PAD_DIAL,
    mode_switch = LIBLIUI_CORE_TABLET_PAD_MODE_SWITCH,
};

struct TabletPadEvent {
    TabletPadEventType type = TabletPadEventType::button;
    std::uint64_t pad = 0;
    std::uint32_t group = 0;
    std::uint32_t control = 0;
    std::uint32_t time = 0;
    std::uint32_t serial = 0;
    std::uint32_t button = 0;
    bool pressed = false;
    std::uint32_t mode = 0;
    std::uint32_t source = 0;
    float value = 0;
    std::int32_t value120 = 0;
    bool stop = false;
};

enum class DragEventType : std::uint32_t {
    enter = LIBLIUI_CORE_DRAG_ENTER,
    motion = LIBLIUI_CORE_DRAG_MOTION,
    leave = LIBLIUI_CORE_DRAG_LEAVE,
    drop = LIBLIUI_CORE_DRAG_DROP,
};

struct DragEvent {
    DragEventType type = DragEventType::enter;
    float x = 0;
    float y = 0;
    std::uint32_t serial = 0;
    std::string_view mime;
    std::string_view text;
};

enum class DragSourceEventType : std::uint32_t {
    drop_performed = LIBLIUI_CORE_DRAG_SOURCE_DROP_PERFORMED,
    finished = LIBLIUI_CORE_DRAG_SOURCE_FINISHED,
    cancelled = LIBLIUI_CORE_DRAG_SOURCE_CANCELLED,
};

struct DragSourceEvent {
    DragSourceEventType type = DragSourceEventType::finished;
};

struct KeyEvent {
    std::uint32_t keysym = 0;
    std::uint32_t mods = 0;
    std::uint32_t serial = 0;
    bool pressed = false;
    bool repeat = false;
    std::string_view text;
};

enum class TextInputPreeditStyle : std::uint32_t {
    whole = LIBLIUI_CORE_TEXT_INPUT_PREEDIT_WHOLE,
    selection = LIBLIUI_CORE_TEXT_INPUT_PREEDIT_SELECTION,
    prediction = LIBLIUI_CORE_TEXT_INPUT_PREEDIT_PREDICTION,
    prefix = LIBLIUI_CORE_TEXT_INPUT_PREEDIT_PREFIX,
    suffix = LIBLIUI_CORE_TEXT_INPUT_PREEDIT_SUFFIX,
    spelling_error = LIBLIUI_CORE_TEXT_INPUT_PREEDIT_SPELLING_ERROR,
    compose_error = LIBLIUI_CORE_TEXT_INPUT_PREEDIT_COMPOSE_ERROR,
};

struct TextInputPreeditHint {
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    TextInputPreeditStyle style = TextInputPreeditStyle::whole;
};

struct TextInputEvent {
    std::string_view preedit;
    std::int32_t preedit_cursor = -1;
    std::int32_t preedit_cursor_end = -1;
    std::string_view commit;
    std::uint32_t delete_before = 0;
    std::uint32_t delete_after = 0;
    std::uint32_t action = LIBLIUI_CORE_TEXT_INPUT_ACTION_NONE;
    std::uint32_t action_serial = 0;
    std::span<const TextInputPreeditHint> preedit_hints;
};

struct TextInputState {
    bool enabled = false;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t w = 0;
    std::int32_t h = 0;
    std::string_view surrounding;
    std::int32_t cursor = 0;
    std::int32_t anchor = 0;
    std::uint32_t content_hint = LIBLIUI_CORE_TEXT_INPUT_HINT_NONE;
    std::uint32_t content_purpose =
        LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
    std::uint32_t change_cause =
        LIBLIUI_CORE_TEXT_INPUT_CAUSE_INPUT_METHOD;
    std::uint32_t available_actions = 0;
    std::uint64_t field_id = 0;
};

enum class PasteSource : std::uint32_t {
    regular = LIBLIUI_CORE_PASTE_REGULAR,
    primary = LIBLIUI_CORE_PASTE_PRIMARY,
};

struct PasteEvent {
    std::string_view text;
    PasteSource source = PasteSource::regular;
};

} // namespace libliui::core
