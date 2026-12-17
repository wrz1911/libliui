#pragma once

#include "gfx/renderer.hpp"

struct libliui_core_material {
    libliui::gfx::Renderer *renderer = nullptr;
    libliui::gfx::MaterialId id = 0;
};
