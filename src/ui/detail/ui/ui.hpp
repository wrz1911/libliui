// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: namespace cleanup, generic theme integration, application i18n removed.
// See NOTICE.md, docs/PROVENANCE.md and src/ui/detail/LYREN-EXTRACT.md.

#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <flat_map>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ui/motion.hpp"
#include "ui/measure.hpp"
#include "ui/painter.hpp"
#include "ui/accessibility.hpp"
#include "ui/text_edit.hpp"
#include "ui/theme.hpp"
#include "wl/input.hpp"

namespace libliui::ui {

    using Id = uint64_t;

    // Id of a part of a widget (its hover animation, its scrollbar, ...).
    inline Id sub_id(Id id, uint64_t part) {
        uint64_t z = id ^ (part * 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }

    // Layout by cutting rectangles: each cut removes a strip from r and returns it.
    inline Rect cut_left(Rect &r, float w) {
        Rect s{r.x, r.y, std::min(w, r.w), r.h};
        r.x += s.w, r.w -= s.w;
        return s;
    }
    inline Rect cut_right(Rect &r, float w) {
        Rect s{r.right() - std::min(w, r.w), r.y, std::min(w, r.w), r.h};
        r.w -= s.w;
        return s;
    }
    inline Rect cut_top(Rect &r, float h) {
        Rect s{r.x, r.y, r.w, std::min(h, r.h)};
        r.y += s.h, r.h -= s.h;
        return s;
    }
    inline Rect cut_bottom(Rect &r, float h) {
        Rect s{r.x, r.bottom() - std::min(h, r.h), r.w, std::min(h, r.h)};
        r.h -= s.h;
        return s;
    }
    inline Rect center(Rect outer, float w, float h) {
        return {outer.x + (outer.w - w) / 2, outer.y + (outer.h - h) / 2, w, h};
    }
    inline Rect intersect(Rect a, Rect b) {
        float x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y), x1 = std::min(a.right(), b.right()), y1 = std::min(a.bottom(), b.bottom());
        return {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
    }

    struct PointerAction {
        float x, y;
        uint32_t button;
        bool press;
        bool double_click = false; // platform-supplied; Ui also detects left-button double clicks
        uint32_t click_count = 0;  // optional platform-supplied click count; Ui fills it for left clicks (auto-detected capped at 4)
        bool consumed = false;
        uint32_t mods = 0;
    };

    enum class TextScrollType : uint8_t {
        top_left = 0,
        bottom_right = 1,
        top_edge = 2,
        bottom_edge = 3,
        left_edge = 4,
        right_edge = 5,
        anywhere = 6,
    };

    struct TextScroll {
        Id id = 0;
        std::size_t start = 0; // UTF-8 byte offsets into the node text
        std::size_t end = 0;
        TextScrollType type = TextScrollType::anywhere;
        bool to_point = false;
        float x = 0; // target point in window coordinates (to_point)
        float y = 0;
    };

    // Everything that happened since the previous frame, in window geometry coordinates.
    struct FrameInput {
        float x = -1, y = -1;
        bool inside = false; // pointer over the window geometry
        bool left_down = false;
        float pressure = 0; // pen pressure when the source reports it; 0 otherwise
        uint32_t mods = 0;
        std::vector<PointerAction> actions;
        float scroll_x = 0, scroll_y = 0;
        bool wheel = false, scroll_stop = false;
        std::vector<wl::KeyEvent> keys; // raw events; Ui::begin ignores releases
        // Input method: the latest preedit replaces the previous one; commits accumulate.
        std::optional<std::string> preedit;
        int preedit_cursor = -1;
        int preedit_cursor_end = -1;
        std::vector<wl::PreeditHint> preedit_hints;
        uint32_t text_input_action = 0;
        std::string commit;
        uint32_t delete_before = 0, delete_after = 0;
        std::optional<std::string> paste;

        // Keeps pointer state, drops the events.
        void consumed() {
            actions.clear();
            scroll_x = scroll_y = 0;
            wheel = scroll_stop = false;
            keys.clear();
            preedit.reset();
            preedit_cursor_end = -1;
            preedit_hints.clear();
            text_input_action = 0;
            commit.clear();
            delete_before = delete_after = 0;
            paste.reset();
        }
    };

    // Popups sit above the modal so a menu can open inside it; interactive toasts sit above popups.
    enum class Layer : uint8_t {
        base,
        modal,
        popup,
        toast
    };
    enum class ButtonKind : uint8_t {
        primary,
        secondary,
        ghost,
        tonal, // the accent as a tint: the main action where there are many of it, as in a list
        danger // primary, for what cannot be undone
    };

    struct TextBlockOptions {
        int max_lines = 0;
        float line_height = 0.0f;
        Align align = Align::left;
        bool balanced = false;
    };
    struct TextBlockResult {
        int lines = 0;
        bool truncated = false;
    };

    struct Interaction {
        bool hovered = false;
        bool pressed = false;  // left press landed on it this frame
        bool held = false;     // left button still down after pressing it
        bool released = false; // released after pressing it, even outside its bounds
        bool clicked = false;  // released over it
        bool dragged = false;  // maximum press-to-pointer travel exceeded the drag threshold
        bool double_clicked = false;
        uint32_t click_count = 0; // consecutive left clicks ending at this press (auto-detected 1..4)
        bool right_clicked = false;
        float px = 0, py = 0;         // press position, or the pointer when there was no press
        float drag_x = 0, drag_y = 0; // ends at the actual release, even if the pointer has moved on
        uint32_t mods = 0;            // modifiers when the press happened
    };

    // How a pressable surface responds: hot eases in under the pointer; down follows a press held over it on a
    // slightly underdamped spring, so the surface settles back with a small rebound when it is let go.
    struct Feel {
        float hot, down;
    };

    struct MenuItem {
        std::string icon;
        std::string label;
        std::move_only_function<void()> action; // empty + empty label = separator
        bool danger = false;
        bool submenu = false;
        bool checked = false; // a trailing check marks the current choice, so the icon keeps saying what the item is
        bool disabled = false; // focusable in the menu, but cannot be activated
        std::vector<MenuItem> children; // non-empty opens a nested menu
    };

    // Immediate-mode UI: widgets are functions called every frame; per-widget state lives in maps keyed by Id.
    class Ui {
    public:
        Painter &painter() {
            return *p_;
        }
        const Theme &theme() const {
            return *theme_;
        }
        void set_accessibility_enabled(bool enabled) {
            accessibility_enabled_ = enabled;
            if (!enabled) {
                accessible_nodes_.clear();
            }
        }
        bool accessibility_enabled() const {
            return accessibility_enabled_;
        }
        // Marks subsequently recorded accessibility nodes as host-only.
        // Callers toggle this around host-owned surfaces such as a consent
        // panel; the flag is read by the Agent projection filter.
        void set_accessibility_host_only(bool host_only) {
            accessibility_host_only_ = host_only;
        }
        const std::vector<AccessibleNode> &accessibility() const {
            return accessible_nodes_;
        }
        // Optional frame-end observer. It receives the public accessibility
        // snapshot after every end() without callers re-exporting and syncing
        // it manually. The pointer borrows storage owned by this Ui and is only
        // valid for the duration of the callback.
        using AccessibilityObserver = std::function<void(
            const libliui_ui_a11y_node *, std::uint32_t)>;
        void set_accessibility_observer(AccessibilityObserver observer) {
            accessibility_observer_ = std::move(observer);
        }
        void accessibility_node(Id id, Rect rect, AccessibleRole role,
                                std::string_view name, std::string_view value = {},
                                bool checked = false, bool selected = false,
                                bool disabled_override = false);
        // Declares the top-level window node. Subsequent nodes in this frame
        // become its children; AT-SPI exposes role=window and active state.
        void accessibility_window(Id id, Rect rect, std::string_view name,
                                  bool active = true);
        void accessibility_numeric(double current, double minimum, double maximum,
                                   double increment);
        void accessibility_description(std::string_view description);
        void accessibility_help_text(std::string_view help_text);
        void accessibility_text(std::size_t caret, std::size_t anchor);
        struct TextGeometryLine {
            std::string_view text;
            std::size_t start = 0; // byte offset in the node text
            float x = 0, y = 0, height = 0;
            float max_width = 0;
            Align align = Align::left;
            bool truncate = false;
            bool appended_ellipsis = false;
        };
        void accessibility_text_geometry(std::string_view text,
                                         const TextStyle &style,
                                         std::span<const TextGeometryLine> lines,
                                         std::string_view rendered_text = {},
                                         std::span<const std::size_t>
                                             rendered_to_node = {});
        // Widgets drawn until it is set back use t (the stage lit by the cover); returns the theme to restore.
        const Theme &use_theme(const Theme &t) {
            const Theme &old = *theme_;
            theme_ = &t;
            return old;
        }
        using Translator = std::function<std::string(std::string_view)>;
        void set_translator(Translator translator) {
            translator_ = std::move(translator);
        }
        void clear_translator() {
            translator_ = nullptr;
        }
        // Empty translations and translator exceptions fall back to the key.
        std::string translate(std::string_view key) const {
            if (!translator_) {
                return std::string(key);
            }
            try {
                std::string translated = translator_(key);
                if (!translated.empty()) {
                    return translated;
                }
            } catch (...) {
                // A translator failure must not break a frame.
            }
            return std::string(key);
        }
        double now = 0;
        float width = 0, height = 0;
        float toast_bottom = 24; // distance of the toast stack from the bottom edge
        float window_radius = 0; // corner radius of the window, for the modal backdrop

        void begin(Painter &painter, const Theme &theme, float w, float h, double now_s, FrameInput &input);
        // Draws the modal, popups and toasts and finishes the frame.
        void end();
        // After end(): another frame right away (input changed state), a frame paced by max_fps (animation), and
        // the time a frame is due anyway (caret blink, toast expiry).
        bool needs_redraw() const {
            return redraw_;
        }
        bool animating() const {
            return animating_;
        }
        double wake_at() const {
            return wake_;
        }

        Id id(std::string_view s) const;
        Id id(uint64_t n) const;
        // Focus a control directly (app-level initial focus / programmatic focus).
        void focus_id(Id target) {
            focus = target;
            focus_visible_ = false;
            redraw_ = true;
        }
        // Optional text shadow for the multiline editor. Shadow geometry is in
        // window geometry pixels; alpha 0 disables it. Only text_area uses it.
        void set_text_area_shadow(bool enabled, Color color, float offset_x,
                                  float offset_y, float blur) {
            text_area_shadow_enabled_ = enabled;
            text_area_shadow_color_ = color;
            text_area_shadow_offset_x_ = offset_x;
            text_area_shadow_offset_y_ = offset_y;
            text_area_shadow_blur_ = blur;
            redraw_ = true;
        }
        void push_id(Id i) {
            ids_.push_back(i);
        }
        void pop_id() {
            ids_.pop_back();
        }

        void push_clip(Rect r);
        void pop_clip();
        Rect clip() const {
            return clips_.back();
        }

        // Hover and clicks for r. A press goes to the first widget that asks for it, so a nested child must call
        // interact before its parent; parents can draw their hover state with hovering() first.
        // Hover/pointer interactions for r. focusable registers a base-layer
        // focus stop; activatable lets Enter/Space synthesize a click; ring
        // draws the generic focus ring when keyboard focus is visible.
        Interaction interact(Id id, Rect r, bool focusable = false, bool activatable = false,
                             bool ring = true);
        bool hovering(Rect r) const;
        // The pointer is over r, even while a widget is held: for a surface that has to stay put while its buttons are
        // pressed.
        bool pointing(Rect r) const;
        bool is_active(Id id) const {
            return active_ == id;
        }
        // A right press on r, taken ahead of the widget drawn there: for a menu on something a click also works. Call it
        // before that widget.
        bool context_click(Rect r, float *px = nullptr, float *py = nullptr);
        FrameInput &input() {
            return *in_;
        }

        Id focus = 0;          // keyboard focus
        bool disabled = false; // while set, widgets ignore the pointer; the caller draws them dimmed
        // Optional base-layer default/cancel button ids. Enter activates the
        // default only when no focused activatable control or text editor has
        // consumed the key; Escape activates cancel only when no menu/modal
        // handles it. Set while the dialog/actions are visible.
        Id default_button = 0;
        Id cancel_button = 0;
        // Keyboard focus ring visibility: true after keyboard navigation, false
        // after pointer focus. Custom-drawn widgets can style themselves with it.
        bool focus_visible() const {
            return focus_visible_;
        }
        bool focus_visible(Id id) const {
            return focus_visible_ && focus == id;
        }

        // Eased value that follows target over ms (scaled by theme motion). The first call returns target.
        float anim(Id id, float target, float ms = 160, Bezier curve = ease::standard) {
            return animate(id, target, ms, curve, false);
        }
        // Zero-rest eased value (hover, press): avoids storing resting widgets and animates from 0 when activated.
        float anim_zero(Id id, float target, float ms = 160, Bezier curve = ease::standard) {
            return animate(id, target, ms, curve, true);
        }
        // Default transition for render-state changes. Use this for any custom-painted property (opacity,
        // shadow strength, scale, colors) instead of hard switching; the first call takes the target, later
        // target changes interpolate from the current value. theme.motion=0 makes it instant.
        float appearance(Id id, float target, float ms = pace::steady, Bezier curve = ease::standard) {
            return anim(id, target, ms, curve);
        }
        Color appearance_color(Id id, Color target, float ms = pace::steady, Bezier curve = ease::standard) {
            return Color{anim(sub_id(id, 0), target.r, ms, curve), anim(sub_id(id, 1), target.g, ms, curve),
                         anim(sub_id(id, 2), target.b, ms, curve), anim(sub_id(id, 3), target.a, ms, curve)};
        }
        // Position and velocity stay continuous when retargeted. response_ms reaches 99% of a step; bounce (0..1)
        // overshoots a little.
        double spring_d(Id id, double target, float response_ms = 280, float bounce = 0) {
            return follow(id, target, target, response_ms, bounce);
        }
        float spring(Id id, float target, float response_ms = 280, float bounce = 0) {
            return static_cast<float>(spring_d(id, static_cast<double>(target), response_ms, bounce));
        }
        // Seeds the spring at initial on first encounter, then springs towards target.
        float spring_from(Id id, float initial, float target, float response_ms = 280, float bounce = 0) {
            return static_cast<float>(follow(id, initial, target, response_ms, bounce));
        }
        // Zero-rest spring: avoids storing resting widgets and springs from 0 when activated.
        float spring_zero(Id id, float target, float response_ms = 280, float bounce = 0) {
            return static_cast<float>(follow(id, 0, target, response_ms, bounce, true));
        }
        // A spring's value as of its last call, or fallback before the first.
        double spring_value_d(Id id, double fallback) const {
            auto it = springs_.find(id);
            return it == springs_.end() ? fallback : it->second.motion.value;
        }
        float spring_value(Id id, float fallback) const {
            return static_cast<float>(spring_value_d(id, static_cast<double>(fallback)));
        }
        // Hover and press for a widget that interact() just returned it for.
        Feel feel(Id id, const Interaction &it, float hover_ms = 150) {
            return {anim_zero(id, it.hovered ? 1 : 0, hover_ms), static_cast<float>(follow(sub_id(id, 0xd0), 0, it.held && it.hovered ? 1 : 0, 200, 0.28f, true, it.clicked))};
        }
        // Eased 0..1 for a transition that started at the given time.
        float progress(double since, float ms, Bezier curve = ease::emphasized);
        // The arrival of the i-th of several things that appeared at `since`, each setting off a little after the one
        // before it; the same 0..1 serves as their opacity and as how far they have risen into place.
        float cascade(double since, int i, float ms = pace::arrive) {
            return progress(since + 0.018 * std::min(i, 10) * theme_->motion, ms);
        }
        void keep_animating() {
            animating_ = true;
        }
        void redraw() {
            redraw_ = true;
        }
        // Queue activation of an activatable focus stop for the next frame.
        // Used by assistive-technology action requests; begin() moves queued
        // ids into the frame list and matching controls consume them.
        void request_activate(Id id) {
            if (id != 0) {
                requested_activations_.push_back(id);
                redraw_ = true;
            }
        }
        // Queue a normalized [0, 1] value for the next frame. A slider with the
        // matching id consumes it; used by assistive-technology Value requests.
        void request_value(Id id, double value) {
            if (id != 0 && std::isfinite(value)) {
                requested_values_.push_back({id, value});
                redraw_ = true;
            }
        }
        // Queue a text caret/selection update (UTF-8 byte offsets) for the
        // next frame. A text box or text area with the matching id consumes it.
        void request_text_selection(Id id, std::size_t caret, std::size_t anchor) {
            if (id != 0) {
                requested_text_selections_.push_back({id, caret, anchor});
                redraw_ = true;
            }
        }
        // Queue a full text replacement for the next frame. A text box or text
        // area with the matching id consumes it and moves the caret to the end;
        // single-line fields turn tabs/newlines into spaces. Used by Agency
        // set_text actions.
        void request_text(Id id, std::string_view text) {
            if (id != 0) {
                requested_text_sets_.push_back({id, std::string(text)});
                redraw_ = true;
            }
        }
        // Queue an AT-SPI Text scroll request for the next frame. The matching
        // text box or text area applies it after its normal focus scrolling.
        void request_text_scroll(Id id, std::size_t start, std::size_t end,
                                 bool to_point, TextScrollType type,
                                 float x = 0, float y = 0) {
            if (id != 0) {
                if (start > end) {
                    std::swap(start, end);
                }
                requested_text_scrolls_.push_back(
                    TextScroll{id, start, end, type, to_point, x, y});
                redraw_ = true;
            }
        }
        void wake(double at) {
            wake_ = std::min(wake_, at);
        }

        // Results the platform layer applies after the frame. copy and want_paste stay set until the app takes them.
        wl::Cursor cursor = wl::Cursor::arrow;
        wl::TextInputState text_input; // caret in window geometry coordinates
        std::optional<std::string> copy;
        bool want_paste = false;

        // Widgets.
        bool button(Id id, Rect r, std::string_view label, ButtonKind kind = ButtonKind::secondary, std::string_view icon = {}, std::string_view tip = {});
        // The width a button takes to fit its label and icon.
        float button_width(std::string_view label, bool icon = false);
        // Content measurement for layout. Call after begin(); all sizes are logical pixels.
        Size measure_text(std::string_view text, const TextStyle &style);
        Size measure_wrapped_text(std::string_view text, const TextStyle &style, float max_width, float line_height = 0);
        Size measure_button(std::string_view label, bool icon = false, float height = control::large);
        Size measure_chip(std::string_view label, bool icon = false, bool lead = false,
                          float height = control::medium);
        Size measure_icon_button(float icon_size = 18.0f, float height = control::large);
        Size measure_toggle(float height = control::small);
        Size measure_slider(float width = control::large * 4.0f, float height = control::small);
        Size measure_tabs(std::span<const std::string_view> labels, float height = control::large);
        Size measure_segmented(std::span<const std::string_view> labels, float height = control::medium,
                               bool proportional = false);
        Size measure_text_box(std::string_view text, std::string_view placeholder,
                              std::string_view icon = {}, std::string_view shortcut = {},
                              bool secret = false, float height = control::large);
        // Multiline editor content height for an outer field width.
        Size measure_text_area(std::string_view text, float width, bool framed = true);
        // tip names what the button does, for when its icon alone does not.
        bool icon_button(Id id, Rect r, std::string_view icon, float icon_size = 18, bool active = false, std::string_view tip = {});
        // A pill that filters or picks: lit while selected.
        // lead: an icon before the label, such as a service's mark.
        bool chip(Id id, Rect r, std::string_view label, bool selected, std::string_view icon = {}, std::string_view lead = {});
        float chip_width(std::string_view label, bool icon = false, bool lead = false);
        // A line of text that leads somewhere; it underlines under the pointer. r is cut to the text. True when clicked.
        bool link(Id id, Rect r, std::string_view s, const TextStyle &style);
        // A short note beside anchor once the pointer has rested on it. Call it while the widget is hovered.
        // immediate: bypass the hover delay and show at once (e.g. direct click feedback on a cycling toggle).
        void tooltip(Id id, Rect anchor, std::string_view text, bool immediate = false);
        // Returns true when Enter is pressed. shortcut shows a quiet keycap badge at the right while empty and unfocused.
        bool text_box(Id id, Rect r, std::string &text, std::string_view placeholder, std::string_view icon = {}, std::string_view shortcut = {}, bool secret = false);
        // Wrapped multiline editor. Enter never submits. Unframed editors use the parent's padding and focus ring.
        // wrap=false keeps only explicit newlines and lets long lines scroll horizontally.
        void text_area(Id id, Rect r, std::string &text, std::string_view placeholder, bool framed = true, bool wrap = true);
        void invalidate_text_layout();
        // Returns true while the user changes the value (0..1).
        bool slider(Id id, Rect r, float &value, bool accent = true);
        bool tabs(Id id, Rect r, std::span<const std::string_view> labels, int &selected);
        bool toggle(Id id, Rect r, bool &on);
        // Segments under a thumb that glides to the selected one; -1 selects none. proportional sizes each cell to its label.
        bool segmented(Id id, Rect r, std::span<const std::string_view> labels, int &selected, bool proportional = false);
        void spinner(Rect r, Color color, float thickness = 2);
        // A placeholder for content on its way: all skeletons share one sheen sweeping across the window.
        void skeleton(Rect r, float radius);
        void label(Rect r, std::string_view s, const TextStyle &style, Align align = Align::left);
        // Wrapped text block constrained by r. Overflows are marked with an
        // ellipsis on the last visible line. lines is the visible line count.
        TextBlockResult label_block(Rect r, std::string_view s, const TextStyle &style,
                                    TextBlockOptions options = {});
        // Draws a layout debug overlay for item rects within bounds. Overlap
        // intersections, clipped/out-of-bounds items and the current clip are
        // highlighted; this consumes no input and respects the active clip.
        void debug_layout(Rect bounds, std::span<const Rect> rects, bool overflow = false);
        // Draws scroll-container debug hints for containers laid out this
        // frame: view outline, current/target offset lines and the wheel target.
        // Call after drawing the frame; consumes no input and respects the clip.
        void debug_scroll();

        // Scrollable viewport: draw the content shifted up by the returned offset, then call end_scroll(), which
        // draws the scrollbar. Wheel scrolling is smoothed, touchpad scrolling keeps its momentum.
        float begin_scroll(Id id, Rect viewport, float content_height);
        void end_scroll();
        // smooth: glide there like the wheel does.
        void scroll_to(Id id, float offset, bool smooth = false);
        // Captured row drags are updated before drawing the rows, even when the source is now offscreen.
        std::optional<float> drag_y() const;
        float drag_scroll(Id id, float y, float top, float bottom, float dt);
        // Where the view stands, as of its last frame.
        float scroll_offset(Id id) const {
            auto it = scrolls_.find(id);
            return it == scrolls_.end() ? 0 : static_cast<float>(it->second.motion.value);
        }
        // Moves the view, and any glide under way, by delta at once; the next begin_scroll keeps it in range. For keeping
        // what is on show in place when the content around it is laid out anew.
        void scroll_by(Id id, float delta) {
            Scroll &s = scrolls_[id];
            s.motion.value += delta, s.target += delta, s.seen = now;
        }

        void open_menu(float x, float y, std::vector<MenuItem> items);
        bool menu_open() const {
            return !menu_.empty() && menu_closed_ < 0;
        }
        // Schedules a transient popup (such as a search suggestion dropdown) drawn above the page at Layer::popup.
        void set_popover(Rect box, std::move_only_function<void(Ui &, Rect)> body,
                         bool interactive = true, bool focus_trap = false) {
            popover_rect_ = box;
            popover_ = std::move(body);
            popover_interactive_ = interactive;
            popover_focus_trap_ = focus_trap;
        }
        // Places the popover next to anchor using layout::place_floating (flip,
        // slide and clamp inside the window with an 8px safe margin).
        void set_popover(Rect anchor, Size desired,
                         std::move_only_function<void(Ui &, Rect)> body,
                         bool interactive = true, float gap = 8.0f,
                         bool focus_trap = false);
        // Keeps keyboard focus on id even when another widget inside an associated popover was pressed this frame.
        void keep_focus(Id id) {
            focus = id;
            pressed_id_ = id;
        }
        // bare: no panel, padding or close button around the body, for a picture shown large.
        void open_modal(float w, float h, std::move_only_function<void(Ui &, Rect)> body,
                        bool bare = false, std::string_view accessible_name = {});
        // Runs once as soon as the current modal starts closing, is dismissed, or is replaced.
        void on_modal_close(std::move_only_function<void()> cb) {
            modal_on_close_ = std::move(cb);
        }
        // A closing modal is still drawn while it fades out but no longer takes input.
        bool modal_open() const {
            return (modal_ || modal_running_) && modal_closed_ < 0;
        }
        // Changes the size of the open modal; the panel animates to it.
        void resize_modal(float w, float h) {
            if (modal_w_ != w || modal_h_ != h) {
                modal_w_ = w, modal_h_ = h;
                redraw_ = true;
            }
        }
        void close_modal() {
            if (modal_closed_ < 0) {
                cancel_pointer_press();
                modal_closed_ = now;
                focus = focus_before_modal_;
                focus_visible_ = focus_visible_before_modal_ && focus != 0;
                focus_before_modal_ = 0;
                focus_visible_before_modal_ = false;
                modal_focus_scope_ = false;
                redraw_ = true;
                if (auto cb = std::exchange(modal_on_close_, nullptr)) {
                    cb();
                }
            }
        }
        bool popover_open() const {
            return bool(popover_);
        }
        bool has_active() const {
            return active_ != 0;
        }
        // Immediately clears keyboard focus and dismisses any open modal, context menu, or popover.
        void dismiss_overlays() {
            focus = 0;
            focus_visible_ = false;
            focus_before_modal_ = 0;
            focus_visible_before_modal_ = false;
            modal_focus_scope_ = modal_focus_drawing_ = false;
            if (!modal_running_) {
                modal_ = nullptr;
                modal_closed_ = -1;
                if (auto cb = std::exchange(modal_on_close_, nullptr)) {
                    cb();
                }
            } else {
                close_modal();
            }
            menu_.clear();
            menu_closed_ = -1;
            menu_focus_scope_ = menu_focus_drawing_ = false;
            popover_ = nullptr;
            prev_layer_rects_.clear();
            pointer_layer_ = Layer::base;
            redraw_ = true;
        }
        // A question before something that cannot be undone: a title, what it is about (up to three lines), and the
        // button that goes ahead; on_confirm runs once it is pressed.
        void confirm(std::string title, std::string detail, std::string action, std::string icon, std::move_only_function<void()> on_confirm);
        void toast(std::string text, std::string icon = "info", bool error = false, std::string action_label = {}, std::move_only_function<void()> on_action = {},
                   std::string key = {});
        void replace_toast(std::string key, std::string text, std::string icon = "info", bool error = false) {
            toast(std::move(text), std::move(icon), error, {}, {}, std::move(key));
        }

    private:
        struct Anim {
            float from, to;
            double start;
            float ms;
            Bezier curve;
            uint64_t frame;
        };
        struct Following {
            Spring motion;
            double target;
            double time;
            uint64_t frame;
        };
        struct Scroll {
            Rect view;
            Spring motion;
            double target = 0;
            float content = 0;
            double last_frame = 0, last_input = -10, last_move = -10;
            double seen = 0; // when it was last on show or told where to stand
            bool smooth = false, coasting = false;
            float grab = -1; // thumb drag: pointer offset inside the thumb
            Layer layer = Layer::base;
            Id parent = 0;
            int depth = 0;
            uint64_t frame = 0;
        };
        struct EditLine {
            size_t from, to;
        };
        struct EditBox {
            TextEdit edit;
            float scroll_x = 0, scroll_y = 0, preferred_x = -1;
            bool line_end = false; // at a soft wrap, the caret belongs to the preceding line
            double blink = 0;
            uint64_t seen = 0;
            std::string preedit;
            int preedit_cursor = -1;
            int preedit_cursor_end = -1;
            std::vector<wl::PreeditHint> preedit_hints;
            std::vector<EditLine> lines;
            std::string cached_text;
            float cached_size = -1, cached_width = -1;
        };
        struct Toast {
            uint64_t serial = 0;
            std::string key;
            std::string text, icon;
            bool error = false;
            std::string action_label;
            std::move_only_function<void()> on_action;
            double start = -1, until = 0;
            bool dismissing = false, reset_timer = false;
        };
        struct Tip {
            Id id = 0;
            Rect anchor;
            std::string text;
            double since = 0; // when the pointer came to rest on it
        };

        Layer layer_at(float x, float y) const;
        float animate(Id id, float target, float ms, Bezier curve, bool zero);
        double follow(Id id, double initial, double target, float response_ms, float bounce, bool zero = false, bool tap = false);
        float overlay_progress(double opened, double closed, float enter_ms, float exit_ms);
        float max_offset(const Scroll &s) const {
            return std::max(0.f, s.content - s.view.h);
        }
        void step_scroll(Scroll &s);
        const std::vector<EditLine> &edit_lines(EditBox &box, std::string_view text, float size, float width);
        void edit_input(Id id, EditBox &box, std::string &text, bool &submitted, float multiline_width = 0, bool secret = false);
        void close_menu();
        void cancel_pointer_press() {
            active_ = 0;
            pressed_id_ = 0;
            press_dragged_ = false;
        }
        void draw_menu();
        void draw_modal();
        void draw_toasts();
        void draw_tip();

        Painter *p_ = nullptr;
        bool text_input_external_ = false;
        const Theme *theme_ = nullptr;
        std::function<std::string(std::string_view)> translator_;
        FrameInput *in_ = nullptr;
        std::vector<Id> ids_{0xcbf29ce484222325ull};
        std::vector<Rect> clips_;
        Layer layer_ = Layer::base, pointer_layer_ = Layer::base;
        std::vector<std::pair<Layer, Rect>> layer_rects_, prev_layer_rects_;
        Id active_ = 0, pressed_id_ = 0, prev_focus_ = 0;
        double last_click_time_ = -std::numeric_limits<double>::infinity();
        float last_click_x_ = 0, last_click_y_ = 0;
        uint32_t last_click_count_ = 0;
        float press_x_ = 0, press_y_ = 0;
        bool press_dragged_ = false;
        struct Focusable {
            Id id = 0;
            Rect rect;
            bool activatable = false;
            bool ring = true;
            bool menu = false;
            std::vector<Id> scrolls; // active scroll stack, outermost to innermost
            Rect clip;               // clip active when the control was drawn
            Layer layer = Layer::base;
            int menu_level = 0;
        };
        std::vector<Focusable> focusables_;
        std::vector<Focusable> prev_focusables_;
        struct MenuLevel {
            std::vector<MenuItem> *items = nullptr;
            Id parent_item = 0;
            std::string name;
        };
        std::vector<MenuLevel> menu_levels_;
        int menu_drawing_level_ = 0;
        std::vector<AccessibleNode> accessible_nodes_;
        AccessibilityObserver accessibility_observer_;
        Id accessible_parent_ = 0;
        std::vector<Id> accessible_scroll_parents_;
        bool accessibility_enabled_ = false;
        bool accessibility_host_only_ = false;
        bool focus_visible_ = false;
        bool activate_pending_ = false;
        Id activate_by_id_ = 0;
        std::vector<Id> requested_activations_;
        std::vector<Id> frame_activations_;
        std::vector<std::pair<Id, double>> requested_values_;
        std::vector<std::pair<Id, double>> frame_values_;
        struct TextSelection {
            Id id = 0;
            std::size_t caret = 0;
            std::size_t anchor = 0;
        };
        struct TextSet {
            Id id = 0;
            std::string text;
        };
        std::vector<TextSelection> requested_text_selections_;
        std::vector<TextSelection> frame_text_selections_;
        std::vector<TextSet> requested_text_sets_;
        std::vector<TextSet> frame_text_sets_;
        void apply_text_selection_request(Id id, std::string_view text, TextEdit &edit);
        void apply_text_set_request(Id id, std::string &text, TextEdit &edit,
                                    bool multiline);
        std::vector<TextScroll> requested_text_scrolls_;
        std::vector<TextScroll> frame_text_scrolls_;
        std::optional<TextScroll> take_text_scroll(Id id);
        Id focus_before_modal_ = 0;
        bool focus_visible_before_modal_ = false;
        void focus_keys();
        int menu_active_level() const;
        Id menu_item_id(int level, std::size_t index) const;
        Id menu_menu_id(int level) const;
        Id menu_scroll_id(int level) const;
        bool roving_keys(Id group, int &selected, int count, int fallback, bool wrap);
        void choose_wheel_target();
        void focus_scroll_into_view();
        void draw_focus_ring(Layer layer = Layer::base);
        bool had_press_ = false, consumed_ = false;
        uint64_t frame_ = 0;
        bool animating_ = false, redraw_ = false;
        double wake_ = std::numeric_limits<double>::infinity();
        bool wheel_taken_ = false;
        std::flat_map<Id, Anim> anims_;
        std::flat_map<Id, Following> springs_;
        std::flat_map<Id, Scroll> scrolls_;
        std::vector<Id> scroll_stack_;
        Id wheel_target_ = 0;
        std::flat_map<Id, EditBox> edits_;
        std::vector<MenuItem> menu_;
        float menu_x_ = 0, menu_y_ = 0;
        bool menu_focus_scope_ = false;
        bool menu_focus_drawing_ = false;
        bool text_area_shadow_enabled_ = false;
        Color text_area_shadow_color_{0, 0, 0, 0};
        float text_area_shadow_offset_x_ = 0.0f;
        float text_area_shadow_offset_y_ = 0.0f;
        float text_area_shadow_blur_ = 0.0f;
        double menu_time_ = 0, menu_closed_ = -1;
        Rect popover_rect_;
        std::move_only_function<void(Ui &, Rect)> popover_;
        bool popover_interactive_ = true;
        bool popover_focus_trap_ = false;
        bool popover_focus_drawing_ = false;
        bool popover_focus_scope_ = false;
        bool popover_was_open_ = false;
        bool focus_in_popover_ = false;
        Id focus_before_popover_ = 0;
        bool focus_visible_before_popover_ = false;
        Id focus_before_menu_ = 0;
        bool focus_visible_before_menu_ = false;
        std::move_only_function<void(Ui &, Rect)> modal_;
        std::move_only_function<void()> modal_on_close_;
        float modal_w_ = 0, modal_h_ = 0;
        double modal_time_ = 0, modal_closed_ = -1;
        bool modal_bare_ = false, modal_running_ = false;
        bool modal_focus_scope_ = false;
        bool modal_focus_drawing_ = false;
        std::string modal_accessible_name_;
        std::vector<Toast> toasts_;
        uint64_t toast_serial_ = 0;
        Tip tip_, tip_shown_; // the one asked for this frame, and the one on show (which may be fading out)
        bool tip_asked_ = false, tip_was_shown_ = false;
        double tip_seen_ = -10; // when one was last visible: the next one along needs no wait
        Id tabs_picked_id_ = 0;
        int tabs_picked_idx_ = -1;
    };

    // Widgets in the scope ignore the pointer and draw faded while off.
    class Enabled {
    public:
        Enabled(Ui &ui, bool on, float faded = 0.4f)
        : ui_(ui),
          disabled_(ui.disabled),
          alpha_(ui.painter().alpha()) {
            ui_.disabled = disabled_ || !on;
            ui_.painter().set_alpha(alpha_ * (on ? 1 : faded));
        }
        ~Enabled() {
            ui_.disabled = disabled_;
            ui_.painter().set_alpha(alpha_);
        }
        Enabled(const Enabled &) = delete;
        Enabled &operator=(const Enabled &) = delete;

    private:
        Ui &ui_;
        bool disabled_;
        float alpha_;
    };

} // namespace libliui::ui
