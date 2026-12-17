#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/chip.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class ChipState : std::uint32_t {
    none = LIBLIUI_UI_CHIP_STATE_NONE,
    hovered = LIBLIUI_UI_CHIP_STATE_HOVERED,
    pressed = LIBLIUI_UI_CHIP_STATE_PRESSED,
    focused = LIBLIUI_UI_CHIP_STATE_FOCUSED,
    disabled = LIBLIUI_UI_CHIP_STATE_DISABLED,
};

constexpr ChipState operator|(ChipState a, ChipState b) noexcept {
    return static_cast<ChipState>(static_cast<std::uint32_t>(a) |
                                  static_cast<std::uint32_t>(b));
}

struct ChipDesc {
    std::string_view label;
    std::string_view icon;
    std::string_view lead;
    ChipState state = ChipState::none;
    bool selected = false;
    float height = 0.0f;
};

struct ChipSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline libliui_ui_chip_desc to_public_chip(const ChipDesc &desc) {
    libliui_ui_chip_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label =
        desc.label.empty() ? nullptr : desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.lead = desc.lead.empty() ? nullptr : desc.lead.data();
    public_desc.lead_length =
        static_cast<std::uint32_t>(desc.lead.size());
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.selected = desc.selected;
    public_desc.height = desc.height;
    return public_desc;
}
} // namespace detail

inline std::expected<ChipSize, Error>
measure_chip(const Canvas &canvas, const ChipDesc &desc) {
    if (desc.label.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.icon.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.lead.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const libliui_ui_chip_desc public_desc = detail::to_public_chip(desc);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_chip_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ChipSize{width, height};
}

inline std::expected<void, Error>
draw_chip(const Canvas &canvas, core::Rect rect, const ChipDesc &desc) {
    if (desc.label.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.icon.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.lead.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const libliui_ui_chip_desc public_desc = detail::to_public_chip(desc);
    return to_expected(libliui_ui_chip_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// One-line chip for the common case; ChipDesc remains the escape hatch for
// icon, lead and height.
inline std::expected<void, Error>
draw_chip(const Canvas &canvas, core::Rect rect, std::string_view label,
          bool selected = false, ChipState state = ChipState::none) {
    return draw_chip(canvas, rect, ChipDesc{.label = label,
                                            .state = state,
                                            .selected = selected});
}

} // namespace libliui::ui
