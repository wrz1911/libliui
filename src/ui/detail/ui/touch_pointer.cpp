#include "ui/touch_pointer.hpp"

#include <linux/input-event-codes.h>

namespace libliui::ui {

TouchPointer::Point TouchPointer::centroid() const {
    if (touches_.empty()) {
        return {x_, y_};
    }
    float x = 0.0f;
    float y = 0.0f;
    for (const auto &[id, point] : touches_) {
        (void)id;
        x += point.x;
        y += point.y;
    }
    const float scale = 1.0f / static_cast<float>(touches_.size());
    return {x * scale, y * scale};
}

void TouchPointer::on_touch(const wl::TouchEvent &event) {
    switch (event.type) {
        case wl::TouchEvent::down: {
            touches_[event.id] = {event.x, event.y};
            if (mode_ == Mode::idle) {
                mode_ = Mode::pointer;
                primary_id_ = event.id;
                x_ = event.x;
                y_ = event.y;
                down_ = true;
                press_pending_ = true;
                pending_actions_.push_back({event.x, event.y, true});
            } else if (mode_ == Mode::pointer) {
                if (press_pending_ && !pending_actions_.empty()) {
                    pending_actions_.pop_back();
                }
                press_pending_ = false;
                down_ = false;
                primary_id_ = 0;
                mode_ = Mode::scroll;
                const Point center = centroid();
                x_ = center.x;
                y_ = center.y;
                scroll_prev_x_ = center.x;
                scroll_prev_y_ = center.y;
            } else {
                const Point center = centroid();
                x_ = center.x;
                y_ = center.y;
                scroll_prev_x_ = center.x;
                scroll_prev_y_ = center.y;
            }
            break;
        }
        case wl::TouchEvent::move: {
            const auto it = touches_.find(event.id);
            if (it == touches_.end()) {
                break;
            }
            it->second = {event.x, event.y};
            if (mode_ == Mode::pointer && event.id == primary_id_) {
                x_ = event.x;
                y_ = event.y;
            } else if (mode_ == Mode::scroll) {
                const Point center = centroid();
                if (touches_.size() >= 2) {
                    scroll_x_ += scroll_prev_x_ - center.x;
                    scroll_y_ += scroll_prev_y_ - center.y;
                }
                x_ = center.x;
                y_ = center.y;
                scroll_prev_x_ = center.x;
                scroll_prev_y_ = center.y;
            }
            break;
        }
        case wl::TouchEvent::up: {
            const auto it = touches_.find(event.id);
            if (it == touches_.end()) {
                break;
            }
            const Point last = it->second;
            touches_.erase(it);
            if (mode_ == Mode::pointer && event.id == primary_id_) {
                x_ = last.x;
                y_ = last.y;
                down_ = false;
                primary_id_ = 0;
                pending_actions_.push_back({last.x, last.y, false});
                press_pending_ = false;
                mode_ = Mode::idle;
            } else if (mode_ == Mode::scroll) {
                if (touches_.empty()) {
                    mode_ = Mode::idle;
                    scroll_stop_ = true;
                } else {
                    const Point center = centroid();
                    x_ = center.x;
                    y_ = center.y;
                    scroll_prev_x_ = center.x;
                    scroll_prev_y_ = center.y;
                }
            }
            break;
        }
        case wl::TouchEvent::cancel: {
            const auto it = touches_.find(event.id);
            if (it == touches_.end()) {
                break;
            }
            touches_.erase(it);
            if (mode_ == Mode::pointer && event.id == primary_id_) {
                if (press_pending_ && !pending_actions_.empty()) {
                    pending_actions_.pop_back();
                }
                press_pending_ = false;
                down_ = false;
                primary_id_ = 0;
                mode_ = Mode::idle;
            } else if (mode_ == Mode::scroll) {
                if (touches_.empty()) {
                    mode_ = Mode::idle;
                    scroll_stop_ = true;
                } else {
                    const Point center = centroid();
                    x_ = center.x;
                    y_ = center.y;
                    scroll_prev_x_ = center.x;
                    scroll_prev_y_ = center.y;
                }
            }
            break;
        }
    }
}

void TouchPointer::apply(FrameInput &input) {
    for (const PendingAction &action : pending_actions_) {
        input.actions.push_back(PointerAction{
            .x = action.x,
            .y = action.y,
            .button = BTN_LEFT,
            .press = action.press,
        });
    }
    const bool scrolling = mode_ == Mode::scroll || scroll_stop_ ||
                           scroll_x_ != 0.0f || scroll_y_ != 0.0f;
    // A touch adapter with no active contact must not overwrite the mouse
    // state that PointerInput already put into the frame. Otherwise an idle
    // touchscreen makes every mouse click read left_down=false and cancels the
    // press at the end of the frame.
    if (down_ || scrolling) {
        input.x = x_;
        input.y = y_;
        input.inside = true;
        input.left_down = down_;
        input.scroll_x = scroll_x_;
        input.scroll_y = scroll_y_;
        input.wheel = false;
        input.scroll_stop = scroll_stop_;
    }
    pending_actions_.clear();
    scroll_x_ = 0.0f;
    scroll_y_ = 0.0f;
    scroll_stop_ = false;
    if (mode_ == Mode::pointer) {
        press_pending_ = false;
    }
}

void TouchPointer::reset() {
    touches_.clear();
    pending_actions_.clear();
    mode_ = Mode::idle;
    primary_id_ = 0;
    x_ = -1.0f;
    y_ = -1.0f;
    down_ = false;
    press_pending_ = false;
    scroll_x_ = 0.0f;
    scroll_y_ = 0.0f;
    scroll_prev_x_ = 0.0f;
    scroll_prev_y_ = 0.0f;
    scroll_stop_ = false;
}

} // namespace libliui::ui
