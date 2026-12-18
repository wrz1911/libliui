#include "ui/pointer_input.hpp"

#include <algorithm>
#include <linux/input-event-codes.h>

namespace libliui::ui {

void PointerInput::cancel_pending_press(std::uint32_t button) {
    for (std::size_t i = pending_actions_.size(); i > 0; --i) {
        PointerAction &action = pending_actions_[i - 1];
        if (action.button == button && action.press) {
            pending_actions_.erase(pending_actions_.begin() +
                                   static_cast<std::ptrdiff_t>(i - 1));
            return;
        }
    }
}

void PointerInput::on_pointer(const wl::PointerEvent &event) {
    switch (event.type) {
        case wl::PointerEvent::enter:
            inside_ = true;
            x_ = event.x;
            y_ = event.y;
            break;
        case wl::PointerEvent::leave:
            inside_ = false;
            for (const std::uint32_t button : pending_presses_) {
                cancel_pending_press(button);
            }
            pending_presses_.clear();
            left_down_ = false;
            break;
        case wl::PointerEvent::motion:
            x_ = event.x;
            y_ = event.y;
            break;
        case wl::PointerEvent::relative_motion:
            // Relative motion is delivered separately; locked-pointer
            // consumers can use the public pointer callback.
            break;
        case wl::PointerEvent::press:
        case wl::PointerEvent::release: {
            x_ = event.x;
            y_ = event.y;
            const bool press = event.type == wl::PointerEvent::press;
            if (event.button == BTN_LEFT) {
                left_down_ = press;
            }
            if (!press) {
                const auto it =
                    std::ranges::find(pending_presses_, event.button);
                const bool had_pending_press = it != pending_presses_.end();
                if (had_pending_press) {
                    pending_presses_.erase(it);
                }
                if (event.cancelled) {
                    if (had_pending_press) {
                        cancel_pending_press(event.button);
                    }
                    break;
                }
            } else {
                pending_presses_.push_back(event.button);
            }
            pending_actions_.push_back(PointerAction{
                .x = event.x,
                .y = event.y,
                .button = event.button,
                .press = press,
                .double_click = event.double_click,
                .click_count = event.click_count,
                .mods = event.mods,
            });
            break;
        }
        case wl::PointerEvent::scroll:
            x_ = event.x;
            y_ = event.y;
            scroll_x_ += event.dx;
            scroll_y_ += event.dy;
            wheel_ = wheel_ || event.wheel;
            scroll_stop_ = scroll_stop_ || event.stop;
            break;
    }
}

void PointerInput::apply(FrameInput &input) {
    for (const PointerAction &action : pending_actions_) {
        input.actions.push_back(action);
    }
    input.x = x_;
    input.y = y_;
    input.inside = inside_;
    input.left_down = left_down_;
    input.pressure = 0.0f;
    input.scroll_x = scroll_x_;
    input.scroll_y = scroll_y_;
    input.wheel = wheel_;
    input.scroll_stop = scroll_stop_;
    pending_actions_.clear();
    pending_presses_.clear();
    scroll_x_ = 0.0f;
    scroll_y_ = 0.0f;
    wheel_ = false;
    scroll_stop_ = false;
}

void PointerInput::reset() {
    pending_actions_.clear();
    pending_presses_.clear();
    x_ = -1.0f;
    y_ = -1.0f;
    inside_ = false;
    left_down_ = false;
    scroll_x_ = 0.0f;
    scroll_y_ = 0.0f;
    wheel_ = false;
    scroll_stop_ = false;
}

} // namespace libliui::ui
