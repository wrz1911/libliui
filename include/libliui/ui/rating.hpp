#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/rating.h"

namespace libliui::ui {

enum class RatingState : std::uint32_t {
    none = LIBLIUI_UI_RATING_STATE_NONE,
    hovered = LIBLIUI_UI_RATING_STATE_HOVERED,
    focused = LIBLIUI_UI_RATING_STATE_FOCUSED,
    disabled = LIBLIUI_UI_RATING_STATE_DISABLED,
};

constexpr RatingState operator|(RatingState a, RatingState b) noexcept {
    return static_cast<RatingState>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct RatingDesc {
    std::uint32_t value = 0;
    std::uint32_t maximum = 5;
    float size = 0.0f;
    RatingState state = RatingState::none;
};

struct RatingSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_rating_desc, Error>
make_rating_desc(const RatingDesc &desc) {
    libliui_ui_rating_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.value = desc.value;
    public_desc.maximum = desc.maximum;
    public_desc.size = desc.size;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    return public_desc;
}
} // namespace detail

inline std::expected<RatingSize, Error>
measure_rating(const Canvas &canvas, const RatingDesc &desc) {
    auto public_desc = detail::make_rating_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_rating_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return RatingSize{width, height};
}

inline std::expected<void, Error>
draw_rating(const Canvas &canvas, core::Rect rect, const RatingDesc &desc) {
    auto public_desc = detail::make_rating_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_rating_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
