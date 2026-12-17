#pragma once

#include <cstdint>

#include "gfx/renderer.hpp"

struct libliui_core_image {
    libliui::gfx::Renderer *renderer = nullptr;
    libliui::gfx::TextureId id = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};
