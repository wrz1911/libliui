#pragma once

#include <functional>
#include <optional>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/canvas.hpp"
#include "libliui/core/input.hpp"

namespace libliui::ui {

enum class PopupCloseReason {
    outside_press,
    escape,
    popup_done,
    programmatic,
};

// Host-owned popup dismissal policy. It does not own a Window or menu model.
// Arrow/Home/End/Enter/Space keys remain available to InteractionContext.
class PopupController {
public:
    std::function<void(PopupCloseReason)> on_close;
    // Typically calls parent.request_activation() or restores an
    // InteractionContext focus id. Runs after on_close, once per close.
    std::function<void()> on_restore_focus;

    void open(core::Rect anchor) {
        anchor_ = anchor;
        open_ = true;
        close_reason_.reset();
    }

    [[nodiscard]] bool is_open() const noexcept { return open_; }
    [[nodiscard]] std::optional<PopupCloseReason> close_reason() const {
        return close_reason_;
    }

    bool close(PopupCloseReason reason = PopupCloseReason::programmatic) {
        if (!open_) return false;
        open_ = false;
        close_reason_ = reason;
        if (on_close) on_close(reason);
        if (on_restore_focus) on_restore_focus();
        return true;
    }

    // Call for pointer events delivered to the parent while the popup is
    // open. Pressing the anchor is left to the host's toggle button logic.
    bool handle_parent_pointer(const core::PointerEvent &event) {
        if (!open_ || event.type != core::PointerEventType::press ||
            contains(anchor_, event.x, event.y)) {
            return false;
        }
        return close(PopupCloseReason::outside_press);
    }

    bool handle_popup_key(const core::KeyEvent &event) {
        if (open_ && event.pressed && event.keysym == XKB_KEY_Escape) {
            return close(PopupCloseReason::escape);
        }
        return false;
    }

    bool handle_parent_key(const core::KeyEvent &event) {
        return handle_popup_key(event);
    }

    // Connect xdg_popup.popup_done/Window::Callbacks::close here.
    bool handle_popup_done() {
        return close(PopupCloseReason::popup_done);
    }

private:
    static bool contains(core::Rect rect, float x, float y) {
        return x >= rect.x && y >= rect.y && x < rect.x + rect.width &&
               y < rect.y + rect.height;
    }

    core::Rect anchor_{};
    bool open_ = false;
    std::optional<PopupCloseReason> close_reason_;
};

} // namespace libliui::ui
