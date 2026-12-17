#include "ui/tablet_pointer.hpp"

#include <linux/input-event-codes.h>

namespace libliui::ui {

void TabletPointer::cancel_pending_press() {
    for (std::size_t i = pending_actions_.size(); i > 0; --i) {
        PointerAction &action = pending_actions_[i - 1];
        if (action.button == BTN_LEFT && action.press) {
            pending_actions_.erase(pending_actions_.begin() +
                                   static_cast<std::ptrdiff_t>(i - 1));
            return;
        }
    }
}

void TabletPointer::on_tablet(const wl::TabletEvent &event) {
    switch (event.type) {
        case wl::TabletEvent::Type::proximity_in:
            if (tool_ != 0 && tool_ != event.tool) {
                if (down_ || press_pending_) {
                    cancel_pending_press();
                }
                down_ = false;
                press_pending_ = false;
            }
            tool_ = event.tool;
            inside_ = true;
            x_ = event.x;
            y_ = event.y;
            pressure_ = 0.0f;
            break;
        case wl::TabletEvent::Type::proximity_out:
            if (event.tool == tool_) {
                if (down_ || press_pending_) {
                    cancel_pending_press();
                }
                inside_ = false;
                down_ = false;
                press_pending_ = false;
                pressure_ = 0.0f;
            }
            break;
        case wl::TabletEvent::Type::motion:
            if (event.tool == tool_) {
                x_ = event.x;
                y_ = event.y;
            }
            break;
        case wl::TabletEvent::Type::down:
            if (!down_ && (event.tool == tool_ || tool_ == 0)) {
                tool_ = event.tool;
                down_ = true;
                press_pending_ = true;
                inside_ = true;
                pending_actions_.push_back(PointerAction{
                    .x = x_,
                    .y = y_,
                    .button = BTN_LEFT,
                    .press = true,
                });
            }
            break;
        case wl::TabletEvent::Type::up:
            if (event.tool == tool_ && down_) {
                down_ = false;
                press_pending_ = false;
                pending_actions_.push_back(PointerAction{
                    .x = x_,
                    .y = y_,
                    .button = BTN_LEFT,
                    .press = false,
                });
            }
            break;
        case wl::TabletEvent::Type::pressure:
            if (event.tool == tool_) {
                pressure_ = event.pressure;
            }
            break;
        default:
            break;
    }
}

void TabletPointer::apply(FrameInput &input) {
    for (const PointerAction &action : pending_actions_) {
        input.actions.push_back(action);
    }
    // Same arbitration rule as TouchPointer: only an in-proximity pen or an
    // active press may override the mouse state supplied by PointerInput.
    if (inside_ || down_ || press_pending_ || pressure_ != 0.0f) {
        input.x = x_;
        input.y = y_;
        input.inside = true;
        input.left_down = down_;
        input.pressure = pressure_;
    }
    pending_actions_.clear();
    press_pending_ = false;
}

void TabletPointer::reset() {
    pending_actions_.clear();
    tool_ = 0;
    x_ = -1.0f;
    y_ = -1.0f;
    inside_ = false;
    down_ = false;
    press_pending_ = false;
    pressure_ = 0.0f;
}

} // namespace libliui::ui
