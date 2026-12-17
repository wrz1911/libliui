#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/progress.h"

namespace libliui::ui {

enum class ProgressState : std::uint32_t {
    none = LIBLIUI_UI_PROGRESS_STATE_NONE,
    disabled = LIBLIUI_UI_PROGRESS_STATE_DISABLED,
};

struct ProgressDesc {
    ProgressState state = ProgressState::none;
    float value = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct ProgressSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<ProgressSize, Error>
measure_progress(const Canvas &canvas, const ProgressDesc &desc) {
    libliui_ui_progress_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.value = desc.value;
    public_desc.width = desc.width;
    public_desc.height = desc.height;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_progress_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ProgressSize{width, height};
}

inline std::expected<void, Error>
draw_progress(const Canvas &canvas, core::Rect rect,
              const ProgressDesc &desc) {
    libliui_ui_progress_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.value = desc.value;
    public_desc.width = desc.width;
    public_desc.height = desc.height;
    return to_expected(libliui_ui_progress_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// One-line progress bar for the common case; ProgressDesc remains the escape
// hatch for width, height and disabled state.
inline std::expected<void, Error>
draw_progress(const Canvas &canvas, core::Rect rect, float value,
              ProgressState state = ProgressState::none) {
    return draw_progress(canvas, rect,
                         ProgressDesc{.state = state, .value = value});
}

} // namespace libliui::ui
