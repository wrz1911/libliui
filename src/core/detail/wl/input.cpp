// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "wl/input.hpp"

#include <algorithm>
#include <cstring>

#include <sys/mman.h>
#include <unistd.h>

#include "core/loop.hpp"
#include "wl/display.hpp"

namespace libliui::wl {

    // Public input.h values are mirrored here because this layer has no
    // include path to the public headers.
    constexpr uint32_t text_input_action_flag_submit = 1u << 0;
    constexpr uint32_t text_input_cause_other = 1u;

    // Clamp a byte offset into text and snap it to a UTF-8 code point start.
    static std::size_t text_input_offset(std::string_view text, int offset) {
        if (offset <= 0) {
            return 0;
        }
        std::size_t at = std::min(static_cast<std::size_t>(offset), text.size());
        while (at > 0 && at < text.size() &&
               (static_cast<unsigned char>(text[at]) & 0xc0u) == 0x80u) {
            --at;
        }
        return at;
    }

    static Input *self(void *data) {
        return static_cast<Input *>(data);
    }
    static float fx(wl_fixed_t v) {
        return static_cast<float>(wl_fixed_to_double(v));
    }

    static const wl_pointer_listener pointer_listener{
        .enter =
            [](void *d, wl_pointer *, uint32_t serial, wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
                self(d)->pointer_enter(serial, s, fx(x), fx(y));
            },
        .leave =
            [](void *d, wl_pointer *, uint32_t, wl_surface *s) {
                self(d)->pointer_leave(s);
            },
        .motion =
            [](void *d, wl_pointer *, uint32_t time, wl_fixed_t x, wl_fixed_t y) {
                self(d)->pointer_motion(time, fx(x), fx(y));
            },
        .button =
            [](void *d, wl_pointer *, uint32_t serial, uint32_t time, uint32_t button, uint32_t state) {
                self(d)->pointer_button(serial, time, button, state == WL_POINTER_BUTTON_STATE_PRESSED);
            },
        .axis =
            [](void *d, wl_pointer *, uint32_t, uint32_t axis, wl_fixed_t v) {
                self(d)->pointer_axis(axis, fx(v));
            },
        .frame =
            [](void *d, wl_pointer *) {
                self(d)->pointer_frame();
            },
        .axis_source =
            [](void *d, wl_pointer *, uint32_t source) {
                self(d)->pointer_axis_source(source);
            },
        .axis_stop =
            [](void *d, wl_pointer *, uint32_t, uint32_t axis) {
                self(d)->pointer_axis_stop(axis);
            },
        .axis_discrete =
            [](void *d, wl_pointer *, uint32_t axis, int32_t discrete) {
                self(d)->pointer_axis_discrete(axis, discrete);
            },
        .axis_value120 =
            [](void *d, wl_pointer *, uint32_t axis, int32_t v) {
                self(d)->pointer_axis120(axis, v);
            },
        .axis_relative_direction = [](void *, wl_pointer *, uint32_t, uint32_t) {},
    };

    static const zwp_relative_pointer_v1_listener relative_pointer_listener{
        .relative_motion =
            [](void *d, zwp_relative_pointer_v1 *, uint32_t utime_hi,
               uint32_t utime_lo, wl_fixed_t dx, wl_fixed_t dy,
               wl_fixed_t, wl_fixed_t) {
                const uint64_t microseconds =
                    (static_cast<uint64_t>(utime_hi) << 32) | utime_lo;
                self(d)->relative_motion(
                    static_cast<uint32_t>(microseconds / 1000), fx(dx),
                    fx(dy));
            },
    };

    static const wl_touch_listener touch_listener{
        .down =
            [](void *d, wl_touch *, uint32_t serial, uint32_t time, wl_surface *s, int32_t id,
               wl_fixed_t x, wl_fixed_t y) {
                self(d)->touch_down(serial, time, s, id, fx(x), fx(y));
            },
        .up =
            [](void *d, wl_touch *, uint32_t serial, uint32_t time, int32_t id) {
                self(d)->touch_up(serial, time, id);
            },
        .motion =
            [](void *d, wl_touch *, uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y) {
                self(d)->touch_motion(time, id, fx(x), fx(y));
            },
        .frame = [](void *, wl_touch *) {},
        .cancel =
            [](void *d, wl_touch *) {
                self(d)->touch_cancel();
            },
        .shape = [](void *, wl_touch *, int32_t, wl_fixed_t, wl_fixed_t) {},
        .orientation = [](void *, wl_touch *, int32_t, wl_fixed_t) {},
    };

    static const zwp_tablet_v2_listener tablet_listener{
        .name = [](void *, zwp_tablet_v2 *, const char *) {},
        .id = [](void *, zwp_tablet_v2 *, uint32_t, uint32_t) {},
        .path = [](void *, zwp_tablet_v2 *, const char *) {},
        .done = [](void *, zwp_tablet_v2 *) {},
        .removed =
            [](void *d, zwp_tablet_v2 *tablet) {
                self(d)->tablet_removed(tablet);
            },
        .bustype = [](void *, zwp_tablet_v2 *, uint32_t) {},
    };

    static const zwp_tablet_seat_v2_listener tablet_seat_listener{
        .tablet_added =
            [](void *d, zwp_tablet_seat_v2 *, zwp_tablet_v2 *tablet) {
                self(d)->tablet_added(tablet);
            },
        .tool_added =
            [](void *d, zwp_tablet_seat_v2 *, zwp_tablet_tool_v2 *tool) {
                self(d)->tablet_tool_added(tool);
            },
        .pad_added =
            [](void *d, zwp_tablet_seat_v2 *, zwp_tablet_pad_v2 *pad) {
                self(d)->tablet_pad_added(pad);
            },
    };

    static const zwp_tablet_tool_v2_listener tablet_tool_listener{
        .type =
            [](void *d, zwp_tablet_tool_v2 *tool, uint32_t type) {
                self(d)->tablet_tool_type(tool, type);
            },
        .hardware_serial =
            [](void *, zwp_tablet_tool_v2 *, uint32_t, uint32_t) {},
        .hardware_id_wacom =
            [](void *, zwp_tablet_tool_v2 *, uint32_t, uint32_t) {},
        .capability = [](void *, zwp_tablet_tool_v2 *, uint32_t) {},
        .done = [](void *, zwp_tablet_tool_v2 *) {},
        .removed =
            [](void *d, zwp_tablet_tool_v2 *tool) {
                self(d)->tablet_tool_removed(tool);
            },
        .proximity_in =
            [](void *d, zwp_tablet_tool_v2 *tool, uint32_t serial,
               zwp_tablet_v2 *, wl_surface *surface) {
                self(d)->tablet_tool_proximity_in(tool, serial, surface);
            },
        .proximity_out =
            [](void *d, zwp_tablet_tool_v2 *tool) {
                self(d)->tablet_tool_proximity_out(tool);
            },
        .down =
            [](void *d, zwp_tablet_tool_v2 *tool, uint32_t serial) {
                self(d)->tablet_tool_down(tool, serial);
            },
        .up =
            [](void *d, zwp_tablet_tool_v2 *tool) {
                self(d)->tablet_tool_up(tool);
            },
        .motion =
            [](void *d, zwp_tablet_tool_v2 *tool, wl_fixed_t x,
               wl_fixed_t y) {
                self(d)->tablet_tool_motion(tool, fx(x), fx(y));
            },
        .pressure =
            [](void *d, zwp_tablet_tool_v2 *tool, uint32_t pressure) {
                self(d)->tablet_tool_pressure(tool, pressure);
            },
        .distance =
            [](void *d, zwp_tablet_tool_v2 *tool, uint32_t distance) {
                self(d)->tablet_tool_distance(tool, distance);
            },
        .tilt =
            [](void *d, zwp_tablet_tool_v2 *tool, wl_fixed_t x,
               wl_fixed_t y) {
                self(d)->tablet_tool_tilt(tool, fx(x), fx(y));
            },
        .rotation =
            [](void *d, zwp_tablet_tool_v2 *tool, wl_fixed_t degrees) {
                self(d)->tablet_tool_rotation(tool, fx(degrees));
            },
        .slider =
            [](void *d, zwp_tablet_tool_v2 *tool, int32_t position) {
                self(d)->tablet_tool_slider(tool, position);
            },
        .wheel =
            [](void *d, zwp_tablet_tool_v2 *tool, wl_fixed_t degrees,
               int32_t clicks) {
                self(d)->tablet_tool_wheel(tool, fx(degrees), clicks);
            },
        .button =
            [](void *d, zwp_tablet_tool_v2 *tool, uint32_t serial,
               uint32_t button, uint32_t state) {
                self(d)->tablet_tool_button(
                    tool, serial, button,
                    state == ZWP_TABLET_TOOL_V2_BUTTON_STATE_PRESSED);
            },
        .frame =
            [](void *d, zwp_tablet_tool_v2 *tool, uint32_t time) {
                self(d)->tablet_tool_frame(tool, time);
            },
    };

    static const zwp_tablet_pad_v2_listener tablet_pad_listener{
        .group =
            [](void *d, zwp_tablet_pad_v2 *pad,
               zwp_tablet_pad_group_v2 *group) {
                self(d)->tablet_pad_group(pad, group);
            },
        .path = [](void *, zwp_tablet_pad_v2 *, const char *) {},
        .buttons = [](void *, zwp_tablet_pad_v2 *, uint32_t) {},
        .done = [](void *, zwp_tablet_pad_v2 *) {},
        .button =
            [](void *d, zwp_tablet_pad_v2 *pad, uint32_t time,
               uint32_t button, uint32_t state) {
                self(d)->tablet_pad_button(
                    pad, time, button,
                    state == ZWP_TABLET_PAD_V2_BUTTON_STATE_PRESSED);
            },
        .enter =
            [](void *d, zwp_tablet_pad_v2 *pad, uint32_t, zwp_tablet_v2 *,
               wl_surface *surface) {
                self(d)->tablet_pad_enter(pad, surface);
            },
        .leave =
            [](void *d, zwp_tablet_pad_v2 *pad, uint32_t,
               wl_surface *surface) {
                self(d)->tablet_pad_leave(pad, surface);
            },
        .removed =
            [](void *d, zwp_tablet_pad_v2 *pad) {
                self(d)->tablet_pad_removed(pad);
            },
    };

    static const zwp_tablet_pad_group_v2_listener tablet_pad_group_listener{
        .buttons =
            [](void *d, zwp_tablet_pad_group_v2 *group,
               struct wl_array *buttons) {
                self(d)->tablet_pad_group_buttons(group, buttons);
            },
        .ring =
            [](void *d, zwp_tablet_pad_group_v2 *group,
               zwp_tablet_pad_ring_v2 *ring) {
                self(d)->tablet_pad_group_ring(group, ring);
            },
        .strip =
            [](void *d, zwp_tablet_pad_group_v2 *group,
               zwp_tablet_pad_strip_v2 *strip) {
                self(d)->tablet_pad_group_strip(group, strip);
            },
        .modes = [](void *, zwp_tablet_pad_group_v2 *, uint32_t) {},
        .done = [](void *, zwp_tablet_pad_group_v2 *) {},
        .mode_switch =
            [](void *d, zwp_tablet_pad_group_v2 *group, uint32_t time,
               uint32_t serial, uint32_t mode) {
                self(d)->tablet_pad_group_mode_switch(group, time, serial,
                                                     mode);
            },
        .dial =
            [](void *d, zwp_tablet_pad_group_v2 *group,
               zwp_tablet_pad_dial_v2 *dial) {
                self(d)->tablet_pad_group_dial(group, dial);
            },
    };

    static const zwp_tablet_pad_ring_v2_listener tablet_pad_ring_listener{
        .source =
            [](void *d, zwp_tablet_pad_ring_v2 *ring, uint32_t source) {
                self(d)->tablet_pad_ring_source(ring, source);
            },
        .angle =
            [](void *d, zwp_tablet_pad_ring_v2 *ring, wl_fixed_t degrees) {
                self(d)->tablet_pad_ring_angle(ring, fx(degrees));
            },
        .stop =
            [](void *d, zwp_tablet_pad_ring_v2 *ring) {
                self(d)->tablet_pad_ring_stop(ring);
            },
        .frame =
            [](void *d, zwp_tablet_pad_ring_v2 *ring, uint32_t time) {
                self(d)->tablet_pad_ring_frame(ring, time);
            },
    };

    static const zwp_tablet_pad_strip_v2_listener tablet_pad_strip_listener{
        .source =
            [](void *d, zwp_tablet_pad_strip_v2 *strip, uint32_t source) {
                self(d)->tablet_pad_strip_source(strip, source);
            },
        .position =
            [](void *d, zwp_tablet_pad_strip_v2 *strip, uint32_t position) {
                self(d)->tablet_pad_strip_position(strip, position);
            },
        .stop =
            [](void *d, zwp_tablet_pad_strip_v2 *strip) {
                self(d)->tablet_pad_strip_stop(strip);
            },
        .frame =
            [](void *d, zwp_tablet_pad_strip_v2 *strip, uint32_t time) {
                self(d)->tablet_pad_strip_frame(strip, time);
            },
    };

    static const zwp_tablet_pad_dial_v2_listener tablet_pad_dial_listener{
        .delta =
            [](void *d, zwp_tablet_pad_dial_v2 *dial, int32_t value120) {
                self(d)->tablet_pad_dial_delta(dial, value120);
            },
        .frame =
            [](void *d, zwp_tablet_pad_dial_v2 *dial, uint32_t time) {
                self(d)->tablet_pad_dial_frame(dial, time);
            },
    };

    static const wl_keyboard_listener keyboard_listener{
        .keymap =
            [](void *d, wl_keyboard *, uint32_t, int32_t fd, uint32_t size) {
                self(d)->keymap(fd, size);
            },
        .enter =
            [](void *d, wl_keyboard *, uint32_t serial, wl_surface *s, wl_array *) {
                self(d)->key_enter(s, serial);
            },
        .leave =
            [](void *d, wl_keyboard *, uint32_t, wl_surface *) {
                self(d)->key_leave();
            },
        .key =
            [](void *d, wl_keyboard *, uint32_t serial, uint32_t, uint32_t key, uint32_t state) {
                self(d)->key(serial, key, state == WL_KEYBOARD_KEY_STATE_PRESSED);
            },
        .modifiers =
            [](void *d, wl_keyboard *, uint32_t, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group) {
                self(d)->modifiers(dep, lat, lock, group);
            },
        .repeat_info =
            [](void *d, wl_keyboard *, int32_t rate, int32_t delay) {
                self(d)->repeat_info(rate, delay);
            },
    };

    static const zwp_text_input_v3_listener text_input_listener{
        .enter =
            [](void *d, zwp_text_input_v3 *, wl_surface *s) {
                self(d)->text_input_enter(s);
            },
        .leave =
            [](void *d, zwp_text_input_v3 *, wl_surface *) {
                self(d)->text_input_leave();
            },
        .preedit_string =
            [](void *d, zwp_text_input_v3 *, const char *text, int32_t begin, int32_t end) {
                self(d)->pending_text_.preedit = text ? text : "";
                self(d)->pending_text_.preedit_cursor = begin;
                self(d)->pending_text_.preedit_cursor_end = end;
            },
        .commit_string =
            [](void *d, zwp_text_input_v3 *, const char *text) {
                self(d)->pending_text_.commit = text ? text : "";
            },
        .delete_surrounding_text =
            [](void *d, zwp_text_input_v3 *, uint32_t before, uint32_t after) {
                self(d)->pending_text_.delete_before = before;
                self(d)->pending_text_.delete_after = after;
            },
        .done =
            [](void *d, zwp_text_input_v3 *, uint32_t) {
                self(d)->text_input_done();
            },
        .action =
            [](void *d, zwp_text_input_v3 *, uint32_t action, uint32_t serial) {
                self(d)->pending_text_.action = action;
                self(d)->pending_text_.action_serial = serial;
            },
        .language =
            [](void *d, zwp_text_input_v3 *, const char *language) {
                self(d)->text_input_language(language ? language : "");
            },
        .preedit_hint =
            [](void *d, zwp_text_input_v3 *, uint32_t start, uint32_t end,
               uint32_t hint) {
                self(d)->pending_text_.preedit_hints.push_back(
                    PreeditHint{start, end, hint});
            },
    };

    static const wl_seat_listener seat_listener{
        .capabilities =
            [](void *d, wl_seat *, uint32_t caps) {
                self(d)->capabilities(caps);
            },
        .name = [](void *, wl_seat *, const char *) {},
    };

    static SurfaceSink *sink(wl_surface *s) {
        return s ? static_cast<SurfaceSink *>(wl_surface_get_user_data(s)) : nullptr;
    }

    Input::Input(Display &display)
    : display_(display),
      xkb_(xkb_context_new(XKB_CONTEXT_NO_FLAGS)) {
        wl_seat_add_listener(display_.seat, &seat_listener, this);
        if (display_.text_input) {
            text_input_ = zwp_text_input_manager_v3_get_text_input(display_.text_input, display_.seat);
            if (text_input_ != nullptr) {
                text_input_version_ = wl_proxy_get_version(
                    reinterpret_cast<wl_proxy *>(text_input_));
            }
            zwp_text_input_v3_add_listener(text_input_, &text_input_listener, this);
        }
        if (display_.tablet_manager) {
            tablet_seat_ = zwp_tablet_manager_v2_get_tablet_seat(display_.tablet_manager,
                                                                 display_.seat);
            if (tablet_seat_) {
                zwp_tablet_seat_v2_add_listener(tablet_seat_, &tablet_seat_listener,
                                                this);
            }
        }
    }

    Input::~Input() {
        stop_repeat();
        destroy_tablet_pads();
        for (auto &[tool, state] : tablet_tools_) {
            (void)state;
            zwp_tablet_tool_v2_destroy(tool);
        }
        tablet_tools_.clear();
        for (auto &[tablet, present] : tablets_) {
            (void)present;
            zwp_tablet_v2_destroy(tablet);
        }
        tablets_.clear();
        if (tablet_seat_) {
            zwp_tablet_seat_v2_destroy(tablet_seat_);
            tablet_seat_ = nullptr;
        }
        if (text_input_) {
            zwp_text_input_v3_destroy(text_input_);
        }
        if (cursor_device_) {
            wp_cursor_shape_device_v1_destroy(cursor_device_);
        }
        if (pointer_) {
            if (relative_pointer_) {
                zwp_relative_pointer_v1_destroy(relative_pointer_);
                relative_pointer_ = nullptr;
            }
            wl_pointer_release(pointer_);
        }
        if (touch_) {
            wl_touch_release(touch_);
        }
        if (keyboard_) {
            wl_keyboard_release(keyboard_);
        }
        xkb_state_unref(state_);
        xkb_keymap_unref(keymap_);
        xkb_context_unref(xkb_);
    }

    void Input::capabilities(uint32_t caps) {
        if ((caps & WL_SEAT_CAPABILITY_POINTER) && !pointer_) {
            pointer_ = wl_seat_get_pointer(display_.seat);
            wl_pointer_add_listener(pointer_, &pointer_listener, this);
            if (display_.cursor_shape) {
                cursor_device_ = wp_cursor_shape_manager_v1_get_pointer(display_.cursor_shape, pointer_);
            }
            if (display_.relative_pointer_manager && !relative_pointer_) {
                relative_pointer_ =
                    zwp_relative_pointer_manager_v1_get_relative_pointer(
                        display_.relative_pointer_manager, pointer_);
                if (relative_pointer_) {
                    zwp_relative_pointer_v1_add_listener(
                        relative_pointer_, &relative_pointer_listener, this);
                }
            }
        } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && pointer_) {
            if (pointer_focus_) {
                pointer_focus_->on_pointer({.type = PointerEvent::leave, .x = px_, .y = py_});
                pointer_focus_ = nullptr;
            }
            if (cursor_device_) {
                wp_cursor_shape_device_v1_destroy(cursor_device_);
                cursor_device_ = nullptr;
            }
            if (relative_pointer_) {
                zwp_relative_pointer_v1_destroy(relative_pointer_);
                relative_pointer_ = nullptr;
            }
            wl_pointer_release(pointer_);
            pointer_ = nullptr;
        }
        if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !keyboard_) {
            keyboard_ = wl_seat_get_keyboard(display_.seat);
            wl_keyboard_add_listener(keyboard_, &keyboard_listener, this);
        } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && keyboard_) {
            key_leave();
            wl_keyboard_release(keyboard_);
            keyboard_ = nullptr;
        }
        if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !touch_) {
            touch_ = wl_seat_get_touch(display_.seat);
            wl_touch_add_listener(touch_, &touch_listener, this);
        } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && touch_) {
            touch_cancel();
            wl_touch_release(touch_);
            touch_ = nullptr;
        }
    }

    void Input::detach(const SurfaceSink *s) {
        if (pointer_focus_ == s) {
            pressed_buttons_.clear();
            pointer_focus_ = nullptr;
        }
        if (key_focus_ == s) {
            stop_repeat();
            key_focus_ = nullptr;
        }
        if (text_focus_ == s) {
            text_focus_ = nullptr;
            ti_want_ = {};
            ti_sent_ = {};
            pending_text_ = {};
        }
        text_states_.erase(s);
        std::erase_if(touch_points_, [s](const auto &entry) {
            return entry.second.focus == s;
        });
        for (auto &[tool, state] : tablet_tools_) {
            (void)tool;
            if (state.focus == s) {
                state.focus = nullptr;
            }
            std::erase_if(state.pending, [s](const TabletTool::Pending &entry) {
                return entry.focus == s;
            });
        }
        for (auto &[pad, state] : tablet_pads_) {
            (void)pad;
            if (state.focus == s) {
                state.focus = nullptr;
                state.surface = nullptr;
            }
        }
    }

    void Input::set_text_input(const TextInputState &s, const SurfaceSink *target) {
        if (target == nullptr) {
            target = text_focus_;
        }
        if (target == nullptr) {
            return;
        }
        TextInputState &stored = text_states_[target];
        const bool reset =
            target == text_focus_ && stored.enabled && s.enabled &&
            stored.field_id != s.field_id;
        if (s.enabled) {
            stored = s;
        } else {
            stored = {};
        }
        if (target == text_focus_) {
            ti_want_ = stored;
            flush_text_input(reset);
        }
    }

    void Input::flush_text_input(bool reset) {
        if (!text_input_ || !text_focus_ ||
            (!reset && ti_want_ == ti_sent_)) {
            return;
        }
        if (reset && ti_sent_.enabled) {
            // A different editable field in the same surface gets a fresh
            // IME context. Commit the disable before enabling again so the
            // compositor's reset semantics run for the old field.
            zwp_text_input_v3_disable(text_input_);
            zwp_text_input_v3_commit(text_input_);
            ti_sent_ = {};
            pending_text_ = {};
        }
        if (ti_want_.enabled) {
            if (!ti_sent_.enabled) {
                zwp_text_input_v3_enable(text_input_);
            }
            uint32_t hint = ti_want_.content_hint;
            if (text_input_version_ < 2) {
                hint &= ~(ZWP_TEXT_INPUT_V3_CONTENT_HINT_ON_SCREEN_INPUT_PROVIDED |
                          ZWP_TEXT_INPUT_V3_CONTENT_HINT_NO_EMOJI |
                          ZWP_TEXT_INPUT_V3_CONTENT_HINT_PREEDIT_SHOWN);
            }
            zwp_text_input_v3_set_content_type(
                text_input_, hint, ti_want_.content_purpose);
            if (text_input_version_ >= 2) {
                wl_array actions;
                wl_array_init(&actions);
                if ((ti_want_.available_actions &
                     text_input_action_flag_submit) != 0) {
                    auto *slot = static_cast<uint32_t *>(
                        wl_array_add(&actions, sizeof(uint32_t)));
                    if (slot != nullptr) {
                        *slot = ZWP_TEXT_INPUT_V3_ACTION_SUBMIT;
                    }
                }
                zwp_text_input_v3_set_available_actions(text_input_,
                                                        &actions);
                wl_array_release(&actions);
            }
            if (ti_want_.change_cause ==
                text_input_cause_other) {
                zwp_text_input_v3_set_text_change_cause(
                    text_input_, ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_OTHER);
            }
            // The protocol caps surrounding text below 4000 bytes. Send a
            // UTF-8 aligned window around the caret instead of silently
            // leaving the previous (possibly stale) surrounding text active.
            constexpr std::size_t max_surrounding = 3800;
            std::string_view text = ti_want_.surrounding;
            std::size_t cursor = text_input_offset(text, ti_want_.cursor);
            std::size_t anchor = text_input_offset(text, ti_want_.anchor);
            std::size_t start = 0;
            if (text.size() > max_surrounding) {
                start = cursor > max_surrounding / 2 ? cursor - max_surrounding / 2 : 0;
                if (start + max_surrounding > text.size()) {
                    start = text.size() - max_surrounding;
                }
                while (start < text.size() && (static_cast<unsigned char>(text[start]) & 0xc0u) == 0x80u) {
                    ++start;
                }
            }
            std::size_t end = std::min(text.size(), start + max_surrounding);
            while (end > start && end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0u) == 0x80u) {
                --end;
            }
            const std::size_t window_size = end - start;
            const int window_cursor = static_cast<int>(std::clamp(cursor, start, end) - start);
            const int window_anchor = static_cast<int>(std::clamp(anchor, start, end) - start);
            const std::string window(text.substr(start, window_size));
            zwp_text_input_v3_set_surrounding_text(
                text_input_, window.c_str(), window_cursor, window_anchor);
            zwp_text_input_v3_set_cursor_rectangle(text_input_, ti_want_.x, ti_want_.y, ti_want_.w, ti_want_.h);
        } else {
            zwp_text_input_v3_disable(text_input_);
        }
        zwp_text_input_v3_commit(text_input_);
        ti_sent_ = ti_want_;
    }

    void Input::text_input_enter(wl_surface *s) {
        text_focus_ = sink(s);
        ti_sent_ = {};
        pending_text_ = {};
        if (text_focus_ != nullptr) {
            const auto it = text_states_.find(text_focus_);
            ti_want_ = it != text_states_.end() ? it->second : TextInputState{};
        } else {
            ti_want_ = {};
        }
        flush_text_input();
    }

    void Input::text_input_leave() {
        SurfaceSink *const previous = text_focus_;
        text_focus_ = nullptr;
        ti_want_ = {};
        ti_sent_ = {};
        pending_text_ = {};
        if (previous != nullptr) {
            // The protocol asks the client to reset any preedit when
            // text-input focus leaves. Deliver an empty batch so display-only
            // composition does not survive a focus switch; no document edit
            // is implied.
            previous->on_text_input(TextInputEvent{});
        }
    }

    void Input::text_input_done() {
        TextInputEvent e = std::move(pending_text_);
        pending_text_ = {};
        if (text_focus_) {
            text_focus_->on_text_input(e);
        }
    }

    void Input::text_input_language(std::string_view language) {
        if (text_focus_ != nullptr) {
            text_focus_->on_text_input_language(language);
        }
    }

    void Input::set_input_panel_visible(bool visible) {
        if (!text_input_ || !text_focus_ || text_input_version_ < 2) {
            return;
        }
        if (visible) {
            zwp_text_input_v3_show_input_panel(text_input_);
        } else {
            zwp_text_input_v3_hide_input_panel(text_input_);
        }
    }

    void Input::set_cursor(Cursor c) {
        if (c == cursor_) {
            return;
        }
        cursor_ = c;
        if (!pointer_focus_) {
            return;
        }
        if (c == Cursor::hidden) {
            if (pointer_) {
                wl_pointer_set_cursor(pointer_, enter_serial_, nullptr, 0, 0);
            }
        } else if (cursor_device_) {
            wp_cursor_shape_device_v1_set_shape(cursor_device_, enter_serial_, static_cast<uint32_t>(c));
        }
    }

    void Input::pointer_enter(uint32_t serial, wl_surface *s, float x, float y) {
        pointer_focus_ = sink(s);
        enter_serial_ = serial;
        px_ = x, py_ = y;
        if (cursor_ == Cursor::hidden) {
            if (pointer_) {
                wl_pointer_set_cursor(pointer_, serial, nullptr, 0, 0);
            }
        } else if (cursor_device_) {
            wp_cursor_shape_device_v1_set_shape(cursor_device_, serial, static_cast<uint32_t>(cursor_));
        }
        if (pointer_focus_) {
            pointer_focus_->on_pointer({.type = PointerEvent::enter, .x = x, .y = y,
                                        .serial = serial, .mods = mods_});
        }
    }

    void Input::pointer_leave(wl_surface *) {
        if (pointer_focus_) {
            for (const uint32_t button : pressed_buttons_) {
                pointer_focus_->on_pointer({.type = PointerEvent::release, .x = px_, .y = py_,
                                            .button = button, .time = pointer_time_,
                                            .mods = mods_, .cancelled = true});
            }
        }
        pressed_buttons_.clear();
        if (pointer_focus_) {
            pointer_focus_->on_pointer({.type = PointerEvent::leave, .x = px_, .y = py_,
                                        .mods = mods_});
        }
        pointer_focus_ = nullptr;
    }

    void Input::pointer_motion(uint32_t time, float x, float y) {
        pointer_time_ = time;
        px_ = x, py_ = y;
        if (pointer_focus_) {
            pointer_focus_->on_pointer({.type = PointerEvent::motion, .x = x, .y = y,
                                        .time = time, .mods = mods_});
        }
    }

    void Input::relative_motion(uint32_t time, float dx, float dy) {
        if (pointer_focus_ == nullptr) {
            return;
        }
        pointer_focus_->on_pointer({
            .type = PointerEvent::relative_motion,
            .x = px_,
            .y = py_,
            .time = time,
            .mods = mods_,
            .relative_x = dx,
            .relative_y = dy,
        });
    }

    void Input::pointer_button(uint32_t serial, uint32_t time, uint32_t button, bool pressed) {
        serial_ = serial, pointer_time_ = time;
        if (pressed) {
            pointer_press_serial_ = serial;
            if (pointer_focus_ && std::ranges::find(pressed_buttons_, button) == pressed_buttons_.end()) {
                pressed_buttons_.push_back(button);
            }
        } else {
            std::erase(pressed_buttons_, button);
        }
        if (pointer_focus_) {
            pointer_focus_->on_pointer({.type = pressed ? PointerEvent::press : PointerEvent::release,
                                        .x = px_, .y = py_, .button = button,
                                        .serial = serial, .time = time,
                                        .mods = mods_});
        }
    }

    void Input::pointer_axis(uint32_t axis, float value) {
        axis_[axis] += value;
        has_axis_ = true;
    }

    void Input::pointer_axis120(uint32_t axis, int v120) {
        axis120_[axis] += v120;
        has_axis_ = has_axis120_ = true;
    }

    void Input::pointer_axis_discrete(uint32_t axis, int discrete) {
        axis_discrete_[axis] += discrete;
        has_axis_ = true;
    }

    void Input::pointer_frame() {
        if (pointer_focus_ && (has_axis_ || axis_stop_)) {
            PointerEvent e{.type = PointerEvent::scroll, .x = px_, .y = py_,
                           .mods = mods_, .stop = axis_stop_};
            // Wheel notches become a fixed distance; touchpad motion is already in surface pixels.
            constexpr float notch_px = 48;
            const int v120_y = has_axis120_ ? axis120_[0] : axis_discrete_[0] * 120;
            const int v120_x = has_axis120_ ? axis120_[1] : axis_discrete_[1] * 120;
            e.wheel = axis_source_ == WL_POINTER_AXIS_SOURCE_WHEEL && (v120_y || v120_x);
            e.dx = e.wheel ? v120_x / 120.f * notch_px : axis_[1];
            e.dy = e.wheel ? v120_y / 120.f * notch_px : axis_[0];
            pointer_focus_->on_pointer(e);
        }
        axis_[0] = axis_[1] = 0;
        axis120_[0] = axis120_[1] = 0;
        axis_discrete_[0] = axis_discrete_[1] = 0;
        axis_source_ = 0;
        axis_stop_ = has_axis_ = has_axis120_ = false;
    }

    void Input::touch_down(uint32_t serial, uint32_t time, wl_surface *surface, int32_t id,
                           float x, float y) {
        SurfaceSink *focus = sink(surface);
        if (focus == nullptr) {
            return;
        }
        const uint32_t point = static_cast<uint32_t>(id);
        touch_points_[point] = TouchPoint{focus, x, y, time};
        focus->on_touch(TouchEvent{.type = TouchEvent::down, .id = point, .x = x, .y = y,
                                   .serial = serial, .time = time});
    }

    void Input::touch_motion(uint32_t time, int32_t id, float x, float y) {
        const uint32_t point = static_cast<uint32_t>(id);
        const auto it = touch_points_.find(point);
        if (it == touch_points_.end()) {
            return;
        }
        TouchPoint &state = it->second;
        state.x = x, state.y = y, state.time = time;
        if (state.focus != nullptr) {
            state.focus->on_touch(TouchEvent{.type = TouchEvent::move, .id = point, .x = x,
                                             .y = y, .time = time});
        }
    }

    void Input::touch_up(uint32_t serial, uint32_t time, int32_t id) {
        const uint32_t point = static_cast<uint32_t>(id);
        const auto it = touch_points_.find(point);
        if (it == touch_points_.end()) {
            return;
        }
        const TouchPoint state = it->second;
        touch_points_.erase(it);
        if (state.focus != nullptr) {
            state.focus->on_touch(TouchEvent{.type = TouchEvent::up, .id = point, .x = state.x,
                                             .y = state.y, .serial = serial, .time = time});
        }
    }

    void Input::touch_cancel() {
        std::vector<std::pair<SurfaceSink *, TouchEvent>> pending;
        pending.reserve(touch_points_.size());
        for (const auto &[id, state] : touch_points_) {
            TouchEvent event{.type = TouchEvent::cancel, .id = id, .x = state.x, .y = state.y,
                             .time = state.time};
            pending.emplace_back(state.focus, event);
        }
        touch_points_.clear();
        for (const auto &[focus, event] : pending) {
            if (focus != nullptr) {
                focus->on_touch(event);
            }
        }
    }

    void Input::tablet_added(zwp_tablet_v2 *tablet) {
        if (tablet == nullptr) {
            return;
        }
        if (tablets_.try_emplace(tablet, true).second) {
            zwp_tablet_v2_add_listener(tablet, &tablet_listener, this);
        }
    }

    void Input::tablet_removed(zwp_tablet_v2 *tablet) {
        const auto it = tablets_.find(tablet);
        if (it == tablets_.end()) {
            return;
        }
        tablets_.erase(it);
        zwp_tablet_v2_destroy(tablet);
    }

    void Input::tablet_tool_added(zwp_tablet_tool_v2 *tool) {
        if (tool == nullptr) {
            return;
        }
        TabletTool state;
        state.id = next_tablet_tool_id_++;
        if (tablet_tools_.try_emplace(tool, state).second) {
            zwp_tablet_tool_v2_add_listener(tool, &tablet_tool_listener, this);
        }
    }

    void Input::tablet_tool_removed(zwp_tablet_tool_v2 *tool) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        if (it->second.focus != nullptr) {
            TabletEvent event;
            event.type = TabletEvent::Type::proximity_out;
            queue_tablet(tool, event, it->second.focus);
            it->second.focus = nullptr;
        }
        const uint32_t time = it->second.last_time;
        flush_tablet(tool, time);
        tablet_tools_.erase(it);
        zwp_tablet_tool_v2_destroy(tool);
    }

    void Input::tablet_tool_type(zwp_tablet_tool_v2 *tool, uint32_t type) {
        const auto it = tablet_tools_.find(tool);
        if (it != tablet_tools_.end()) {
            it->second.type = type;
        }
    }

    void Input::tablet_tool_proximity_in(zwp_tablet_tool_v2 *tool,
                                         uint32_t serial,
                                         wl_surface *surface) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        SurfaceSink *next = sink(surface);
        if (it->second.focus != nullptr && it->second.focus != next) {
            TabletEvent event;
            event.type = TabletEvent::Type::proximity_out;
            queue_tablet(tool, event, it->second.focus);
        }
        it->second.focus = next;
        if (next != nullptr) {
            TabletEvent event;
            event.type = TabletEvent::Type::proximity_in;
            event.serial = serial;
            queue_tablet(tool, event, next);
        }
    }

    void Input::tablet_tool_proximity_out(zwp_tablet_tool_v2 *tool) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        if (it->second.focus != nullptr) {
            TabletEvent event;
            event.type = TabletEvent::Type::proximity_out;
            queue_tablet(tool, event, it->second.focus);
        }
        it->second.focus = nullptr;
    }

    void Input::tablet_tool_down(zwp_tablet_tool_v2 *tool, uint32_t serial) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::down;
        event.serial = serial;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_up(zwp_tablet_tool_v2 *tool) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::up;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_motion(zwp_tablet_tool_v2 *tool, float x, float y) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        it->second.x = x;
        it->second.y = y;
        TabletEvent event;
        event.type = TabletEvent::Type::motion;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_pressure(zwp_tablet_tool_v2 *tool,
                                     uint32_t pressure) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::pressure;
        event.pressure = static_cast<float>(pressure) / 65535.0f;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_distance(zwp_tablet_tool_v2 *tool,
                                     uint32_t distance) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::distance;
        event.distance = static_cast<float>(distance) / 65535.0f;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_tilt(zwp_tablet_tool_v2 *tool, float x, float y) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::tilt;
        event.tilt_x = x;
        event.tilt_y = y;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_rotation(zwp_tablet_tool_v2 *tool, float degrees) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::rotation;
        event.rotation = degrees;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_slider(zwp_tablet_tool_v2 *tool, int32_t position) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::slider;
        event.slider = static_cast<float>(position) / 65535.0f;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_wheel(zwp_tablet_tool_v2 *tool, float degrees,
                                  int32_t clicks) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::wheel;
        event.wheel_degrees = degrees;
        event.wheel_clicks = clicks;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_button(zwp_tablet_tool_v2 *tool, uint32_t serial,
                                   uint32_t button, bool pressed) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        TabletEvent event;
        event.type = TabletEvent::Type::button;
        event.serial = serial;
        event.button = button;
        event.pressed = pressed;
        queue_tablet(tool, event, it->second.focus);
    }

    void Input::tablet_tool_frame(zwp_tablet_tool_v2 *tool, uint32_t time) {
        flush_tablet(tool, time);
    }

    void Input::queue_tablet(zwp_tablet_tool_v2 *tool, TabletEvent event,
                             SurfaceSink *focus) {
        if (focus == nullptr) {
            return;
        }
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        event.tool = it->second.id;
        event.tool_type = it->second.type;
        event.x = it->second.x;
        event.y = it->second.y;
        it->second.pending.push_back(TabletTool::Pending{focus, event});
    }

    void Input::flush_tablet(zwp_tablet_tool_v2 *tool, uint32_t time) {
        const auto it = tablet_tools_.find(tool);
        if (it == tablet_tools_.end()) {
            return;
        }
        it->second.last_time = time;
        std::vector<TabletTool::Pending> pending =
            std::move(it->second.pending);
        it->second.pending.clear();
        for (auto &entry : pending) {
            entry.event.time = time;
            if (entry.focus != nullptr) {
                entry.focus->on_tablet(entry.event);
            }
        }
    }

    void Input::tablet_pad_added(zwp_tablet_pad_v2 *pad) {
        if (pad == nullptr) {
            return;
        }
        TabletPadState state;
        state.id = next_tablet_pad_id_++;
        if (tablet_pads_.try_emplace(pad, state).second) {
            zwp_tablet_pad_v2_add_listener(pad, &tablet_pad_listener, this);
        }
    }

    void Input::tablet_pad_removed(zwp_tablet_pad_v2 *pad) {
        const auto pad_it = tablet_pads_.find(pad);
        if (pad_it == tablet_pads_.end()) {
            return;
        }
        for (auto it = tablet_pad_rings_.begin(); it != tablet_pad_rings_.end();) {
            const auto group = tablet_pad_groups_.find(it->second.group);
            if (group != tablet_pad_groups_.end() &&
                group->second.pad == pad) {
                zwp_tablet_pad_ring_v2_destroy(it->first);
                it = tablet_pad_rings_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = tablet_pad_strips_.begin();
             it != tablet_pad_strips_.end();) {
            const auto group = tablet_pad_groups_.find(it->second.group);
            if (group != tablet_pad_groups_.end() &&
                group->second.pad == pad) {
                zwp_tablet_pad_strip_v2_destroy(it->first);
                it = tablet_pad_strips_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = tablet_pad_dials_.begin();
             it != tablet_pad_dials_.end();) {
            const auto group = tablet_pad_groups_.find(it->second.group);
            if (group != tablet_pad_groups_.end() &&
                group->second.pad == pad) {
                zwp_tablet_pad_dial_v2_destroy(it->first);
                it = tablet_pad_dials_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = tablet_pad_groups_.begin();
             it != tablet_pad_groups_.end();) {
            if (it->second.pad == pad) {
                zwp_tablet_pad_group_v2_destroy(it->first);
                it = tablet_pad_groups_.erase(it);
            } else {
                ++it;
            }
        }
        tablet_pads_.erase(pad_it);
        zwp_tablet_pad_v2_destroy(pad);
    }

    void Input::tablet_pad_group(zwp_tablet_pad_v2 *pad,
                                 zwp_tablet_pad_group_v2 *group) {
        if (group == nullptr) {
            return;
        }
        const auto pad_it = tablet_pads_.find(pad);
        if (pad_it == tablet_pads_.end()) {
            zwp_tablet_pad_group_v2_destroy(group);
            return;
        }
        TabletPadGroupState state;
        state.pad = pad;
        state.index = pad_it->second.next_group++;
        if (tablet_pad_groups_.try_emplace(group, state).second) {
            zwp_tablet_pad_group_v2_add_listener(
                group, &tablet_pad_group_listener, this);
        }
    }

    void Input::tablet_pad_button(zwp_tablet_pad_v2 *pad, uint32_t time,
                                  uint32_t button, bool pressed) {
        if (tablet_pads_.find(pad) == tablet_pads_.end()) {
            return;
        }
        uint32_t group_index = 0;
        uint32_t mode = 0;
        for (const auto &[proxy, group] : tablet_pad_groups_) {
            (void)proxy;
            if (group.pad != pad) {
                continue;
            }
            if (std::ranges::find(group.buttons, button) !=
                group.buttons.end()) {
                group_index = group.index;
                mode = group.mode;
                break;
            }
        }
        TabletPadEvent event;
        event.type = TabletPadEvent::Type::button;
        event.group = group_index;
        event.time = time;
        event.button = button;
        event.pressed = pressed;
        event.mode = mode;
        emit_tablet_pad(pad, event);
    }

    void Input::tablet_pad_enter(zwp_tablet_pad_v2 *pad, wl_surface *surface) {
        const auto it = tablet_pads_.find(pad);
        if (it == tablet_pads_.end()) {
            return;
        }
        it->second.surface = surface;
        it->second.focus = sink(surface);
    }

    void Input::tablet_pad_leave(zwp_tablet_pad_v2 *pad, wl_surface *surface) {
        const auto it = tablet_pads_.find(pad);
        if (it == tablet_pads_.end()) {
            return;
        }
        if (it->second.surface == surface || surface == nullptr) {
            it->second.surface = nullptr;
            it->second.focus = nullptr;
        }
    }

    void Input::tablet_pad_group_buttons(zwp_tablet_pad_group_v2 *group,
                                         const wl_array *buttons) {
        const auto it = tablet_pad_groups_.find(group);
        if (it == tablet_pad_groups_.end() || buttons == nullptr ||
            buttons->data == nullptr) {
            return;
        }
        it->second.buttons.clear();
        for (std::size_t offset = 0;
             offset + sizeof(uint32_t) <= buttons->size;
             offset += sizeof(uint32_t)) {
            uint32_t value = 0;
            std::memcpy(&value,
                        static_cast<const char *>(buttons->data) + offset,
                        sizeof(value));
            it->second.buttons.push_back(value);
        }
    }

    void Input::tablet_pad_group_mode_switch(zwp_tablet_pad_group_v2 *group,
                                             uint32_t time, uint32_t serial,
                                             uint32_t mode) {
        const auto it = tablet_pad_groups_.find(group);
        if (it == tablet_pad_groups_.end()) {
            return;
        }
        it->second.mode = mode;
        TabletPadEvent event;
        event.type = TabletPadEvent::Type::mode_switch;
        event.group = it->second.index;
        event.time = time;
        event.serial = serial;
        event.mode = mode;
        emit_tablet_pad(it->second.pad, event);
    }

    void Input::tablet_pad_group_ring(zwp_tablet_pad_group_v2 *group,
                                      zwp_tablet_pad_ring_v2 *ring) {
        if (ring == nullptr) {
            return;
        }
        const auto it = tablet_pad_groups_.find(group);
        if (it == tablet_pad_groups_.end()) {
            zwp_tablet_pad_ring_v2_destroy(ring);
            return;
        }
        TabletPadRingState state;
        state.group = group;
        state.control = it->second.next_ring++;
        if (tablet_pad_rings_.try_emplace(ring, state).second) {
            zwp_tablet_pad_ring_v2_add_listener(
                ring, &tablet_pad_ring_listener, this);
        }
    }

    void Input::tablet_pad_group_strip(zwp_tablet_pad_group_v2 *group,
                                       zwp_tablet_pad_strip_v2 *strip) {
        if (strip == nullptr) {
            return;
        }
        const auto it = tablet_pad_groups_.find(group);
        if (it == tablet_pad_groups_.end()) {
            zwp_tablet_pad_strip_v2_destroy(strip);
            return;
        }
        TabletPadStripState state;
        state.group = group;
        state.control = it->second.next_strip++;
        if (tablet_pad_strips_.try_emplace(strip, state).second) {
            zwp_tablet_pad_strip_v2_add_listener(
                strip, &tablet_pad_strip_listener, this);
        }
    }

    void Input::tablet_pad_group_dial(zwp_tablet_pad_group_v2 *group,
                                      zwp_tablet_pad_dial_v2 *dial) {
        if (dial == nullptr) {
            return;
        }
        const auto it = tablet_pad_groups_.find(group);
        if (it == tablet_pad_groups_.end()) {
            zwp_tablet_pad_dial_v2_destroy(dial);
            return;
        }
        TabletPadDialState state;
        state.group = group;
        state.control = it->second.next_dial++;
        if (tablet_pad_dials_.try_emplace(dial, state).second) {
            zwp_tablet_pad_dial_v2_add_listener(
                dial, &tablet_pad_dial_listener, this);
        }
    }

    void Input::tablet_pad_ring_source(zwp_tablet_pad_ring_v2 *ring,
                                       uint32_t source) {
        const auto it = tablet_pad_rings_.find(ring);
        if (it == tablet_pad_rings_.end()) {
            return;
        }
        it->second.source = source;
        it->second.dirty = true;
    }

    void Input::tablet_pad_ring_angle(zwp_tablet_pad_ring_v2 *ring,
                                      float degrees) {
        const auto it = tablet_pad_rings_.find(ring);
        if (it == tablet_pad_rings_.end()) {
            return;
        }
        it->second.angle = degrees;
        it->second.dirty = true;
    }

    void Input::tablet_pad_ring_stop(zwp_tablet_pad_ring_v2 *ring) {
        const auto it = tablet_pad_rings_.find(ring);
        if (it == tablet_pad_rings_.end()) {
            return;
        }
        it->second.stop = true;
        it->second.dirty = true;
    }

    void Input::tablet_pad_ring_frame(zwp_tablet_pad_ring_v2 *ring,
                                      uint32_t time) {
        const auto it = tablet_pad_rings_.find(ring);
        if (it == tablet_pad_rings_.end()) {
            return;
        }
        const auto group = tablet_pad_groups_.find(it->second.group);
        if (!it->second.dirty || group == tablet_pad_groups_.end()) {
            it->second.dirty = false;
            it->second.stop = false;
            return;
        }
        TabletPadEvent event;
        event.type = TabletPadEvent::Type::ring;
        event.group = group->second.index;
        event.control = it->second.control;
        event.time = time;
        event.mode = group->second.mode;
        event.source = it->second.source;
        event.value = it->second.angle;
        event.stop = it->second.stop;
        emit_tablet_pad(group->second.pad, event);
        it->second.dirty = false;
        it->second.stop = false;
    }

    void Input::tablet_pad_strip_source(zwp_tablet_pad_strip_v2 *strip,
                                        uint32_t source) {
        const auto it = tablet_pad_strips_.find(strip);
        if (it == tablet_pad_strips_.end()) {
            return;
        }
        it->second.source = source;
        it->second.dirty = true;
    }

    void Input::tablet_pad_strip_position(zwp_tablet_pad_strip_v2 *strip,
                                          uint32_t position) {
        const auto it = tablet_pad_strips_.find(strip);
        if (it == tablet_pad_strips_.end()) {
            return;
        }
        it->second.position =
            std::clamp(static_cast<float>(position) / 65535.0f, 0.0f, 1.0f);
        it->second.dirty = true;
    }

    void Input::tablet_pad_strip_stop(zwp_tablet_pad_strip_v2 *strip) {
        const auto it = tablet_pad_strips_.find(strip);
        if (it == tablet_pad_strips_.end()) {
            return;
        }
        it->second.stop = true;
        it->second.dirty = true;
    }

    void Input::tablet_pad_strip_frame(zwp_tablet_pad_strip_v2 *strip,
                                       uint32_t time) {
        const auto it = tablet_pad_strips_.find(strip);
        if (it == tablet_pad_strips_.end()) {
            return;
        }
        const auto group = tablet_pad_groups_.find(it->second.group);
        if (!it->second.dirty || group == tablet_pad_groups_.end()) {
            it->second.dirty = false;
            it->second.stop = false;
            return;
        }
        TabletPadEvent event;
        event.type = TabletPadEvent::Type::strip;
        event.group = group->second.index;
        event.control = it->second.control;
        event.time = time;
        event.mode = group->second.mode;
        event.source = it->second.source;
        event.value = it->second.position;
        event.stop = it->second.stop;
        emit_tablet_pad(group->second.pad, event);
        it->second.dirty = false;
        it->second.stop = false;
    }

    void Input::tablet_pad_dial_delta(zwp_tablet_pad_dial_v2 *dial,
                                      int32_t value120) {
        const auto it = tablet_pad_dials_.find(dial);
        if (it == tablet_pad_dials_.end()) {
            return;
        }
        it->second.value120 += value120;
        it->second.dirty = true;
    }

    void Input::tablet_pad_dial_frame(zwp_tablet_pad_dial_v2 *dial,
                                      uint32_t time) {
        const auto it = tablet_pad_dials_.find(dial);
        if (it == tablet_pad_dials_.end()) {
            return;
        }
        const auto group = tablet_pad_groups_.find(it->second.group);
        if (!it->second.dirty || group == tablet_pad_groups_.end()) {
            it->second.dirty = false;
            it->second.value120 = 0;
            return;
        }
        TabletPadEvent event;
        event.type = TabletPadEvent::Type::dial;
        event.group = group->second.index;
        event.control = it->second.control;
        event.time = time;
        event.mode = group->second.mode;
        event.value120 = it->second.value120;
        emit_tablet_pad(group->second.pad, event);
        it->second.dirty = false;
        it->second.value120 = 0;
    }

    void Input::emit_tablet_pad(zwp_tablet_pad_v2 *pad,
                                TabletPadEvent event) {
        const auto it = tablet_pads_.find(pad);
        if (it == tablet_pads_.end() || it->second.focus == nullptr) {
            return;
        }
        event.pad = it->second.id;
        it->second.focus->on_tablet_pad(event);
    }

    void Input::destroy_tablet_pads() {
        std::vector<zwp_tablet_pad_v2 *> pads;
        pads.reserve(tablet_pads_.size());
        for (const auto &[pad, state] : tablet_pads_) {
            (void)state;
            pads.push_back(pad);
        }
        for (zwp_tablet_pad_v2 *pad : pads) {
            tablet_pad_removed(pad);
        }
    }

    void Input::keymap(int fd, uint32_t size) {
        void *map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);
        if (map == MAP_FAILED) {
            return;
        }
        xkb_keymap *km = xkb_keymap_new_from_string(xkb_, static_cast<const char *>(map), XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
        munmap(map, size);
        if (!km) {
            return;
        }
        xkb_state_unref(state_);
        xkb_keymap_unref(keymap_);
        keymap_ = km;
        state_ = xkb_state_new(km);
    }

    void Input::key_enter(wl_surface *s, uint32_t serial) {
        key_focus_ = sink(s);
        serial_ = serial;
        if (key_focus_) {
            key_focus_->on_keyboard_focus(true);
        }
    }

    void Input::key_leave() {
        stop_repeat();
        if (key_focus_) {
            key_focus_->on_keyboard_focus(false);
        }
        key_focus_ = nullptr;
    }

    void Input::key(uint32_t serial, uint32_t key, bool pressed) {
        serial_ = serial;
        if (!state_) {
            return;
        }
        emit_key(key, pressed, false);
        if (pressed && key_focus_ && xkb_keymap_key_repeats(keymap_, key + 8) && repeat_rate_ > 0) {
            stop_repeat();
            repeat_key_ = key;
            repeat_timer_ = display_.loop.after(std::chrono::milliseconds(repeat_delay_), [this] {
                repeat_tick();
            });
        } else if (!pressed && key == repeat_key_) {
            stop_repeat();
        }
    }

    void Input::emit_key(uint32_t key, bool pressed, bool repeat) {
        if (!key_focus_) {
            return;
        }
        KeyEvent e{.keysym = xkb_state_key_get_one_sym(state_, key + 8), .mods = mods_, .pressed = pressed, .repeat = repeat, .serial = serial_};
        if (pressed) {
            std::array<char, 32> buf;
            int n = xkb_state_key_get_utf8(state_, key + 8, buf.data(), buf.size());
            if (n > 0 && !(n == 1 && (static_cast<unsigned char>(buf[0]) < 0x20 || buf[0] == 0x7f))) {
                e.text.assign(buf.data(), static_cast<size_t>(n));
            }
        }
        key_focus_->on_key(e);
    }

    void Input::repeat_tick() {
        repeat_timer_ = 0;
        if (!key_focus_ || !repeat_key_ || repeat_rate_ <= 0) {
            stop_repeat();
            return;
        }
        emit_key(repeat_key_, true, true);
        if (!key_focus_ || !repeat_key_ || repeat_rate_ <= 0) {
            stop_repeat();
            return;
        }
        repeat_timer_ = display_.loop.after(std::chrono::milliseconds(std::max(1, 1000 / repeat_rate_)), [this] {
            repeat_tick();
        });
    }

    void Input::stop_repeat() {
        if (repeat_timer_) {
            display_.loop.cancel(repeat_timer_);
        }
        repeat_timer_ = 0;
        repeat_key_ = 0;
    }

    void Input::modifiers(uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group) {
        if (!state_) {
            return;
        }
        xkb_state_update_mask(state_, depressed, latched, locked, 0, 0, group);
        auto on = [&](const char *name) {
            return xkb_state_mod_name_is_active(state_, name, XKB_STATE_MODS_EFFECTIVE) > 0;
        };
        mods_ = (on(XKB_MOD_NAME_SHIFT) ? mod_shift : 0) | (on(XKB_MOD_NAME_CTRL) ? mod_ctrl : 0) | (on(XKB_MOD_NAME_ALT) ? mod_alt : 0) | (on(XKB_MOD_NAME_LOGO) ? mod_super : 0);
    }

} // namespace libliui::wl
