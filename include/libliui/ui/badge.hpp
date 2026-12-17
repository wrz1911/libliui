#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/badge.h"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class BadgeTone : std::uint32_t {
    neutral = LIBLIUI_UI_BADGE_TONE_NEUTRAL,
    accent = LIBLIUI_UI_BADGE_TONE_ACCENT,
    danger = LIBLIUI_UI_BADGE_TONE_DANGER,
};

struct BadgeDesc {
    std::string_view label;
    BadgeTone tone = BadgeTone::neutral;
};

struct BadgeSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_badge_desc, Error>
make_badge_desc(const BadgeDesc &desc) {
    if (desc.label.empty() ||
        desc.label.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_badge_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label = desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.tone = static_cast<std::uint32_t>(desc.tone);
    return public_desc;
}
} // namespace detail

inline std::expected<BadgeSize, Error>
measure_badge(const Canvas &canvas, const BadgeDesc &desc) {
    auto public_desc = detail::make_badge_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_badge_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return BadgeSize{width, height};
}

inline std::expected<void, Error>
draw_badge(const Canvas &canvas, core::Rect rect, const BadgeDesc &desc) {
    auto public_desc = detail::make_badge_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_badge_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// One-line badge for the common case; BadgeDesc remains the escape hatch.
inline std::expected<void, Error>
draw_badge(const Canvas &canvas, core::Rect rect, std::string_view label,
           BadgeTone tone = BadgeTone::neutral) {
    return draw_badge(canvas, rect, BadgeDesc{.label = label, .tone = tone});
}

} // namespace libliui::ui
