// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <xkbcommon/xkbcommon.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "wl/protocols.hpp"
#include "wl/drag.hpp"

namespace libliui::wl {

    class Display;

    enum class Cursor : uint32_t {
        hidden = 0,
        arrow = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT,
        pointer = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
        text = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT,
        grabbing = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRABBING,
        n_resize = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE,
        s_resize = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_S_RESIZE,
        e_resize = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE,
        w_resize = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_W_RESIZE,
        ne_resize = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NE_RESIZE,
        nw_resize = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NW_RESIZE,
        se_resize = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SE_RESIZE,
        sw_resize = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SW_RESIZE,
    };

    constexpr uint32_t mod_shift = 1, mod_ctrl = 2, mod_alt = 4, mod_super = 8;

    struct PointerEvent {
        enum Type {
            enter,
            leave,
            motion,
            press,
            release,
            scroll,
            relative_motion
        } type;
        float x = 0, y = 0; // surface-local logical coordinates
        uint32_t button = 0;
        uint32_t serial = 0;
        uint32_t time = 0;
        uint32_t mods = 0;
        uint32_t click_count = 0;
        bool double_click = false;
        float dx = 0, dy = 0; // scroll distance in logical pixels
        bool wheel = false;   // mouse wheel notches rather than touchpad motion
        bool stop = false;    // touchpad fingers lifted
        bool cancelled = false; // synthetic release when pointer focus was lost
        float relative_x = 0, relative_y = 0; // relative-pointer deltas
    };

    enum class PointerConstraint {
        none,
        confined,
        locked,
    };

    struct PointerConstraintEvent {
        enum class Type {
            locked,
            unlocked,
            confined,
            unconfined,
        } type = Type::unlocked;
    };

    struct TouchEvent {
        enum Type {
            down,
            move,
            up,
            cancel
        } type;
        uint32_t id = 0;
        float x = 0, y = 0; // surface-local logical coordinates
        uint32_t serial = 0;
        uint32_t time = 0;
    };

    struct TabletEvent {
        enum class Type {
            proximity_in,
            proximity_out,
            down,
            up,
            motion,
            pressure,
            distance,
            tilt,
            rotation,
            slider,
            wheel,
            button
        } type = Type::motion;
        uint64_t tool = 0;
        uint32_t tool_type = 0;
        uint32_t serial = 0;
        uint32_t time = 0;
        float x = 0, y = 0; // surface-local logical coordinates
        float pressure = 0, distance = 0;
        float tilt_x = 0, tilt_y = 0, rotation = 0, slider = 0;
        float wheel_degrees = 0;
        int32_t wheel_clicks = 0;
        uint32_t button = 0;
        bool pressed = false;
    };

    struct TabletPadEvent {
        enum class Type {
            button,
            ring,
            strip,
            dial,
            mode_switch,
        } type = Type::button;
        uint64_t pad = 0;
        uint32_t group = 0;
        uint32_t control = 0;
        uint32_t time = 0;
        uint32_t serial = 0;
        uint32_t button = 0;
        bool pressed = false;
        uint32_t mode = 0;
        uint32_t source = 0;
        float value = 0;
        int32_t value120 = 0;
        bool stop = false;
    };

    struct KeyEvent {
        uint32_t keysym = 0;
        std::string text; // UTF-8 the key produces; empty for control keys
        uint32_t mods = 0;
        bool pressed = false;
        bool repeat = false;
        uint32_t serial = 0;
    };

    struct PreeditHint {
        uint32_t start = 0;
        uint32_t end = 0;
        uint32_t style = 0;
    };

    // One text-input-v3 "done" batch from the input method.
    struct TextInputEvent {
        std::string preedit;
        int preedit_cursor = -1; // byte offset in preedit, -1 hides the cursor
        int preedit_cursor_end = -1;
        std::string commit;
        uint32_t delete_before = 0, delete_after = 0;
        uint32_t action = 0;
        uint32_t action_serial = 0;
        std::vector<PreeditHint> preedit_hints;
    };

    // What the focused text field tells the input method. The caret is surface-local; cursor and anchor are byte
    // offsets into surrounding.
    struct TextInputState {
        bool enabled = false;
        int x = 0, y = 0, w = 0, h = 0;
        std::string surrounding;
        int cursor = 0, anchor = 0;
        uint32_t content_hint = 0;
        uint32_t content_purpose = 0;
        uint32_t change_cause = 0;
        uint32_t available_actions = 0;
        uint64_t field_id = 0;
        bool operator==(const TextInputState &) const = default;
    };

    // Implemented by the owner of a wl_surface; found through the surface's user data.
    class SurfaceSink {
    public:
        virtual ~SurfaceSink() = default;
        virtual void on_pointer(const PointerEvent &) = 0;
        virtual void on_pointer_constraint(const PointerConstraintEvent &) {}
        virtual void on_touch(const TouchEvent &) {}
        virtual void on_tablet(const TabletEvent &) {}
        virtual void on_tablet_pad(const TabletPadEvent &) {}
        virtual bool accepts_drop() const {
            return false;
        }
        virtual void on_drag(const DragEvent &) {}
        virtual void on_drag_source(const DragSourceEvent &) {}
        virtual void on_key(const KeyEvent &) {}
        virtual void on_keyboard_focus(bool) {}
        virtual void on_text_input(const TextInputEvent &) {}
        virtual void on_text_input_language(std::string_view) {}
    };

    class Input {
    public:
        explicit Input(Display &display);
        ~Input();

        void set_cursor(Cursor c);
        // Only real changes are committed: the compositor answers every commit with a done event.
        // The state belongs to target (the current focus when null); other
        // surfaces keep their own state across focus changes.
        void set_text_input(const TextInputState &s,
                            const SurfaceSink *target = nullptr);
        bool text_input_supports_v2() const {
            return text_input_version_ >= 2;
        }
        bool text_input_focused(const SurfaceSink *s) const {
            return s != nullptr && text_focus_ == s;
        }
        void set_input_panel_visible(bool visible);
        // Silently drop any focus pointing at a surface being destroyed (without firing callbacks on it).
        void detach(const SurfaceSink *s);
        // Latest input serial, for move/resize/menu requests.
        uint32_t serial() const {
            return serial_;
        }
        // The surface under the pointer; only it may set the cursor.
        const SurfaceSink *pointer_focus() const {
            return pointer_focus_;
        }
        wl_pointer *pointer() const {
            return pointer_;
        }
        uint32_t mods() const {
            return mods_;
        }
        // Serial of the pointer button press that currently holds the implicit
        // grab, or 0 when no button is pressed.
        uint32_t pointer_press_serial() const {
            return pressed_buttons_.empty() ? 0 : pointer_press_serial_;
        }

        // Listener plumbing (called from the C callbacks).
        void pointer_enter(uint32_t serial, wl_surface *s, float x, float y);
        void pointer_leave(wl_surface *s);
        void pointer_motion(uint32_t time, float x, float y);
        void relative_motion(uint32_t time, float dx, float dy);
        void pointer_button(uint32_t serial, uint32_t time, uint32_t button, bool pressed);
        void pointer_axis(uint32_t axis, float value);
        void pointer_axis120(uint32_t axis, int v120);
        void pointer_axis_discrete(uint32_t axis, int discrete);
        void pointer_axis_source(uint32_t source) {
            axis_source_ = source;
        }
        void pointer_axis_stop(uint32_t axis) {
            if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
                axis_stop_ = true;
            }
        }
        void pointer_frame();
        void touch_down(uint32_t serial, uint32_t time, wl_surface *s, int32_t id,
                        float x, float y);
        void touch_motion(uint32_t time, int32_t id, float x, float y);
        void touch_up(uint32_t serial, uint32_t time, int32_t id);
        void touch_cancel();
        void tablet_added(zwp_tablet_v2 *tablet);
        void tablet_removed(zwp_tablet_v2 *tablet);
        void tablet_tool_added(zwp_tablet_tool_v2 *tool);
        void tablet_tool_removed(zwp_tablet_tool_v2 *tool);
        void tablet_tool_type(zwp_tablet_tool_v2 *tool, uint32_t type);
        void tablet_tool_proximity_in(zwp_tablet_tool_v2 *tool, uint32_t serial,
                                      wl_surface *surface);
        void tablet_tool_proximity_out(zwp_tablet_tool_v2 *tool);
        void tablet_tool_down(zwp_tablet_tool_v2 *tool, uint32_t serial);
        void tablet_tool_up(zwp_tablet_tool_v2 *tool);
        void tablet_tool_motion(zwp_tablet_tool_v2 *tool, float x, float y);
        void tablet_tool_pressure(zwp_tablet_tool_v2 *tool, uint32_t pressure);
        void tablet_tool_distance(zwp_tablet_tool_v2 *tool, uint32_t distance);
        void tablet_tool_tilt(zwp_tablet_tool_v2 *tool, float x, float y);
        void tablet_tool_rotation(zwp_tablet_tool_v2 *tool, float degrees);
        void tablet_tool_slider(zwp_tablet_tool_v2 *tool, int32_t position);
        void tablet_tool_wheel(zwp_tablet_tool_v2 *tool, float degrees,
                               int32_t clicks);
        void tablet_tool_button(zwp_tablet_tool_v2 *tool, uint32_t serial,
                                uint32_t button, bool pressed);
        void tablet_tool_frame(zwp_tablet_tool_v2 *tool, uint32_t time);
        void tablet_pad_added(zwp_tablet_pad_v2 *pad);
        void tablet_pad_removed(zwp_tablet_pad_v2 *pad);
        void tablet_pad_group(zwp_tablet_pad_v2 *pad,
                              zwp_tablet_pad_group_v2 *group);
        void tablet_pad_button(zwp_tablet_pad_v2 *pad, uint32_t time,
                               uint32_t button, bool pressed);
        void tablet_pad_enter(zwp_tablet_pad_v2 *pad, wl_surface *surface);
        void tablet_pad_leave(zwp_tablet_pad_v2 *pad, wl_surface *surface);
        void tablet_pad_group_buttons(zwp_tablet_pad_group_v2 *group,
                                      const wl_array *buttons);
        void tablet_pad_group_mode_switch(zwp_tablet_pad_group_v2 *group,
                                          uint32_t time, uint32_t serial,
                                          uint32_t mode);
        void tablet_pad_group_ring(zwp_tablet_pad_group_v2 *group,
                                   zwp_tablet_pad_ring_v2 *ring);
        void tablet_pad_group_strip(zwp_tablet_pad_group_v2 *group,
                                    zwp_tablet_pad_strip_v2 *strip);
        void tablet_pad_group_dial(zwp_tablet_pad_group_v2 *group,
                                   zwp_tablet_pad_dial_v2 *dial);
        void tablet_pad_ring_source(zwp_tablet_pad_ring_v2 *ring,
                                    uint32_t source);
        void tablet_pad_ring_angle(zwp_tablet_pad_ring_v2 *ring,
                                   float degrees);
        void tablet_pad_ring_stop(zwp_tablet_pad_ring_v2 *ring);
        void tablet_pad_ring_frame(zwp_tablet_pad_ring_v2 *ring, uint32_t time);
        void tablet_pad_strip_source(zwp_tablet_pad_strip_v2 *strip,
                                     uint32_t source);
        void tablet_pad_strip_position(zwp_tablet_pad_strip_v2 *strip,
                                       uint32_t position);
        void tablet_pad_strip_stop(zwp_tablet_pad_strip_v2 *strip);
        void tablet_pad_strip_frame(zwp_tablet_pad_strip_v2 *strip,
                                    uint32_t time);
        void tablet_pad_dial_delta(zwp_tablet_pad_dial_v2 *dial,
                                   int32_t value120);
        void tablet_pad_dial_frame(zwp_tablet_pad_dial_v2 *dial,
                                   uint32_t time);
        void keymap(int fd, uint32_t size);
        void key_enter(wl_surface *s, uint32_t serial);
        void key_leave();
        void key(uint32_t serial, uint32_t key, bool pressed);
        void modifiers(uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group);
        void repeat_info(int rate, int delay) {
            repeat_rate_ = rate;
            repeat_delay_ = delay;
        }
        void capabilities(uint32_t caps);
        void text_input_enter(wl_surface *s);
        void text_input_leave();
        void text_input_done();
        void text_input_language(std::string_view language);
        TextInputEvent pending_text_;

    private:
        void emit_key(uint32_t key, bool pressed, bool repeat);
        void repeat_tick();
        void stop_repeat();
        void flush_text_input(bool reset = false);

        Display &display_;
        wl_pointer *pointer_ = nullptr;
        zwp_relative_pointer_v1 *relative_pointer_ = nullptr;
        wl_keyboard *keyboard_ = nullptr;
        wp_cursor_shape_device_v1 *cursor_device_ = nullptr;
        SurfaceSink *pointer_focus_ = nullptr;
        SurfaceSink *key_focus_ = nullptr;
        uint32_t enter_serial_ = 0, serial_ = 0;
        uint32_t pointer_press_serial_ = 0;
        Cursor cursor_ = Cursor::arrow;
        float px_ = 0, py_ = 0;
        uint32_t pointer_time_ = 0;
        std::vector<uint32_t> pressed_buttons_;
        struct TouchPoint {
            SurfaceSink *focus = nullptr;
            float x = 0, y = 0;
            uint32_t time = 0;
        };
        std::map<uint32_t, TouchPoint> touch_points_;
        wl_touch *touch_ = nullptr;
        struct TabletTool {
            uint64_t id = 0;
            uint32_t type = 0;
            SurfaceSink *focus = nullptr;
            float x = 0, y = 0;
            uint32_t last_time = 0;
            struct Pending {
                SurfaceSink *focus = nullptr;
                TabletEvent event;
            };
            std::vector<Pending> pending;
        };
        void queue_tablet(zwp_tablet_tool_v2 *tool, TabletEvent event,
                          SurfaceSink *focus);
        void flush_tablet(zwp_tablet_tool_v2 *tool, uint32_t time);
        zwp_tablet_seat_v2 *tablet_seat_ = nullptr;
        std::map<zwp_tablet_tool_v2 *, TabletTool> tablet_tools_;
        std::map<zwp_tablet_v2 *, bool> tablets_;
        uint64_t next_tablet_tool_id_ = 1;
        struct TabletPadState {
            uint64_t id = 0;
            wl_surface *surface = nullptr;
            SurfaceSink *focus = nullptr;
            uint32_t next_group = 0;
        };
        struct TabletPadGroupState {
            zwp_tablet_pad_v2 *pad = nullptr;
            uint32_t index = 0;
            uint32_t mode = 0;
            std::vector<uint32_t> buttons;
            uint32_t next_ring = 0;
            uint32_t next_strip = 0;
            uint32_t next_dial = 0;
        };
        struct TabletPadRingState {
            zwp_tablet_pad_group_v2 *group = nullptr;
            uint32_t control = 0;
            uint32_t source = 0;
            float angle = 0;
            bool stop = false;
            bool dirty = false;
        };
        struct TabletPadStripState {
            zwp_tablet_pad_group_v2 *group = nullptr;
            uint32_t control = 0;
            uint32_t source = 0;
            float position = 0;
            bool stop = false;
            bool dirty = false;
        };
        struct TabletPadDialState {
            zwp_tablet_pad_group_v2 *group = nullptr;
            uint32_t control = 0;
            int32_t value120 = 0;
            bool dirty = false;
        };
        void emit_tablet_pad(zwp_tablet_pad_v2 *pad, TabletPadEvent event);
        void destroy_tablet_pads();
        std::map<zwp_tablet_pad_v2 *, TabletPadState> tablet_pads_;
        std::map<zwp_tablet_pad_group_v2 *, TabletPadGroupState> tablet_pad_groups_;
        std::map<zwp_tablet_pad_ring_v2 *, TabletPadRingState> tablet_pad_rings_;
        std::map<zwp_tablet_pad_strip_v2 *, TabletPadStripState> tablet_pad_strips_;
        std::map<zwp_tablet_pad_dial_v2 *, TabletPadDialState> tablet_pad_dials_;
        uint64_t next_tablet_pad_id_ = 1;
        std::array<float, 2> axis_{};
        std::array<int, 2> axis120_{};
        std::array<int, 2> axis_discrete_{};
        uint32_t axis_source_ = 0;
        bool axis_stop_ = false, has_axis_ = false, has_axis120_ = false;

        zwp_text_input_v3 *text_input_ = nullptr;
        uint32_t text_input_version_ = 0;
        SurfaceSink *text_focus_ = nullptr;
        TextInputState ti_want_, ti_sent_;
        std::map<const SurfaceSink *, TextInputState> text_states_;

        xkb_context *xkb_ = nullptr;
        xkb_keymap *keymap_ = nullptr;
        xkb_state *state_ = nullptr;
        uint32_t mods_ = 0;
        int repeat_rate_ = 25, repeat_delay_ = 600;
        uint32_t repeat_key_ = 0;
        uint64_t repeat_timer_ = 0;
    };

} // namespace libliui::wl
