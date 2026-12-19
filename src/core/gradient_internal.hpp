#pragma once

#include <cstdint>

#include "gfx/renderer.hpp"

struct libliui_core_gradient {
    libliui::gfx::Renderer *renderer = nullptr;
    std::uint64_t generation = 0;
    libliui::gfx::TextureId texture = 0;
    bool texture_ready = false;
};
