#pragma once

#include <cstdint>
#include <vector>

#include "ui/ui.hpp"
#include "wl/input.hpp"

namespace libliui::ui {

// Adapts wl pointer events (already in window content coordinates) to
// FrameInput. enter/leave update hover state, press/release become left/right
// PointerActions, and wheel/touchpad deltas are accumulated for the next frame.
class PointerInput {
public:
    void on_pointer(const wl::PointerEvent &event);
    // Fills pointer/scroll fields and appends pointer actions. Callers should
    // start each frame with no pending actions (TouchPointer and tablet
    // adapters may also append to the same FrameInput).
    void apply(FrameInput &input);
    void reset();

private:
    void cancel_pending_press(std::uint32_t button);

    std::vector<PointerAction> pending_actions_;
    std::vector<std::uint32_t> pending_presses_;
    float x_ = -1.0f;
    float y_ = -1.0f;
    bool inside_ = false;
    bool left_down_ = false;
    float scroll_x_ = 0.0f;
    float scroll_y_ = 0.0f;
    bool wheel_ = false;
    bool scroll_stop_ = false;
};

} // namespace libliui::ui
