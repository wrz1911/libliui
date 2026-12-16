#pragma once

#include <cstdint>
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
};

enum class PointerButton : std::uint32_t {
    none = LIBLIUI_CORE_POINTER_BUTTON_NONE,
    left = LIBLIUI_CORE_POINTER_BUTTON_LEFT,
    right = LIBLIUI_CORE_POINTER_BUTTON_RIGHT,
    middle = LIBLIUI_CORE_POINTER_BUTTON_MIDDLE,
    other = LIBLIUI_CORE_POINTER_BUTTON_OTHER,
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
};

struct KeyEvent {
    std::uint32_t keysym = 0;
    std::uint32_t mods = 0;
    std::uint32_t serial = 0;
    bool pressed = false;
    bool repeat = false;
    std::string_view text;
};

struct TextInputEvent {
    std::string_view preedit;
    std::int32_t preedit_cursor = -1;
    std::string_view commit;
    std::uint32_t delete_before = 0;
    std::uint32_t delete_after = 0;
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
};

} // namespace libliui::core
