#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/stepper.h"

namespace libliui::ui {

struct StepperDesc {
    std::span<const std::string_view> labels;
    std::uint32_t current = 0;
};

struct StepperSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct StepperView {
    std::vector<const char *> labels;
    std::vector<std::uint32_t> label_lengths;
};

inline std::expected<StepperView, Error>
make_stepper_view(const StepperDesc &desc) {
    if (desc.labels.empty()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    StepperView view;
    view.labels.reserve(desc.labels.size());
    view.label_lengths.reserve(desc.labels.size());
    for (const std::string_view label : desc.labels) {
        if (label.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.labels.push_back(label.empty() ? nullptr : label.data());
        view.label_lengths.push_back(
            static_cast<std::uint32_t>(label.size()));
    }
    return view;
}

inline libliui_ui_stepper_desc public_stepper_desc(const StepperDesc &desc,
                                                   const StepperView &view) {
    libliui_ui_stepper_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels = view.labels.data();
    public_desc.label_lengths = view.label_lengths.data();
    public_desc.step_count =
        static_cast<std::uint32_t>(view.labels.size());
    public_desc.current = desc.current;
    return public_desc;
}
} // namespace detail

inline std::expected<StepperSize, Error>
measure_stepper(const Canvas &canvas, const StepperDesc &desc) {
    auto view = detail::make_stepper_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_stepper_desc public_desc =
        detail::public_stepper_desc(desc, *view);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_stepper_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return StepperSize{width, height};
}

inline std::expected<void, Error>
draw_stepper(const Canvas &canvas, core::Rect rect,
             const StepperDesc &desc) {
    auto view = detail::make_stepper_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_stepper_desc public_desc =
        detail::public_stepper_desc(desc, *view);
    return to_expected(libliui_ui_stepper_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
