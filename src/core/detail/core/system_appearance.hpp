#pragma once

#include <optional>

namespace libliui::system {

// Snapshot of the XDG desktop appearance portal keys used by the UI layer.
struct Appearance {
    bool reduced_motion = false;
    bool high_contrast = false;
};

// Reads org.freedesktop.portal.Settings for reduced-motion and contrast.
// Returns nullopt when the portal or both keys are unavailable.
std::optional<Appearance> read_appearance();

} // namespace libliui::system
