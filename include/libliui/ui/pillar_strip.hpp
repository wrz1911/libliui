#pragma once

#include <cstdint>
#include <cstring>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/pillar_strip.h"

namespace libliui::ui {

struct Pillar {
    std::string label;
    std::string characters;
    ThemeColor first_color = ThemeColor::text;
    ThemeColor second_color = ThemeColor::text;
};

struct PillarStripDesc {
    std::span<const Pillar> pillars;
};

struct PillarStripSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline bool pillar_text_ok(const std::string &text,
                           std::size_t capacity) {
    return text.size() < capacity &&
           text.find('\0') == std::string::npos;
}

inline std::expected<std::vector<libliui_ui_pillar>, Error>
make_pillars(std::span<const Pillar> pillars) {
    std::vector<libliui_ui_pillar> public_pillars;
    public_pillars.reserve(pillars.size());
    for (const Pillar &pillar : pillars) {
        if (!pillar_text_ok(pillar.label, 16) ||
            !pillar_text_ok(pillar.characters, 32)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_ui_pillar public_pillar{};
        public_pillar.struct_size = sizeof(public_pillar);
        public_pillar.colors[0] =
            static_cast<std::uint32_t>(pillar.first_color);
        public_pillar.colors[1] =
            static_cast<std::uint32_t>(pillar.second_color);
        std::memcpy(public_pillar.label, pillar.label.data(),
                    pillar.label.size());
        std::memcpy(public_pillar.characters, pillar.characters.data(),
                    pillar.characters.size());
        public_pillars.push_back(public_pillar);
    }
    return public_pillars;
}
} // namespace detail

inline std::expected<PillarStripSize, Error>
measure_pillar_strip(const Canvas &canvas, const PillarStripDesc &desc) {
    auto public_pillars = detail::make_pillars(desc.pillars);
    if (!public_pillars) {
        return std::unexpected(public_pillars.error());
    }
    libliui_ui_pillar_strip_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.pillars = public_pillars->data();
    public_desc.pillar_count =
        static_cast<std::uint32_t>(public_pillars->size());
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_pillar_strip_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return PillarStripSize{width, height};
}

inline std::expected<void, Error>
draw_pillar_strip(const Canvas &canvas, core::Rect rect,
                  const PillarStripDesc &desc) {
    auto public_pillars = detail::make_pillars(desc.pillars);
    if (!public_pillars) {
        return std::unexpected(public_pillars.error());
    }
    libliui_ui_pillar_strip_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.pillars = public_pillars->data();
    public_desc.pillar_count =
        static_cast<std::uint32_t>(public_pillars->size());
    return to_expected(libliui_ui_pillar_strip_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
