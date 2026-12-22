#pragma once

// libliui interaction law layer (experimental, header-only C++26).
//
// This layer owns interaction semantics, not form: stable ids, pointer
// hover/press/release/click/drag, focus and focus-visible, Tab/Shift+Tab and
// roving-focus navigation, Enter/Space activation, default/cancel actions,
// and focus traps for modal or overlay scopes. It does not draw, measure, lay
// out or style anything; the caller draws with the public UI primitives and
// decides what each control looks like.
//
// It is optional and caller-owned. There is no global state, no widget tree,
// no retained widgets and no World/LAP dependency. The caller owns the
// context, the widget values (checked, selected, text, ...), and the meaning
// of ids. State that must be published to World or AT-SPI is projected by the
// application through the existing projections, using the same ids when it
// wants stable identity.
//
// Frame protocol (immediate mode):
//   1. Collect the pointer and key events since the last frame.
//   2. context.begin_frame({pointer_events, key_events});
//   3. For each interactive target draw it and call context.interact(id, rect,
//      flags, scope), using the returned InteractionState for hover/pressed/
//      focused/focus_visible styling.
//   4. context.end_frame().
//
// A press is claimed by the first interact() call whose rect contains it, so
// register targets front-to-back: overlays before content, children before
// parents. Focus traversal follows registration order (normally visual
// order). Ids are expected to be unique within a frame; ids must be non-zero.
// Targets that are hidden or should not respond should not call interact().
//
// Keyboard law: Tab/Shift+Tab move focus among focus stops; Enter/Space
// activate a focused activatable target; Enter falls back to the default
// action when the focused target is not activatable; Escape activates the
// cancel action. Arrow/Home/End keys move inside a roving scope. Keys with
// Ctrl/Alt/Super are ignored. The layer only sees the key events passed to
// begin_frame(): when a focused control needs those keys itself (for example a
// multiline text editor), the application filters them out of the frame
// input. Text input and IME remain outside this layer.
//
// Scopes: open_scope() declares a modal, overlay or roving group; interact()
// tags each target with its scope id. focus_trap confines keyboard traversal
// and keyboard activation to that scope (and its active descendants); on open
// focus enters the scope and on close the previous focus is restored.
// block_pointer makes lower scopes inert to the pointer. roving makes the
// scope one Tab stop and uses arrows/Home/End inside it. Scope ids and target
// ids are in the same id space only by convention; they may overlap.
//
// This is a semantic layer, not a complete input stack: wheel/scroll, touch,
// tablet, drag-and-drop, clipboard and text editing are owned by the caller
// or by the dedicated public controllers.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/canvas.hpp"
#include "libliui/core/input.hpp"

namespace libliui::ui {

using InteractionId = std::uint64_t;

// Per-target interaction flags. A target that is not focusable can still
// receive pointer interaction; only focusable targets become focus stops.
// activatable enables Enter/Space (or a queued request_activate) for the
// target. disabled makes the target ignore pointer and keyboard interaction
// completely (do not register it as a focus stop).
enum class InteractionFlags : std::uint32_t {
    none = 0,
    focusable = 1u << 0,
    activatable = 1u << 1,
    disabled = 1u << 2,
};

inline constexpr InteractionFlags operator|(InteractionFlags left,
                                            InteractionFlags right) noexcept {
    return static_cast<InteractionFlags>(
        static_cast<std::uint32_t>(left) |
        static_cast<std::uint32_t>(right));
}

inline constexpr InteractionFlags operator&(InteractionFlags left,
                                            InteractionFlags right) noexcept {
    return static_cast<InteractionFlags>(
        static_cast<std::uint32_t>(left) &
        static_cast<std::uint32_t>(right));
}

inline constexpr bool has_flag(InteractionFlags flags,
                               InteractionFlags bit) noexcept {
    return (static_cast<std::uint32_t>(flags) &
            static_cast<std::uint32_t>(bit)) != 0;
}

// Scope flags. modal = focus_trap | block_pointer. A plain focus_trap scope
// (for example a non-modal popover that wants keyboard focus) does not stop
// pointer interaction in lower scopes. roving scopes are single Tab stops.
enum class InteractionScopeFlags : std::uint32_t {
    none = 0,
    focus_trap = 1u << 0,
    block_pointer = 1u << 1,
    roving = 1u << 2,
    modal = (1u << 0) | (1u << 1),
};

inline constexpr InteractionScopeFlags operator|(
    InteractionScopeFlags left, InteractionScopeFlags right) noexcept {
    return static_cast<InteractionScopeFlags>(
        static_cast<std::uint32_t>(left) |
        static_cast<std::uint32_t>(right));
}

inline constexpr InteractionScopeFlags operator&(
    InteractionScopeFlags left, InteractionScopeFlags right) noexcept {
    return static_cast<InteractionScopeFlags>(
        static_cast<std::uint32_t>(left) &
        static_cast<std::uint32_t>(right));
}

inline constexpr bool has_flag(InteractionScopeFlags flags,
                               InteractionScopeFlags bit) noexcept {
    return (static_cast<std::uint32_t>(flags) &
            static_cast<std::uint32_t>(bit)) != 0;
}

// Events since the previous frame, borrowed for the begin_frame() call only.
// The context copies what it needs. pointer_events may contain enter/leave,
// move, press, release and scroll events; key_events should contain the key
// events the application wants this layer to interpret.
struct InteractionInput {
    std::span<const core::PointerEvent> pointer_events{};
    std::span<const core::KeyEvent> key_events{};
};

// Per-target result for one frame. A keyboard activation synthesizes
// pressed/released/clicked (with click_count >= 1) so applications can handle
// pointer and keyboard activation through the same path.
struct InteractionState {
    bool hovered = false;
    bool pressed = false;      // left press landed on this target this frame
    bool held = false;         // left button still down after pressing it
    bool released = false;     // left button released this frame after pressing
    bool clicked = false;      // released over it, or activated by keyboard
    bool double_clicked = false;
    bool right_clicked = false;
    bool dragged = false;      // press-to-release travel exceeded the threshold
    bool focused = false;
    bool focus_visible = false; // focused and focus should be drawn
    std::uint32_t click_count = 0;
    std::uint32_t mods = 0;    // modifiers of the press / activation
    float press_x = 0.0f;      // press position, or the current pointer
    float press_y = 0.0f;
    float drag_x = 0.0f;       // release position, or the current pointer
    float drag_y = 0.0f;
};

class InteractionContext {
public:
    InteractionContext() = default;

    // Starts a frame with the events collected since the previous frame.
    // Pointer state (position/down/active target) persists across frames; the
    // per-frame target list and pointer action queue are reset. Keyboard
    // navigation uses the focus stops registered in the previous frame.
    void begin_frame(const InteractionInput &input) {
        stops_.clear();
        registered_.clear();
        actions_.clear();

        for (const core::PointerEvent &event : input.pointer_events) {
            switch (event.type) {
            case core::PointerEventType::enter:
                pointer_inside_ = true;
                pointer_x_ = event.x;
                pointer_y_ = event.y;
                break;
            case core::PointerEventType::leave:
                pointer_inside_ = false;
                break;
            case core::PointerEventType::move:
                pointer_inside_ = true;
                pointer_x_ = event.x;
                pointer_y_ = event.y;
                break;
            case core::PointerEventType::scroll:
                pointer_x_ = event.x;
                pointer_y_ = event.y;
                break;
            case core::PointerEventType::press:
                pointer_inside_ = true;
                pointer_x_ = event.x;
                pointer_y_ = event.y;
                if (event.button == core::PointerButton::left) {
                    pointer_down_ = true;
                    PointerAction action;
                    action.kind = ActionKind::press_left;
                    action.x = event.x;
                    action.y = event.y;
                    action.mods = event.mods;
                    action.click_count = event.click_count;
                    action.double_click =
                        event.double_click || event.click_count >= 2;
                    actions_.push_back(action);
                } else if (event.button == core::PointerButton::right) {
                    PointerAction action;
                    action.kind = ActionKind::press_right;
                    action.x = event.x;
                    action.y = event.y;
                    action.mods = event.mods;
                    actions_.push_back(action);
                }
                break;
            case core::PointerEventType::release:
                pointer_x_ = event.x;
                pointer_y_ = event.y;
                if (event.button == core::PointerButton::left) {
                    pointer_down_ = false;
                    PointerAction action;
                    action.kind = ActionKind::release_left;
                    action.x = event.x;
                    action.y = event.y;
                    action.cancelled = event.cancelled;
                    actions_.push_back(action);
                }
                break;
            case core::PointerEventType::relative_motion:
                break;
            }
        }

        for (const core::KeyEvent &key : input.key_events) {
            if (!key.pressed) {
                continue;
            }
            const bool repeat_activation =
                key.repeat &&
                (key.keysym == XKB_KEY_Return ||
                 key.keysym == XKB_KEY_KP_Enter ||
                 key.keysym == XKB_KEY_space ||
                 key.keysym == XKB_KEY_Escape);
            if (repeat_activation) {
                continue;
            }
            handle_key(key.keysym, key.mods);
        }
    }

    // Registers (or re-registers for the current frame) one interactive target.
    // The first target that contains a press claims it; call targets front to
    // back. Pass scope = 0 for base-layer content. scope must have been opened
    // with open_scope(); an unknown scope is treated as base layer.
    [[nodiscard]] InteractionState interact(
        InteractionId id, const core::Rect &rect,
        InteractionFlags flags = InteractionFlags::none,
        InteractionId scope = 0) {
        InteractionState state;
        state.press_x = pointer_x_;
        state.press_y = pointer_y_;
        state.drag_x = pointer_x_;
        state.drag_y = pointer_y_;
        if (id == 0) {
            return state;
        }
        if (has_flag(flags, InteractionFlags::disabled)) {
            return state;
        }

        InteractionId effective_scope = scope;
        if (effective_scope != 0 && find_scope(effective_scope) == nullptr) {
            effective_scope = 0;
        }
        registered_.push_back(id);

        const bool rect_valid = valid_rect(rect);
        const bool focusable =
            has_flag(flags, InteractionFlags::focusable) && rect_valid;
        const bool activatable =
            has_flag(flags, InteractionFlags::activatable);
        const InteractionId focus_gate =
            top_scope(InteractionScopeFlags::focus_trap);
        const bool focus_allowed =
            scope_is_within(effective_scope, focus_gate);
        const InteractionId pointer_gate =
            top_scope(InteractionScopeFlags::block_pointer);
        const bool pointer_allowed =
            scope_is_within(effective_scope, pointer_gate);

        if (focusable) {
            bool already_registered = false;
            for (const FocusStop &stop : stops_) {
                if (stop.id == id) {
                    already_registered = true;
                    break;
                }
            }
            if (!already_registered) {
                stops_.push_back(
                    FocusStop{id, effective_scope, activatable});
            }
            if (pending_focus_scope_ != 0 &&
                scope_is_within(effective_scope,
                                pending_focus_scope_)) {
                if (!focus_within_scope(pending_focus_scope_)) {
                    focus_ = id;
                }
                pending_focus_scope_ = 0;
            }
        }

        const bool over =
            rect_valid && contains(rect, pointer_x_, pointer_y_);
        state.hovered = pointer_inside_ && pointer_allowed && over &&
                        (active_ == 0 || active_ == id);

        for (PointerAction &action : actions_) {
            if (action.consumed) {
                continue;
            }
            if (action.kind == ActionKind::press_right) {
                if (!pointer_allowed || !rect_valid ||
                    !contains(rect, action.x, action.y)) {
                    continue;
                }
                action.consumed = true;
                state.right_clicked = true;
                continue;
            }
            if (action.kind == ActionKind::press_left) {
                if (!pointer_allowed || !rect_valid ||
                    !contains(rect, action.x, action.y)) {
                    continue;
                }
                action.consumed = true;
                state.pressed = true;
                state.mods = action.mods;
                state.press_x = action.x;
                state.press_y = action.y;
                state.click_count =
                    action.click_count > 0 ? action.click_count : 1;
                state.double_clicked =
                    action.double_click || state.click_count >= 2;
                active_ = id;
                press_x_ = action.x;
                press_y_ = action.y;
                press_dragged_ = false;
                press_mods_ = action.mods;
                press_click_count_ = state.click_count;
                press_double_click_ = state.double_clicked;
                if (focusable && focus_allowed) {
                    focus_ = id;
                    focus_visible_ = false;
                }
                continue;
            }
            // release_left: only the active target receives the release.
            if (action.kind == ActionKind::release_left && active_ == id) {
                action.consumed = true;
                state.released = true;
                state.drag_x = action.x;
                state.drag_y = action.y;
                const float dx = action.x - press_x_;
                const float dy = action.y - press_y_;
                if (!press_dragged_ &&
                    dx * dx + dy * dy >
                        drag_threshold * drag_threshold) {
                    press_dragged_ = true;
                }
                state.dragged = press_dragged_;
                const bool released_over =
                    pointer_allowed && rect_valid &&
                    contains(rect, action.x, action.y);
                state.clicked = released_over && !press_dragged_ &&
                                !action.cancelled;
                state.mods = press_mods_;
                if (state.clicked) {
                    state.click_count = press_click_count_;
                    state.double_clicked = press_double_click_;
                }
                active_ = 0;
                press_dragged_ = false;
            }
        }

        state.held = active_ == id && pointer_down_;
        if (active_ == id && press_dragged_) {
            state.dragged = true;
        }

        if (activatable && focus_allowed) {
            std::uint32_t activations = 0;
            for (auto it = pending_activations_.begin();
                 it != pending_activations_.end();) {
                if (*it == id) {
                    ++activations;
                    it = pending_activations_.erase(it);
                } else {
                    ++it;
                }
            }
            if (activations > 0) {
                state.pressed = true;
                state.released = true;
                state.clicked = true;
                state.click_count = activations;
                state.mods = 0;
                if (focus_ == id) {
                    focus_visible_ = true;
                }
            }
        }

        state.focused = focus_ == id && focus_allowed;
        state.focus_visible = state.focused && focus_visible_;
        return state;
    }

    // Finishes the frame: validates focus against the targets registered this
    // frame, moves focus into an open focus-trap scope when needed, remembers
    // roving focus, drops unconsumed activations and saves the focus stops for
    // next frame's keyboard traversal.
    void end_frame() {
        const InteractionId gate =
            top_scope(InteractionScopeFlags::focus_trap);
        bool focus_valid = false;
        InteractionId first_in_gate = 0;
        for (const FocusStop &stop : stops_) {
            if (!scope_is_within(stop.scope, gate)) {
                continue;
            }
            if (first_in_gate == 0) {
                first_in_gate = stop.id;
            }
            if (stop.id == focus_) {
                focus_valid = true;
            }
        }
        if (gate != 0) {
            if (!focus_valid) {
                focus_ = first_in_gate;
                if (focus_ == 0) {
                    focus_visible_ = false;
                }
            }
        } else if (focus_ != 0) {
            bool exists = false;
            for (const FocusStop &stop : stops_) {
                if (stop.id == focus_) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                focus_ = 0;
                focus_visible_ = false;
            }
        }
        if (focus_ == 0) {
            focus_visible_ = false;
        }

        if (focus_ != 0) {
            for (const FocusStop &stop : stops_) {
                if (stop.id != focus_) {
                    continue;
                }
                const InteractionId group = roving_group_of(stop.scope);
                if (group != 0) {
                    roving_memory_[group] = focus_;
                }
                break;
            }
        }

        bool active_registered = false;
        for (const InteractionId registered : registered_) {
            if (registered == active_) {
                active_registered = true;
                break;
            }
        }
        if (active_ != 0 && (!active_registered || !pointer_down_)) {
            active_ = 0;
            press_dragged_ = false;
        }
        pending_activations_.clear();
        last_stops_ = stops_;
    }

    // Programmatic focus. The next interact() for id reports focused; if id is
    // not registered in the frame the focus is cleared at end_frame(). Focus
    // visibility defaults to false (mouse/programmatic focus); pass true when
    // moving focus from the keyboard.
    void request_focus(InteractionId id, bool visible = false) {
        focus_ = id;
        focus_visible_ = id != 0 && visible;
        pending_focus_scope_ = 0;
    }

    void clear_focus() noexcept {
        focus_ = 0;
        focus_visible_ = false;
        pending_focus_scope_ = 0;
    }

    [[nodiscard]] InteractionId focus() const noexcept { return focus_; }
    [[nodiscard]] bool focus_visible() const noexcept {
        return focus_visible_;
    }

    // Dialog-style actions. Enter activates the default action when the
    // focused target is not activatable; Escape activates the cancel action.
    // Set to 0 to clear. The target ids must be activatable and inside the
    // active focus scope to consume the keyboard activation.
    void set_default_action(InteractionId id) noexcept { default_action_ = id; }
    void set_cancel_action(InteractionId id) noexcept { cancel_action_ = id; }
    [[nodiscard]] InteractionId default_action() const noexcept {
        return default_action_;
    }
    [[nodiscard]] InteractionId cancel_action() const noexcept {
        return cancel_action_;
    }

    // Queues activation (for an accessible action, Agent action or other
    // programmatic path). The target consumes it on its next interact() call
    // if it is activatable and inside the current focus scope. Unconsumed
    // activations are dropped at end_frame().
    void request_activate(InteractionId id) {
        if (id != 0) {
            pending_activations_.push_back(id);
        }
    }

    // Opens a scope. Roving groups, overlays and modals are declared once when
    // they open; targets tag themselves with the scope id on every frame.
    // parent may be 0 or another open scope. Returns false for id 0, a
    // duplicate open scope or an unknown parent. A focus_trap scope saves the
    // current focus and takes focus to its first focusable target.
    [[nodiscard]] bool open_scope(InteractionId id,
                                  InteractionScopeFlags flags,
                                  InteractionId parent = 0) {
        if (id == 0 || find_scope(id) != nullptr) {
            return false;
        }
        if (parent != 0 && find_scope(parent) == nullptr) {
            return false;
        }
        ScopeEntry entry;
        entry.id = id;
        entry.parent = parent;
        entry.flags = flags;
        if (has_flag(flags, InteractionScopeFlags::focus_trap)) {
            entry.saved_focus = focus_;
            entry.saved_focus_visible = focus_visible_;
        }
        scopes_.push_back(entry);
        if (has_flag(flags, InteractionScopeFlags::focus_trap) &&
            !focus_within_scope(id)) {
            pending_focus_scope_ = id;
        }
        return true;
    }

    // Closes a scope. A scope with active children cannot be closed (close
    // children first). A focus_trap scope restores the focus it saved on open
    // if focus is still inside the closing scope (or there is no focus).
    [[nodiscard]] bool close_scope(InteractionId id) {
        auto it = scopes_.begin();
        for (; it != scopes_.end(); ++it) {
            if (it->id == id) {
                break;
            }
        }
        if (it == scopes_.end()) {
            return false;
        }
        for (const ScopeEntry &scope : scopes_) {
            if (scope.parent == id) {
                return false;
            }
        }
        const ScopeEntry closing = *it;
        if (has_flag(closing.flags, InteractionScopeFlags::focus_trap) &&
            (focus_ == 0 || focus_within_scope(id))) {
            focus_ = closing.saved_focus;
            focus_visible_ =
                focus_ != 0 && closing.saved_focus_visible;
        }
        if (has_flag(closing.flags, InteractionScopeFlags::roving)) {
            roving_memory_.erase(id);
        }
        if (pending_focus_scope_ == id) {
            pending_focus_scope_ = 0;
        }
        scopes_.erase(it);
        return true;
    }

    [[nodiscard]] bool scope_open(InteractionId id) const noexcept {
        return find_scope(id) != nullptr;
    }

private:
    static constexpr float drag_threshold = 6.0f;

    struct ScopeEntry {
        InteractionId id = 0;
        InteractionId parent = 0;
        InteractionScopeFlags flags = InteractionScopeFlags::none;
        InteractionId saved_focus = 0;
        bool saved_focus_visible = false;
    };

    struct FocusStop {
        InteractionId id = 0;
        InteractionId scope = 0;
        bool activatable = false;
    };

    enum class ActionKind : std::uint8_t {
        press_left,
        release_left,
        press_right,
    };

    struct PointerAction {
        ActionKind kind = ActionKind::press_left;
        float x = 0.0f;
        float y = 0.0f;
        std::uint32_t mods = 0;
        std::uint32_t click_count = 0;
        bool double_click = false;
        bool cancelled = false;
        bool consumed = false;
    };

    [[nodiscard]] static bool valid_rect(const core::Rect &rect) noexcept {
        return std::isfinite(rect.x) && std::isfinite(rect.y) &&
               std::isfinite(rect.width) &&
               std::isfinite(rect.height) && rect.width > 0.0f &&
               rect.height > 0.0f;
    }

    [[nodiscard]] static bool contains(const core::Rect &rect, float x,
                                       float y) noexcept {
        return x >= rect.x && y >= rect.y &&
               x < rect.x + rect.width && y < rect.y + rect.height;
    }

    [[nodiscard]] ScopeEntry *find_scope(InteractionId id) noexcept {
        for (ScopeEntry &scope : scopes_) {
            if (scope.id == id) {
                return &scope;
            }
        }
        return nullptr;
    }

    [[nodiscard]] const ScopeEntry *find_scope(
        InteractionId id) const noexcept {
        for (const ScopeEntry &scope : scopes_) {
            if (scope.id == id) {
                return &scope;
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool scope_is_within(InteractionId scope,
                                       InteractionId ancestor) const noexcept {
        if (ancestor == 0) {
            return true;
        }
        if (scope == 0) {
            return false;
        }
        InteractionId current = scope;
        for (std::size_t steps = 0; steps <= scopes_.size(); ++steps) {
            if (current == ancestor) {
                return true;
            }
            if (current == 0) {
                return false;
            }
            const ScopeEntry *entry = find_scope(current);
            if (entry == nullptr) {
                return false;
            }
            current = entry->parent;
        }
        return false;
    }

    [[nodiscard]] InteractionId top_scope(
        InteractionScopeFlags flag) const noexcept {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            if (has_flag(it->flags, flag)) {
                return it->id;
            }
        }
        return 0;
    }

    [[nodiscard]] InteractionId roving_group_of(
        InteractionId scope) const noexcept {
        InteractionId current = scope;
        for (std::size_t steps = 0; steps <= scopes_.size(); ++steps) {
            if (current == 0) {
                return 0;
            }
            const ScopeEntry *entry = find_scope(current);
            if (entry == nullptr) {
                return 0;
            }
            if (has_flag(entry->flags, InteractionScopeFlags::roving)) {
                return entry->id;
            }
            current = entry->parent;
        }
        return 0;
    }

    [[nodiscard]] bool focus_within_scope(
        InteractionId scope) const noexcept {
        if (focus_ == 0) {
            return false;
        }
        if (scope == 0) {
            return true;
        }
        for (const FocusStop &stop : last_stops_) {
            if (stop.id == focus_) {
                return scope_is_within(stop.scope, scope);
            }
        }
        for (const FocusStop &stop : stops_) {
            if (stop.id == focus_) {
                return scope_is_within(stop.scope, scope);
            }
        }
        return false;
    }

    // Focus stops from the previous frame, restricted to open scopes and the
    // active focus-trap gate.
    [[nodiscard]] std::vector<FocusStop> eligible_stops() const {
        std::vector<FocusStop> result;
        const InteractionId gate =
            top_scope(InteractionScopeFlags::focus_trap);
        result.reserve(last_stops_.size());
        for (const FocusStop &stop : last_stops_) {
            if (stop.id == 0) {
                continue;
            }
            if (stop.scope != 0 &&
                find_scope(stop.scope) == nullptr) {
                continue;
            }
            if (!scope_is_within(stop.scope, gate)) {
                continue;
            }
            result.push_back(stop);
        }
        return result;
    }

    // Tab order: roving groups collapse to one stop (the remembered member,
    // or the first member when it is gone or no longer focusable).
    [[nodiscard]] std::vector<FocusStop> tab_stops() const {
        const std::vector<FocusStop> stops = eligible_stops();
        std::unordered_map<InteractionId, std::vector<InteractionId>> members;
        std::unordered_map<InteractionId, InteractionId> representative;
        for (const FocusStop &stop : stops) {
            const InteractionId group = roving_group_of(stop.scope);
            if (group != 0) {
                members[group].push_back(stop.id);
            }
        }
        for (const auto &[group, ids] : members) {
            InteractionId pick = ids.front();
            const auto remembered = roving_memory_.find(group);
            if (remembered != roving_memory_.end() &&
                std::find(ids.begin(), ids.end(), remembered->second) !=
                    ids.end()) {
                pick = remembered->second;
            }
            representative.emplace(group, pick);
        }
        std::unordered_map<InteractionId, FocusStop> by_id;
        for (const FocusStop &stop : stops) {
            by_id.emplace(stop.id, stop);
        }
        std::vector<FocusStop> result;
        std::vector<InteractionId> emitted_groups;
        for (const FocusStop &stop : stops) {
            const InteractionId group = roving_group_of(stop.scope);
            if (group == 0) {
                result.push_back(stop);
                continue;
            }
            if (std::find(emitted_groups.begin(), emitted_groups.end(),
                          group) != emitted_groups.end()) {
                continue;
            }
            emitted_groups.push_back(group);
            const auto representative_id = representative.find(group);
            const auto chosen = representative_id == representative.end()
                                    ? by_id.find(stop.id)
                                    : by_id.find(representative_id->second);
            if (chosen != by_id.end()) {
                result.push_back(chosen->second);
            }
        }
        return result;
    }

    [[nodiscard]] bool move_focus(bool backward) {
        const std::vector<FocusStop> stops = tab_stops();
        if (stops.empty()) {
            return false;
        }
        std::size_t current = stops.size();
        for (std::size_t i = 0; i < stops.size(); ++i) {
            if (stops[i].id == focus_) {
                current = i;
                break;
            }
        }
        if (current == stops.size() && focus_ != 0) {
            // Focus may be a roving member other than the tab representative;
            // continue from that group's single tab stop.
            for (const FocusStop &entry : eligible_stops()) {
                if (entry.id != focus_) {
                    continue;
                }
                const InteractionId group = roving_group_of(entry.scope);
                if (group != 0) {
                    for (std::size_t i = 0; i < stops.size(); ++i) {
                        if (roving_group_of(stops[i].scope) == group) {
                            current = i;
                            break;
                        }
                    }
                }
                break;
            }
        }
        const std::size_t target =
            current == stops.size()
                ? (backward ? stops.size() - 1 : 0)
                : (current + (backward ? stops.size() - 1 : 1)) %
                      stops.size();
        focus_ = stops[target].id;
        focus_visible_ = true;
        pending_focus_scope_ = 0;
        remember_focus_group();
        return true;
    }

    [[nodiscard]] bool move_roving(std::uint32_t keysym) {
        if (focus_ == 0) {
            return false;
        }
        const FocusStop *current_stop = nullptr;
        for (const FocusStop &stop : last_stops_) {
            if (stop.id == focus_) {
                current_stop = &stop;
                break;
            }
        }
        if (current_stop == nullptr) {
            return false;
        }
        const InteractionId group =
            roving_group_of(current_stop->scope);
        if (group == 0) {
            return false;
        }
        std::vector<InteractionId> members;
        for (const FocusStop &stop : eligible_stops()) {
            if (roving_group_of(stop.scope) == group) {
                members.push_back(stop.id);
            }
        }
        const auto current = std::find(members.begin(), members.end(),
                                       focus_);
        if (current == members.end()) {
            return false;
        }
        const std::size_t index =
            static_cast<std::size_t>(current - members.begin());
        std::size_t target = index;
        switch (keysym) {
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
        case XKB_KEY_Up:
        case XKB_KEY_KP_Up:
            target = (index + members.size() - 1) % members.size();
            break;
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right:
        case XKB_KEY_Down:
        case XKB_KEY_KP_Down:
            target = (index + 1) % members.size();
            break;
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home:
            target = 0;
            break;
        case XKB_KEY_End:
        case XKB_KEY_KP_End:
            target = members.size() - 1;
            break;
        default:
            return false;
        }
        focus_ = members[target];
        focus_visible_ = true;
        pending_focus_scope_ = 0;
        remember_focus_group();
        return true;
    }

    void queue_activation(InteractionId id) {
        if (id != 0) {
            pending_activations_.push_back(id);
        }
    }

    void remember_focus_group() noexcept {
        if (focus_ == 0) {
            return;
        }
        for (const FocusStop &stop : last_stops_) {
            if (stop.id != focus_) {
                continue;
            }
            const InteractionId group = roving_group_of(stop.scope);
            if (group != 0) {
                roving_memory_[group] = focus_;
            }
            return;
        }
    }

    [[nodiscard]] bool focused_target_activatable() const {
        for (const FocusStop &stop : eligible_stops()) {
            if (stop.id == focus_) {
                return stop.activatable;
            }
        }
        return false;
    }

    void handle_key(std::uint32_t keysym, std::uint32_t mods) {
        if ((mods & (core::modifier_ctrl | core::modifier_alt |
                     core::modifier_super)) != 0) {
            return;
        }
        switch (keysym) {
        case XKB_KEY_Tab:
        case XKB_KEY_KP_Tab:
        case XKB_KEY_ISO_Left_Tab: {
            const bool backward =
                keysym == XKB_KEY_ISO_Left_Tab ||
                (mods & core::modifier_shift) != 0;
            (void)move_focus(backward);
            return;
        }
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            if (focused_target_activatable()) {
                queue_activation(focus_);
                focus_visible_ = true;
            } else if (default_action_ != 0) {
                queue_activation(default_action_);
            }
            return;
        case XKB_KEY_space:
            if (focused_target_activatable()) {
                queue_activation(focus_);
                focus_visible_ = true;
            }
            return;
        case XKB_KEY_Escape:
            if (cancel_action_ != 0) {
                queue_activation(cancel_action_);
            }
            return;
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right:
        case XKB_KEY_Up:
        case XKB_KEY_KP_Up:
        case XKB_KEY_Down:
        case XKB_KEY_KP_Down:
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home:
        case XKB_KEY_End:
        case XKB_KEY_KP_End:
            (void)move_roving(keysym);
            return;
        default:
            return;
        }
    }

    std::vector<ScopeEntry> scopes_;
    std::vector<FocusStop> stops_;
    std::vector<FocusStop> last_stops_;
    std::vector<InteractionId> registered_;
    std::vector<PointerAction> actions_;
    std::vector<InteractionId> pending_activations_;

    InteractionId focus_ = 0;
    bool focus_visible_ = false;
    InteractionId pending_focus_scope_ = 0;

    float pointer_x_ = 0.0f;
    float pointer_y_ = 0.0f;
    bool pointer_inside_ = false;
    bool pointer_down_ = false;
    InteractionId active_ = 0;
    float press_x_ = 0.0f;
    float press_y_ = 0.0f;
    bool press_dragged_ = false;
    std::uint32_t press_mods_ = 0;
    std::uint32_t press_click_count_ = 0;
    bool press_double_click_ = false;

    InteractionId default_action_ = 0;
    InteractionId cancel_action_ = 0;
    std::unordered_map<InteractionId, InteractionId> roving_memory_;
};

} // namespace libliui::ui
