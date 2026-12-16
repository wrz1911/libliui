#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/accordion.h"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class AccordionSectionFlag : std::uint32_t {
    none = LIBLIUI_UI_ACCORDION_SECTION_NONE,
    expanded = LIBLIUI_UI_ACCORDION_SECTION_EXPANDED,
    disabled = LIBLIUI_UI_ACCORDION_SECTION_DISABLED,
};

constexpr AccordionSectionFlag
operator|(AccordionSectionFlag a, AccordionSectionFlag b) noexcept {
    return static_cast<AccordionSectionFlag>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct AccordionSection {
    std::string_view label;
    std::string_view body;
    AccordionSectionFlag flags = AccordionSectionFlag::none;
};

struct AccordionDesc {
    std::span<const AccordionSection> sections;
    int hovered = -1;
    int focused = -1;
    float width = 0.0f;
};

struct AccordionSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct AccordionView {
    std::vector<const char *> labels;
    std::vector<std::uint32_t> label_lengths;
    std::vector<const char *> bodies;
    std::vector<std::uint32_t> body_lengths;
    std::vector<std::uint32_t> flags;
};

inline std::expected<AccordionView, Error>
make_accordion_view(const AccordionDesc &desc) {
    if (desc.sections.empty()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    AccordionView view;
    view.labels.reserve(desc.sections.size());
    view.label_lengths.reserve(desc.sections.size());
    view.bodies.reserve(desc.sections.size());
    view.body_lengths.reserve(desc.sections.size());
    view.flags.reserve(desc.sections.size());
    for (const AccordionSection &section : desc.sections) {
        if (section.label.empty() ||
            section.label.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            section.body.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.labels.push_back(section.label.data());
        view.label_lengths.push_back(
            static_cast<std::uint32_t>(section.label.size()));
        view.bodies.push_back(section.body.empty() ? nullptr
                                                   : section.body.data());
        view.body_lengths.push_back(
            static_cast<std::uint32_t>(section.body.size()));
        view.flags.push_back(static_cast<std::uint32_t>(section.flags));
    }
    return view;
}

inline libliui_ui_accordion_desc public_accordion_desc(
    const AccordionDesc &desc, const AccordionView &view) {
    libliui_ui_accordion_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels =
        view.labels.empty() ? nullptr : view.labels.data();
    public_desc.label_lengths =
        view.label_lengths.empty() ? nullptr : view.label_lengths.data();
    public_desc.bodies =
        view.bodies.empty() ? nullptr : view.bodies.data();
    public_desc.body_lengths =
        view.body_lengths.empty() ? nullptr : view.body_lengths.data();
    public_desc.flags = view.flags.empty() ? nullptr : view.flags.data();
    public_desc.section_count =
        static_cast<std::uint32_t>(view.labels.size());
    public_desc.hovered = desc.hovered;
    public_desc.focused = desc.focused;
    public_desc.width = desc.width;
    return public_desc;
}
} // namespace detail

inline std::expected<AccordionSize, Error>
measure_accordion(const Canvas &canvas, const AccordionDesc &desc) {
    auto view = detail::make_accordion_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_accordion_desc public_desc =
        detail::public_accordion_desc(desc, *view);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_accordion_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return AccordionSize{width, height};
}

inline std::expected<void, Error>
draw_accordion(const Canvas &canvas, core::Rect rect,
               const AccordionDesc &desc) {
    auto view = detail::make_accordion_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_accordion_desc public_desc =
        detail::public_accordion_desc(desc, *view);
    return to_expected(libliui_ui_accordion_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
