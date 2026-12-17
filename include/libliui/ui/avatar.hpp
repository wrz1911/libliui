#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/avatar.h"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class AvatarTone : std::uint32_t {
    neutral = LIBLIUI_UI_AVATAR_TONE_NEUTRAL,
    accent = LIBLIUI_UI_AVATAR_TONE_ACCENT,
    danger = LIBLIUI_UI_AVATAR_TONE_DANGER,
};

struct AvatarDesc {
    std::string_view label;
    AvatarTone tone = AvatarTone::neutral;
    float size = 0.0f;
};

struct AvatarSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_avatar_desc, Error>
make_avatar_desc(const AvatarDesc &desc) {
    if (desc.label.empty() ||
        desc.label.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_avatar_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.label = desc.label.data();
    public_desc.label_length =
        static_cast<std::uint32_t>(desc.label.size());
    public_desc.tone = static_cast<std::uint32_t>(desc.tone);
    public_desc.size = desc.size;
    return public_desc;
}
} // namespace detail

inline std::expected<AvatarSize, Error>
measure_avatar(const Canvas &canvas, const AvatarDesc &desc) {
    auto public_desc = detail::make_avatar_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_avatar_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return AvatarSize{width, height};
}

inline std::expected<void, Error>
draw_avatar(const Canvas &canvas, core::Rect rect, const AvatarDesc &desc) {
    auto public_desc = detail::make_avatar_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_avatar_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// One-line avatar for the common case; AvatarDesc remains the escape hatch.
inline std::expected<void, Error>
draw_avatar(const Canvas &canvas, core::Rect rect, std::string_view label,
            AvatarTone tone = AvatarTone::neutral) {
    return draw_avatar(canvas, rect, AvatarDesc{.label = label, .tone = tone});
}

} // namespace libliui::ui
