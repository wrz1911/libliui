#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/error.hpp"
#include "libliui/core/input.hpp"
#include "libliui/core/window.h"

namespace libliui::core {

struct WindowState {
    bool maximized = false;
    bool fullscreen = false;
    bool activated = false;
    bool tiled = false;
    bool client_side_decorations = false;
    float scale = 1.0f;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

enum class ColorMode : std::uint32_t {
    default_mode = LIBLIUI_CORE_COLOR_MODE_DEFAULT,
    scrgb_linear = LIBLIUI_CORE_COLOR_MODE_SCRGB_LINEAR,
    bt2100_pq = LIBLIUI_CORE_COLOR_MODE_BT2100_PQ,
    display_p3 = LIBLIUI_CORE_COLOR_MODE_DISPLAY_P3,
    custom = LIBLIUI_CORE_COLOR_MODE_CUSTOM,
    icc = LIBLIUI_CORE_COLOR_MODE_ICC,
};

struct ColorDescription {
    std::uint32_t primaries = 0;
    std::uint32_t transfer = 0;
    bool has_luminances = false;
    std::uint32_t min_luminance_x10000 = 0;
    std::uint32_t max_luminance = 0;
    std::uint32_t reference_luminance = 0;
};

enum class ColorEventType : std::uint32_t {
    applied = LIBLIUI_CORE_COLOR_EVENT_APPLIED,
    failed = LIBLIUI_CORE_COLOR_EVENT_FAILED,
};

struct ColorEvent {
    ColorMode mode = ColorMode::default_mode;
    ColorEventType type = ColorEventType::applied;
    std::uint32_t cause = 0;
};

enum class DecorationMode : std::uint32_t {
    client_side = LIBLIUI_CORE_DECORATION_CLIENT_SIDE,
    server_side = LIBLIUI_CORE_DECORATION_SERVER_SIDE,
};

class Window {
public:
    struct Options {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::string title;
    };

    struct Callbacks {
        std::function<void(Canvas &)> frame;
        std::function<void()> close;
        // Event objects and their string views are valid only during the call.
        std::function<void(const PointerEvent &)> pointer;
        std::function<void(const TouchEvent &)> touch;
        std::function<void(const TabletEvent &)> tablet;
        std::function<void(const TabletPadEvent &)> tablet_pad;
        std::function<void(const DragEvent &)> drag;
        std::function<void(const DragSourceEvent &)> drag_source;
        std::function<void(const PointerConstraintEvent &)>
            pointer_constraint;
        std::function<void(const ColorEvent &)> color;
        std::function<void(const KeyEvent &)> key;
        std::function<void(bool)> focus;
        std::function<void(const TextInputEvent &)> text_input;
        std::function<void(std::string_view)> text_input_language;
        std::function<void(const PasteEvent &)> paste;
        // Fires on compositor configure and scale changes.
        std::function<void(const WindowState &)> state;
    };

    struct PopupOptions {
        std::int32_t anchor_x = 0;
        std::int32_t anchor_y = 0;
        std::int32_t anchor_width = 1;
        std::int32_t anchor_height = 1;
        std::int32_t offset_x = 0;
        std::int32_t offset_y = 0;
        std::uint32_t adjustment =
            LIBLIUI_CORE_WINDOW_POPUP_ADJUST_SLIDE_X |
            LIBLIUI_CORE_WINDOW_POPUP_ADJUST_SLIDE_Y |
            LIBLIUI_CORE_WINDOW_POPUP_ADJUST_FLIP_X |
            LIBLIUI_CORE_WINDOW_POPUP_ADJUST_FLIP_Y |
            LIBLIUI_CORE_WINDOW_POPUP_ADJUST_RESIZE_X |
            LIBLIUI_CORE_WINDOW_POPUP_ADJUST_RESIZE_Y;
    };

    // wlr-layer-shell placement. Logical pixels; exclusive_zone = -1 neither
    // reserves nor avoids space. Layer windows have no decorations or title;
    // options.title is ignored. See docs/LAYER-SHELL.md.
    struct LayerOptions {
        std::uint32_t layer = LIBLIUI_CORE_LAYER_ROLE_TOP;
        std::uint32_t anchors = 0;
        std::int32_t margin_top = 0;
        std::int32_t margin_right = 0;
        std::int32_t margin_bottom = 0;
        std::int32_t margin_left = 0;
        std::int32_t exclusive_zone = 0;
        std::uint32_t keyboard_interactivity =
            LIBLIUI_CORE_LAYER_KEYBOARD_NONE;
        std::string name_space;
        std::string output_name;
    };

    [[nodiscard]] static std::expected<Window, Error>
    create(const Application &application, const Options &options,
           Callbacks callbacks = {}) {
        return create_with_callbacks(&application, nullptr, nullptr, nullptr,
                                     options, std::move(callbacks));
    }

    [[nodiscard]] static std::expected<Window, Error>
    create_popup(const Window &parent, const PopupOptions &popup,
                 const Options &options, Callbacks callbacks = {}) {
        return create_with_callbacks(nullptr, &parent, &popup, nullptr, options,
                                     std::move(callbacks));
    }

    [[nodiscard]] static std::expected<Window, Error>
    create_layer(const Application &application, const LayerOptions &layer,
                 const Options &options, Callbacks callbacks = {}) {
        return create_with_callbacks(&application, nullptr, nullptr, &layer,
                                     options, std::move(callbacks));
    }

private:
    [[nodiscard]] static std::expected<Window, Error>
    create_with_callbacks(const Application *application,
                          const Window *parent,
                          const PopupOptions *popup,
                          const LayerOptions *layer, const Options &options,
                          Callbacks callbacks) {
        if (options.title.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        if (layer != nullptr &&
            (layer->name_space.size() >
                 std::numeric_limits<std::uint32_t>::max() ||
             layer->output_name.size() >
                 std::numeric_limits<std::uint32_t>::max())) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }

        auto state = std::make_unique<State>();
        state->callbacks = std::move(callbacks);

        libliui_core_window_callbacks c_callbacks{};
        c_callbacks.struct_size = sizeof(c_callbacks);
        if (state->callbacks.frame) {
            c_callbacks.frame = &Window::on_frame;
            c_callbacks.frame_userdata = state.get();
        }
        if (state->callbacks.close) {
            c_callbacks.close = &Window::on_close;
            c_callbacks.close_userdata = state.get();
        }
        if (state->callbacks.pointer) {
            c_callbacks.pointer = &Window::on_pointer;
            c_callbacks.pointer_userdata = state.get();
        }
        if (state->callbacks.touch) {
            c_callbacks.touch = &Window::on_touch;
            c_callbacks.touch_userdata = state.get();
        }
        if (state->callbacks.tablet) {
            c_callbacks.tablet = &Window::on_tablet;
            c_callbacks.tablet_userdata = state.get();
        }
        if (state->callbacks.tablet_pad) {
            c_callbacks.tablet_pad = &Window::on_tablet_pad;
            c_callbacks.tablet_pad_userdata = state.get();
        }
        if (state->callbacks.drag) {
            c_callbacks.drag = &Window::on_drag;
            c_callbacks.drag_userdata = state.get();
        }
        if (state->callbacks.drag_source) {
            c_callbacks.drag_source = &Window::on_drag_source;
            c_callbacks.drag_source_userdata = state.get();
        }
        if (state->callbacks.pointer_constraint) {
            c_callbacks.pointer_constraint = &Window::on_pointer_constraint;
            c_callbacks.pointer_constraint_userdata = state.get();
        }
        if (state->callbacks.color) {
            c_callbacks.color = &Window::on_color;
            c_callbacks.color_userdata = state.get();
        }
        if (state->callbacks.key) {
            c_callbacks.key = &Window::on_key;
            c_callbacks.key_userdata = state.get();
        }
        if (state->callbacks.focus) {
            c_callbacks.focus = &Window::on_focus;
            c_callbacks.focus_userdata = state.get();
        }
        if (state->callbacks.text_input) {
            c_callbacks.text_input = &Window::on_text_input;
            c_callbacks.text_input_userdata = state.get();
        }
        if (state->callbacks.text_input_language) {
            c_callbacks.text_input_language =
                &Window::on_text_input_language;
            c_callbacks.text_input_language_userdata = state.get();
        }
        if (state->callbacks.paste) {
            c_callbacks.paste = &Window::on_paste;
            c_callbacks.paste_userdata = state.get();
        }
        if (state->callbacks.state) {
            c_callbacks.state = &Window::on_state;
            c_callbacks.state_userdata = state.get();
        }

        libliui_core_window_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.width = options.width;
        desc.height = options.height;
        desc.title = options.title.empty() ? nullptr : options.title.data();
        desc.title_length = static_cast<std::uint32_t>(options.title.size());

        libliui_core_window *handle = nullptr;
        libliui_result result = LIBLIUI_RESULT_INVALID_ARGUMENT;
        if (parent != nullptr && popup != nullptr) {
            libliui_core_window_popup_desc c_popup{};
            libliui_core_window_popup_desc_init(&c_popup);
            c_popup.anchor_x = popup->anchor_x;
            c_popup.anchor_y = popup->anchor_y;
            c_popup.anchor_width = popup->anchor_width;
            c_popup.anchor_height = popup->anchor_height;
            c_popup.offset_x = popup->offset_x;
            c_popup.offset_y = popup->offset_y;
            c_popup.adjustment = popup->adjustment;
            result = libliui_core_window_create_popup(
                parent->handle_, &c_popup, &desc, &c_callbacks, &handle);
        } else if (layer != nullptr && application != nullptr) {
            libliui_core_layer_window_desc c_layer{};
            libliui_core_layer_window_desc_init(&c_layer);
            c_layer.layer = layer->layer;
            c_layer.anchors = layer->anchors;
            c_layer.margin_top = layer->margin_top;
            c_layer.margin_right = layer->margin_right;
            c_layer.margin_bottom = layer->margin_bottom;
            c_layer.margin_left = layer->margin_left;
            c_layer.exclusive_zone = layer->exclusive_zone;
            c_layer.keyboard_interactivity = layer->keyboard_interactivity;
            c_layer.name_space = layer->name_space.empty()
                                     ? nullptr
                                     : layer->name_space.data();
            c_layer.name_space_length =
                static_cast<std::uint32_t>(layer->name_space.size());
            c_layer.output_name = layer->output_name.empty()
                                      ? nullptr
                                      : layer->output_name.data();
            c_layer.output_name_length =
                static_cast<std::uint32_t>(layer->output_name.size());
            result = libliui_core_window_create_layer(
                application->native_handle(), &c_layer, &desc, &c_callbacks,
                &handle);
        } else if (application != nullptr) {
            result = libliui_core_window_create(
                application->native_handle(), &desc, &c_callbacks, &handle);
        }
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        Window created(handle, std::move(state));
        if (parent != nullptr && parent->state_ != nullptr) {
            created.state_->popup_parent = parent->state_.get();
            parent->state_->popup_children.push_back(created.state_.get());
        }
        return created;
    }

public:
    Window(const Window &) = delete;
    Window &operator=(const Window &) = delete;

    Window(Window &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)),
      state_(std::move(other.state_)),
      preferred_state_(std::move(other.preferred_state_)) {
        if (state_ != nullptr) state_->owner = this;
    }

    Window &operator=(Window &&other) noexcept {
        if (this != &other) {
            release_window();
            handle_ = std::exchange(other.handle_, nullptr);
            state_ = std::move(other.state_);
            preferred_state_ = std::move(other.preferred_state_);
            if (state_ != nullptr) state_->owner = this;
        }
        return *this;
    }

    ~Window() {
        release_window();
    }

    [[nodiscard]] std::expected<void, Error> request_frame() const {
        return to_expected(libliui_core_window_request_frame(handle_));
    }

    /*
     * Synthesizes input through the same window callbacks as compositor
     * input. Coordinates are content logical pixels; run on the application
     * thread. These are host/Agency hooks, not a second input state machine.
     */
    [[nodiscard]] std::expected<void, Error>
    inject_pointer(const PointerEvent &event) const {
        libliui_core_pointer_event public_event{};
        public_event.struct_size = sizeof(public_event);
        public_event.type = static_cast<std::uint32_t>(event.type);
        public_event.button = static_cast<std::uint32_t>(event.button);
        public_event.mods = event.mods;
        public_event.x = event.x;
        public_event.y = event.y;
        public_event.scroll_x = event.scroll_x;
        public_event.scroll_y = event.scroll_y;
        public_event.time = event.time;
        public_event.wheel = event.wheel;
        public_event.stop = event.stop;
        public_event.click_count = event.click_count;
        public_event.double_click = event.double_click;
        public_event.cancelled = event.cancelled;
        public_event.relative_x = event.relative_x;
        public_event.relative_y = event.relative_y;
        return to_expected(libliui_core_window_inject_pointer(
            handle_, &public_event));
    }

    [[nodiscard]] std::expected<void, Error>
    inject_key(const KeyEvent &event) const {
        if (event.text.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_key_event public_event{};
        public_event.struct_size = sizeof(public_event);
        public_event.keysym = event.keysym;
        public_event.mods = event.mods;
        public_event.serial = event.serial;
        public_event.pressed = event.pressed;
        public_event.repeat = event.repeat;
        public_event.text =
            event.text.empty() ? nullptr : event.text.data();
        public_event.text_length =
            static_cast<std::uint32_t>(event.text.size());
        return to_expected(libliui_core_window_inject_key(
            handle_, &public_event));
    }

    // Dispatches the window focus callback without changing compositor focus.
    [[nodiscard]] std::expected<void, Error>
    inject_focus(bool focused) const {
        return to_expected(
            libliui_core_window_inject_focus(handle_, focused));
    }

    [[nodiscard]] std::expected<void, Error>
    inject_text_input(const TextInputEvent &event) const {
        if (event.preedit.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            event.commit.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_text_input_event public_event{};
        public_event.struct_size = sizeof(public_event);
        public_event.preedit_cursor = event.preedit_cursor;
        public_event.preedit_cursor_end =
            event.preedit_cursor_end;
        public_event.delete_before = event.delete_before;
        public_event.delete_after = event.delete_after;
        public_event.preedit =
            event.preedit.empty() ? nullptr : event.preedit.data();
        public_event.preedit_length =
            static_cast<std::uint32_t>(event.preedit.size());
        public_event.commit =
            event.commit.empty() ? nullptr : event.commit.data();
        public_event.commit_length =
            static_cast<std::uint32_t>(event.commit.size());
        public_event.action = event.action;
        public_event.action_serial = event.action_serial;
        std::vector<libliui_core_text_input_preedit_hint> hints;
        hints.reserve(event.preedit_hints.size());
        for (const TextInputPreeditHint &hint : event.preedit_hints) {
            libliui_core_text_input_preedit_hint public_hint{};
            public_hint.struct_size = sizeof(public_hint);
            public_hint.start = hint.start;
            public_hint.end = hint.end;
            public_hint.style = static_cast<std::uint32_t>(hint.style);
            hints.push_back(public_hint);
        }
        public_event.preedit_hints =
            hints.empty() ? nullptr : hints.data();
        public_event.preedit_hint_count =
            static_cast<std::uint32_t>(hints.size());
        return to_expected(libliui_core_window_inject_text_input(
            handle_, &public_event));
    }

    [[nodiscard]] std::expected<void, Error>
    inject_text_input_language(std::string_view language) const {
        if (language.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(
            libliui_core_window_inject_text_input_language(
                handle_,
                language.empty() ? nullptr : language.data(),
                static_cast<std::uint32_t>(language.size())));
    }

    [[nodiscard]] std::expected<void, Error>
    inject_touch(const TouchEvent &event) const {
        libliui_core_touch_event public_event{};
        public_event.struct_size = sizeof(public_event);
        public_event.type = static_cast<std::uint32_t>(event.type);
        public_event.id = event.id;
        public_event.x = event.x;
        public_event.y = event.y;
        public_event.serial = event.serial;
        public_event.time = event.time;
        return to_expected(libliui_core_window_inject_touch(
            handle_, &public_event));
    }

    [[nodiscard]] std::expected<void, Error>
    capture_next(std::function<void(std::uint32_t, std::uint32_t,
                                    std::span<const std::uint8_t>)> callback) const {
        if (!callback || state_ == nullptr || state_->capture_pending) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        state_->capture = std::move(callback);
        state_->capture_pending = true;
        const libliui_result result = libliui_core_window_capture_next(
            handle_, &Window::on_capture, state_.get());
        if (result != LIBLIUI_RESULT_OK) {
            state_->capture = {};
            state_->capture_pending = false;
        }
        return to_expected(result);
    }

    [[nodiscard]] std::expected<void, Error>
    capture_next_async(std::function<void(std::uint32_t, std::uint32_t,
                                          std::span<const std::uint8_t>)>
                           callback) const {
        if (!callback || state_ == nullptr || state_->capture_pending) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        state_->capture = std::move(callback);
        state_->capture_pending = true;
        const libliui_result result =
            libliui_core_window_capture_next_async(
                handle_, &Window::on_capture, state_.get());
        if (result != LIBLIUI_RESULT_OK) {
            state_->capture = {};
            state_->capture_pending = false;
        }
        return to_expected(result);
    }

    [[nodiscard]] std::expected<void, Error> set_title(std::string_view title) const {
        if (title.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_set_title(
            handle_, title.data(), static_cast<std::uint32_t>(title.size())));
    }

    [[nodiscard]] std::expected<void, Error> set_app_id(std::string_view app_id) const {
        if (app_id.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_set_app_id(
            handle_, app_id.empty() ? nullptr : app_id.data(),
            static_cast<std::uint32_t>(app_id.size())));
    }

    [[nodiscard]] std::expected<void, Error> set_icon_name(std::string_view name) const {
        if (name.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_set_icon_name(
            handle_, name.empty() ? nullptr : name.data(),
            static_cast<std::uint32_t>(name.size())));
    }

    [[nodiscard]] std::expected<void, Error>
    set_icon_pixels(std::uint32_t width, std::uint32_t height,
                    std::span<const std::uint32_t> pixels) const {
        const std::uint64_t expected = static_cast<std::uint64_t>(width) * height;
        if (pixels.size() != expected ||
            pixels.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_set_icon_pixels(
            handle_, width, height, pixels.data(),
            static_cast<std::uint32_t>(pixels.size())));
    }

    [[nodiscard]] std::expected<void, Error>
    request_activation(std::string_view token = {}) const {
        if (token.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_request_activation(
            handle_, token.empty() ? nullptr : token.data(),
            static_cast<std::uint32_t>(token.size())));
    }

    [[nodiscard]] std::expected<WindowState, Error> state() const {
        libliui_core_window_state c_state{};
        c_state.struct_size = sizeof(c_state);
        const libliui_result result = libliui_core_window_get_state(handle_, &c_state);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Window::window_state(c_state);
    }

    [[nodiscard]] std::expected<std::pair<std::int32_t, std::int32_t>, Error>
    popup_position() const {
        std::int32_t x = 0, y = 0;
        const libliui_result result =
            libliui_core_window_popup_position(handle_, &x, &y);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return std::pair{x, y};
    }

    [[nodiscard]] std::expected<void, Error> set_min_size(std::uint32_t width, std::uint32_t height) const {
        return to_expected(libliui_core_window_set_min_size(handle_, width, height));
    }

    [[nodiscard]] std::expected<void, Error> set_size(std::uint32_t width, std::uint32_t height) const {
        return to_expected(libliui_core_window_set_size(handle_, width, height));
    }

    [[nodiscard]] std::expected<void, Error> minimize() const {
        return to_expected(libliui_core_window_minimize(handle_));
    }

    [[nodiscard]] std::expected<void, Error> toggle_maximize() const {
        return to_expected(libliui_core_window_toggle_maximize(handle_));
    }

    [[nodiscard]] std::expected<void, Error> move() const {
        return to_expected(libliui_core_window_move(handle_));
    }

    [[nodiscard]] std::expected<void, Error> resize(std::uint32_t edges) const {
        return to_expected(libliui_core_window_resize(handle_, edges));
    }

    [[nodiscard]] std::expected<void, Error>
    show_menu(std::int32_t x, std::int32_t y) const {
        return to_expected(libliui_core_window_show_menu(handle_, x, y));
    }

    [[nodiscard]] std::expected<void, Error> set_transparent(bool transparent) const {
        return to_expected(libliui_core_window_set_transparent(handle_, transparent));
    }

    [[nodiscard]] std::expected<void, Error>
    set_background_blur(bool enabled) const {
        return to_expected(
            libliui_core_window_set_background_blur(handle_, enabled));
    }

    [[nodiscard]] bool background_blur_active() const {
        return libliui_core_window_background_blur_active(handle_);
    }

    [[nodiscard]] std::expected<void, Error>
    set_background_blur_radius(float radius) const {
        return to_expected(
            libliui_core_window_set_background_blur_radius(handle_, radius));
    }

    [[nodiscard]] std::expected<void, Error> set_fullscreen(bool fullscreen) const {
        return to_expected(libliui_core_window_set_fullscreen(handle_, fullscreen));
    }

    [[nodiscard]] std::expected<void, Error> set_decoration_mode(DecorationMode mode) const {
        return to_expected(libliui_core_window_set_decoration_mode(
            handle_, static_cast<libliui_core_decoration_mode>(mode)));
    }

    [[nodiscard]] std::expected<void, Error>
    set_shadow(std::uint32_t margin, std::uint32_t resize_border) const {
        return to_expected(libliui_core_window_set_shadow(handle_, margin, resize_border));
    }

    [[nodiscard]] std::expected<void, Error> set_text_input(const TextInputState &state) const {
        if (state.surrounding.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_text_input_state c_state{};
        c_state.struct_size = sizeof(c_state);
        c_state.enabled = state.enabled;
        c_state.x = state.x;
        c_state.y = state.y;
        c_state.w = state.w;
        c_state.h = state.h;
        c_state.surrounding = state.surrounding.empty() ? nullptr : state.surrounding.data();
        c_state.surrounding_length = static_cast<std::uint32_t>(state.surrounding.size());
        c_state.cursor = state.cursor;
        c_state.anchor = state.anchor;
        c_state.content_hint = state.content_hint;
        c_state.content_purpose = state.content_purpose;
        c_state.change_cause = state.change_cause;
        c_state.available_actions = state.available_actions;
        c_state.field_id = state.field_id;
        return to_expected(libliui_core_window_set_text_input(handle_, &c_state));
    }

    [[nodiscard]] std::expected<void, Error>
    set_input_panel_visible(bool visible) const {
        return to_expected(
            libliui_core_window_set_input_panel_visible(handle_, visible));
    }

    [[nodiscard]] std::expected<void, Error> set_cursor(Cursor cursor) const {
        return to_expected(
            libliui_core_window_set_cursor(handle_, static_cast<libliui_core_cursor>(cursor)));
    }

    [[nodiscard]] std::expected<void, Error>
    set_pointer_constraint(PointerConstraint constraint) const {
        return to_expected(libliui_core_window_set_pointer_constraint(
            handle_, static_cast<libliui_core_pointer_constraint>(constraint)));
    }

    [[nodiscard]] std::expected<void, Error>
    set_color_mode(ColorMode mode) const {
        return to_expected(libliui_core_window_set_color_mode(
            handle_, static_cast<libliui_core_color_mode>(mode)));
    }

    [[nodiscard]] std::expected<void, Error>
    set_color_description(const ColorDescription &description) const {
        libliui_core_color_description public_description{};
        public_description.struct_size = sizeof(public_description);
        public_description.primaries = description.primaries;
        public_description.transfer = description.transfer;
        public_description.flags =
            description.has_luminances
                ? LIBLIUI_CORE_COLOR_DESCRIPTION_FLAG_LUMINANCES
                : 0;
        public_description.min_luminance_x10000 =
            description.min_luminance_x10000;
        public_description.max_luminance = description.max_luminance;
        public_description.reference_luminance =
            description.reference_luminance;
        return to_expected(libliui_core_window_set_color_description(
            handle_, &public_description));
    }

    [[nodiscard]] std::expected<void, Error>
    set_color_icc(std::span<const std::byte> icc_data) const {
        if (icc_data.empty() ||
            icc_data.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_set_color_icc(
            handle_, icc_data.data(),
            static_cast<std::uint32_t>(icc_data.size())));
    }

    [[nodiscard]] std::expected<void, Error>
    query_preferred_color(
        std::function<void(const PreferredColorEvent &)> callback) {
        if (!callback) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        auto state = std::make_unique<PreferredCallbackState>();
        state->callback = std::move(callback);
        const libliui_result result =
            libliui_core_window_query_preferred_color(
                handle_, &Window::on_preferred_color, state.get());
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        preferred_state_ = std::move(state);
        return {};
    }

    [[nodiscard]] std::expected<void, Error> copy_text(std::string_view text) const {
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_copy_text(
            handle_, text.empty() ? nullptr : text.data(), static_cast<std::uint32_t>(text.size())));
    }

    [[nodiscard]] std::expected<void, Error> request_paste_text() const {
        return to_expected(libliui_core_window_request_paste_text(handle_));
    }

    [[nodiscard]] std::expected<void, Error> copy_text_primary(std::string_view text) const {
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_copy_text_primary(
            handle_, text.empty() ? nullptr : text.data(),
            static_cast<std::uint32_t>(text.size())));
    }

    [[nodiscard]] std::expected<void, Error> request_paste_text_primary() const {
        return to_expected(libliui_core_window_request_paste_text_primary(handle_));
    }

    [[nodiscard]] std::expected<void, Error>
    start_drag(std::string_view mime, std::string_view data) const {
        if (mime.size() > std::numeric_limits<std::uint32_t>::max() ||
            data.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_start_drag(
            handle_, mime.empty() ? nullptr : mime.data(),
            static_cast<std::uint32_t>(mime.size()),
            data.empty() ? nullptr : data.data(),
            static_cast<std::uint32_t>(data.size())));
    }

    [[nodiscard]] libliui_core_window *native_handle() const noexcept {
        return handle_;
    }

private:
    struct State {
        Callbacks callbacks;
        std::function<void(std::uint32_t, std::uint32_t,
                           std::span<const std::uint8_t>)>
            capture;
        bool capture_pending = false;
        Window *owner = nullptr;
        State *popup_parent = nullptr;
        std::vector<State *> popup_children;
    };

    static void LIBLIUI_CALL on_capture(void *userdata, const std::uint8_t *bgra,
                                        std::uint32_t width,
                                        std::uint32_t height) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr) {
            return;
        }
        state->capture_pending = false;
        auto callback = std::move(state->capture);
        state->capture = {};
        if (!callback) {
            return;
        }
        try {
            callback(width, height,
                     std::span<const std::uint8_t>(
                         bgra, static_cast<std::size_t>(width) * height * 4u));
        } catch (...) {
            // C callbacks must not propagate across the ABI.
        }
    }

    struct PreferredCallbackState {
        std::function<void(const PreferredColorEvent &)> callback;
    };

    static void LIBLIUI_CALL on_preferred_color(
        libliui_core_window *,
        const libliui_core_preferred_color_event *event, void *userdata) {
        auto *state = static_cast<PreferredCallbackState *>(userdata);
        if (state == nullptr || event == nullptr || !state->callback) {
            return;
        }
        try {
            PreferredColorEvent output;
            output.ready = event->type == LIBLIUI_CORE_OUTPUT_COLOR_READY;
            output.cause = event->cause;
            output.fields = event->fields;
            output.primaries_named = event->primaries_named;
            for (std::size_t i = 0; i < output.primaries.size(); ++i) {
                output.primaries[i] = event->primaries[i];
                output.target_primaries[i] = event->target_primaries[i];
            }
            output.transfer_named = event->transfer_named;
            output.transfer_power_x10000 = event->transfer_power_x10000;
            output.min_luminance_x10000 = event->min_luminance_x10000;
            output.max_luminance = event->max_luminance;
            output.reference_luminance = event->reference_luminance;
            output.target_min_luminance_x10000 =
                event->target_min_luminance_x10000;
            output.target_max_luminance = event->target_max_luminance;
            output.target_max_cll = event->target_max_cll;
            output.target_max_fall = event->target_max_fall;
            output.icc_size = event->icc_size;
            state->callback(output);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_frame(libliui_core_window *, libliui_core_canvas *canvas, void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || !state->callbacks.frame) {
            return;
        }
        try {
            Canvas wrapper{canvas};
            state->callbacks.frame(wrapper);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_close(void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || !state->callbacks.close) {
            return;
        }
        try {
            state->callbacks.close();
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_pointer(libliui_core_window *,
                                        const libliui_core_pointer_event *event,
                                        void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr || !state->callbacks.pointer) {
            return;
        }
        try {
            PointerEvent e;
            e.type = static_cast<PointerEventType>(event->type);
            e.button = static_cast<PointerButton>(event->button);
            e.mods = event->mods;
            e.x = event->x;
            e.y = event->y;
            e.scroll_x = event->scroll_x;
            e.scroll_y = event->scroll_y;
            e.time = event->time;
            e.wheel = event->wheel;
            e.stop = event->stop;
            e.click_count = event->click_count;
            e.double_click = event->double_click;
            e.cancelled = event->cancelled;
            e.relative_x = event->relative_x;
            e.relative_y = event->relative_y;
            state->callbacks.pointer(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_touch(libliui_core_window *,
                                      const libliui_core_touch_event *event,
                                      void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr || !state->callbacks.touch) {
            return;
        }
        try {
            TouchEvent e;
            e.type = static_cast<TouchEventType>(event->type);
            e.id = event->id;
            e.x = event->x;
            e.y = event->y;
            e.serial = event->serial;
            e.time = event->time;
            state->callbacks.touch(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_tablet(libliui_core_window *,
                                       const libliui_core_tablet_event *event,
                                       void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr || !state->callbacks.tablet) {
            return;
        }
        try {
            TabletEvent e;
            e.type = static_cast<TabletEventType>(event->type);
            e.tool = event->tool;
            e.tool_type = static_cast<TabletToolType>(event->tool_type);
            e.serial = event->serial;
            e.time = event->time;
            e.x = event->x;
            e.y = event->y;
            e.pressure = event->pressure;
            e.distance = event->distance;
            e.tilt_x = event->tilt_x;
            e.tilt_y = event->tilt_y;
            e.rotation = event->rotation;
            e.slider = event->slider;
            e.wheel_degrees = event->wheel_degrees;
            e.wheel_clicks = event->wheel_clicks;
            e.button = event->button;
            e.pressed = event->pressed;
            state->callbacks.tablet(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_tablet_pad(
        libliui_core_window *,
        const libliui_core_tablet_pad_event *event, void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr ||
            !state->callbacks.tablet_pad) {
            return;
        }
        try {
            TabletPadEvent e;
            e.type = static_cast<TabletPadEventType>(event->type);
            e.pad = event->pad;
            e.group = event->group;
            e.control = event->control;
            e.time = event->time;
            e.serial = event->serial;
            e.button = event->button;
            e.pressed = event->pressed;
            e.mode = event->mode;
            e.source = event->source;
            e.value = event->value;
            e.value120 = event->value120;
            e.stop = event->stop;
            state->callbacks.tablet_pad(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_drag(libliui_core_window *,
                                     const libliui_core_drag_event *event,
                                     void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr || !state->callbacks.drag) {
            return;
        }
        try {
            DragEvent e;
            e.type = static_cast<DragEventType>(event->type);
            e.x = event->x;
            e.y = event->y;
            e.serial = event->serial;
            if (event->mime != nullptr && event->mime_length != 0) {
                e.mime = std::string_view(event->mime, event->mime_length);
            }
            if (event->text != nullptr && event->text_length != 0) {
                e.text = std::string_view(event->text, event->text_length);
            }
            state->callbacks.drag(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_drag_source(
        libliui_core_window *,
        const libliui_core_drag_source_event *event, void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr ||
            !state->callbacks.drag_source) {
            return;
        }
        try {
            DragSourceEvent e;
            e.type = static_cast<DragSourceEventType>(event->type);
            state->callbacks.drag_source(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_pointer_constraint(
        libliui_core_window *,
        const libliui_core_pointer_constraint_event *event,
        void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr ||
            !state->callbacks.pointer_constraint) {
            return;
        }
        try {
            PointerConstraintEvent e;
            e.type =
                static_cast<PointerConstraintEventType>(event->type);
            state->callbacks.pointer_constraint(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_key(libliui_core_window *,
                                    const libliui_core_key_event *event,
                                    void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr || !state->callbacks.key) {
            return;
        }
        try {
            KeyEvent e;
            e.keysym = event->keysym;
            e.mods = event->mods;
            e.serial = event->serial;
            e.pressed = event->pressed;
            e.repeat = event->repeat;
            if (event->text != nullptr && event->text_length != 0) {
                e.text = std::string_view(event->text, event->text_length);
            }
            state->callbacks.key(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_color(libliui_core_window *,
                                      const libliui_core_color_event *event,
                                      void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr || !state->callbacks.color) {
            return;
        }
        try {
            ColorEvent e;
            e.mode = static_cast<ColorMode>(event->mode);
            e.type = static_cast<ColorEventType>(event->type);
            e.cause = event->cause;
            state->callbacks.color(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_focus(libliui_core_window *, bool focused, void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || !state->callbacks.focus) {
            return;
        }
        try {
            state->callbacks.focus(focused);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_text_input(libliui_core_window *,
                                            const libliui_core_text_input_event *event,
                                            void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr || !state->callbacks.text_input) {
            return;
        }
        try {
            TextInputEvent e;
            if (event->preedit != nullptr && event->preedit_length != 0) {
                e.preedit = std::string_view(event->preedit, event->preedit_length);
            }
            e.preedit_cursor = event->preedit_cursor;
            e.preedit_cursor_end = event->preedit_cursor_end;
            if (event->commit != nullptr && event->commit_length != 0) {
                e.commit = std::string_view(event->commit, event->commit_length);
            }
            e.delete_before = event->delete_before;
            e.delete_after = event->delete_after;
            e.action = event->action;
            e.action_serial = event->action_serial;
            std::vector<TextInputPreeditHint> hints;
            if (event->preedit_hints != nullptr &&
                event->preedit_hint_count != 0) {
                hints.reserve(event->preedit_hint_count);
                for (std::uint32_t index = 0;
                     index < event->preedit_hint_count; ++index) {
                    const libliui_core_text_input_preedit_hint &hint =
                        event->preedit_hints[index];
                    TextInputPreeditHint converted{};
                    converted.start = hint.start;
                    converted.end = hint.end;
                    converted.style =
                        static_cast<TextInputPreeditStyle>(hint.style);
                    hints.push_back(converted);
                }
            }
            e.preedit_hints = hints;
            state->callbacks.text_input(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_text_input_language(
        libliui_core_window *, const char *language,
        std::uint32_t language_length, void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || !state->callbacks.text_input_language) {
            return;
        }
        try {
            state->callbacks.text_input_language(
                language == nullptr
                    ? std::string_view{}
                    : std::string_view(language, language_length));
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_paste(libliui_core_window *,
                                      const libliui_core_paste_event *event,
                                      void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || event == nullptr || !state->callbacks.paste) {
            return;
        }
        try {
            PasteEvent e;
            if (event->text != nullptr && event->text_length != 0) {
                e.text = std::string_view(event->text, event->text_length);
            }
            e.source = static_cast<PasteSource>(event->source);
            state->callbacks.paste(e);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static WindowState window_state(const libliui_core_window_state &state) {
        WindowState result;
        result.maximized = (state.flags & LIBLIUI_CORE_WINDOW_STATE_MAXIMIZED) != 0;
        result.fullscreen = (state.flags & LIBLIUI_CORE_WINDOW_STATE_FULLSCREEN) != 0;
        result.activated = (state.flags & LIBLIUI_CORE_WINDOW_STATE_ACTIVATED) != 0;
        result.tiled = (state.flags & LIBLIUI_CORE_WINDOW_STATE_TILED) != 0;
        result.client_side_decorations =
            (state.flags & LIBLIUI_CORE_WINDOW_STATE_CLIENT_SIDE_DECORATIONS) != 0;
        result.scale = state.scale;
        result.width = state.width;
        result.height = state.height;
        return result;
    }

    static void LIBLIUI_CALL on_state(libliui_core_window *,
                                      const libliui_core_window_state *state,
                                      void *userdata) {
        auto *source = static_cast<State *>(userdata);
        if (source == nullptr || state == nullptr || !source->callbacks.state) {
            return;
        }
        try {
            source->callbacks.state(Window::window_state(*state));
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    Window(libliui_core_window *handle, std::unique_ptr<State> state) noexcept
    : handle_(handle), state_(std::move(state)) {
        if (state_ != nullptr) state_->owner = this;
    }

    static void invalidate_popup_children(State &state) noexcept {
        for (State *child : state.popup_children) {
            if (child->owner != nullptr) child->owner->handle_ = nullptr;
            child->popup_parent = nullptr;
            invalidate_popup_children(*child);
        }
        state.popup_children.clear();
    }

    void release_window() noexcept {
        if (handle_ == nullptr) return;
        if (state_ != nullptr) {
            if (state_->popup_parent != nullptr) {
                auto &siblings = state_->popup_parent->popup_children;
                siblings.erase(std::remove(siblings.begin(), siblings.end(),
                                           state_.get()), siblings.end());
                state_->popup_parent = nullptr;
            }
            invalidate_popup_children(*state_);
        }
        libliui_core_window_destroy(handle_);
        handle_ = nullptr;
    }

    libliui_core_window *handle_ = nullptr;
    std::unique_ptr<State> state_;
    std::unique_ptr<PreferredCallbackState> preferred_state_;
};

} // namespace libliui::core
