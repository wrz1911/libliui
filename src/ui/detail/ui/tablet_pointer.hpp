#pragma once

#include <cstdint>
#include <vector>

#include "ui/ui.hpp"
#include "wl/input.hpp"

namespace libliui::ui {

// Adapts wl tablet-tool events (in window content coordinates) to FrameInput.
// The tip contact maps to the left pointer button, hover maps to inside/x/y,
// and pressure is forwarded through FrameInput::pressure. Tool side buttons
// and pads remain available through the core tablet event API.
class TabletPointer {
public:
    void on_tablet(const wl::TabletEvent &event);
    // Fills pointer fields and appends pending press/release actions.
    void apply(FrameInput &input);
    void reset();

private:
    void cancel_pending_press();

    std::vector<PointerAction> pending_actions_;
    std::uint64_t tool_ = 0;
    float x_ = -1.0f;
    float y_ = -1.0f;
    bool inside_ = false;
    bool down_ = false;
    bool press_pending_ = false;
    float pressure_ = 0.0f;
};

} // namespace libliui::ui
