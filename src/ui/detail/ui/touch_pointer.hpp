#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "ui/ui.hpp"
#include "wl/input.hpp"

namespace libliui::ui {

// Adapts wl touch events (in window geometry coordinates) to FrameInput.
// One primary touch becomes left-button press/move/release. A second touch
// cancels a pending pointer press and starts a two-finger scroll gesture;
// pointer input resumes only after all fingers have lifted.
class TouchPointer {
public:
    void on_touch(const wl::TouchEvent &event);
    // Fills the pointer/scroll fields of input and appends pointer actions.
    // Callers using touch as their pointer source should start each frame with
    // an empty FrameInput::actions list.
    void apply(FrameInput &input);
    void reset();

private:
    struct Point {
        float x = 0.0f;
        float y = 0.0f;
    };
    struct PendingAction {
        float x = 0.0f;
        float y = 0.0f;
        bool press = false;
    };
    enum class Mode {
        idle,
        pointer,
        scroll,
    };

    Point centroid() const;

    std::unordered_map<std::uint32_t, Point> touches_;
    std::vector<PendingAction> pending_actions_;
    Mode mode_ = Mode::idle;
    std::uint32_t primary_id_ = 0;
    float x_ = -1.0f;
    float y_ = -1.0f;
    bool down_ = false;
    bool press_pending_ = false;
    float scroll_x_ = 0.0f;
    float scroll_y_ = 0.0f;
    float scroll_prev_x_ = 0.0f;
    float scroll_prev_y_ = 0.0f;
    bool scroll_stop_ = false;
};

} // namespace libliui::ui
