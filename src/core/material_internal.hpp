#pragma once

#include "gfx/renderer.hpp"

struct libliui_core_material {
    libliui::gfx::Renderer *renderer = nullptr;
    std::uint64_t generation = 0;
    libliui::gfx::MaterialId id = 0;
};
