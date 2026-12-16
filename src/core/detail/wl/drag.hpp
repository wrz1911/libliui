#pragma once

#include <cstdint>
#include <string>

namespace libliui::wl {

// Delivered from Clipboard to a SurfaceSink. mime is the accepted MIME for
// enter/motion and the selected MIME for drop; text is the complete drop
// payload. Coordinates are surface-local logical pixels.
struct DragEvent {
    enum class Type {
        enter,
        motion,
        leave,
        drop,
    } type = Type::enter;
    float x = 0;
    float y = 0;
    uint32_t serial = 0;
    std::string mime;
    std::string text; // raw DnD payload; valid when type == drop
};

struct DragSourceEvent {
    enum class Type {
        drop_performed,
        finished,
        cancelled,
    } type = Type::finished;
};

} // namespace libliui::wl
