#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/progress_ring.h"

namespace libliui::ui {

enum class ProgressRingState : std::uint32_t {
    none = LIBLIUI_UI_PROGRESS_RING_STATE_NONE,
    disabled = LIBLIUI_UI_PROGRESS_RING_STATE_DISABLED,
};

constexpr ProgressRingState operator|(ProgressRingState a,
                                      ProgressRingState b) noexcept {
    return static_cast<ProgressRingState>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct ProgressRingDesc {
    float value = 0.0f;
    float size = 0.0f;
    float thickness = 0.0f;
    ProgressRingState state = ProgressRingState::none;
};

struct ProgressRingSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_progress_ring_desc, Error>
make_progress_ring_desc(const ProgressRingDesc &desc) {
    libliui_ui_progress_ring_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.value = desc.value;
    public_desc.size = desc.size;
    public_desc.thickness = desc.thickness;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    return public_desc;
}
} // namespace detail

inline std::expected<ProgressRingSize, Error>
measure_progress_ring(const Canvas &canvas, const ProgressRingDesc &desc) {
    auto public_desc = detail::make_progress_ring_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_progress_ring_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ProgressRingSize{width, height};
}

inline std::expected<void, Error>
draw_progress_ring(const Canvas &canvas, core::Rect rect,
                   const ProgressRingDesc &desc) {
    auto public_desc = detail::make_progress_ring_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_progress_ring_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
