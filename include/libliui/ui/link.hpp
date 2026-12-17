#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/link.h"

namespace libliui::ui {

enum class LinkState : std::uint32_t {
    none = LIBLIUI_UI_LINK_STATE_NONE,
    hovered = LIBLIUI_UI_LINK_STATE_HOVERED,
    focused = LIBLIUI_UI_LINK_STATE_FOCUSED,
    disabled = LIBLIUI_UI_LINK_STATE_DISABLED,
};

constexpr LinkState operator|(LinkState a, LinkState b) noexcept {
    return static_cast<LinkState>(static_cast<std::uint32_t>(a) |
                                  static_cast<std::uint32_t>(b));
}

struct LinkDesc {
    std::string_view label;
    TextRole role = TextRole::body;
    ThemeColor color = ThemeColor::accent;
    LinkState state = LinkState::none;
};

struct LinkSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<LinkSize, Error>
measure_link(const Canvas &canvas, const LinkDesc &desc) {
    if (desc.label.empty() ||
        desc.label.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_link_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label = desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.role = static_cast<std::uint32_t>(desc.role);
    public_desc.color = static_cast<std::uint32_t>(desc.color);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_link_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return LinkSize{width, height};
}

inline std::expected<void, Error>
draw_link(const Canvas &canvas, core::Rect rect, const LinkDesc &desc) {
    if (desc.label.empty() ||
        desc.label.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_link_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label = desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.role = static_cast<std::uint32_t>(desc.role);
    public_desc.color = static_cast<std::uint32_t>(desc.color);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    return to_expected(libliui_ui_link_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// One-line link for the common case; LinkDesc remains the escape hatch for
// role/color/state composition.
inline std::expected<void, Error>
draw_link(const Canvas &canvas, core::Rect rect, std::string_view label,
          TextRole role = TextRole::body, ThemeColor color = ThemeColor::accent,
          LinkState state = LinkState::none) {
    return draw_link(canvas, rect,
                     LinkDesc{.label = label,
                              .role = role,
                              .color = color,
                              .state = state});
}

} // namespace libliui::ui
