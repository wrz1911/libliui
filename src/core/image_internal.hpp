#pragma once

#include <cstdint>

#include "gfx/renderer.hpp"

struct libliui_core_image {
    libliui::gfx::Renderer *renderer = nullptr;
    std::uint64_t generation = 0;
    libliui::gfx::TextureId id = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t color_space = 0;
};
