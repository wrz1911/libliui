#pragma once

#include "geom/path.hpp"

// The public <libliui/core/path.h> keeps this type opaque. Core internals may
// include this private definition when a renderer/cache needs the geometry.
struct libliui_core_path {
    libliui::geom::Path path;
};
