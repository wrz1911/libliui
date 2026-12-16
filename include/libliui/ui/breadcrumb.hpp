#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/breadcrumb.h"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct BreadcrumbDesc {
    std::span<const std::string_view> labels;
    std::string_view separator = "›";
    int hovered = -1;
};

struct BreadcrumbSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct BreadcrumbView {
    std::vector<const char *> labels;
    std::vector<std::uint32_t> label_lengths;
};

inline std::expected<BreadcrumbView, Error>
make_breadcrumb_view(const BreadcrumbDesc &desc) {
    if (desc.labels.empty()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    BreadcrumbView view;
    view.labels.reserve(desc.labels.size());
    view.label_lengths.reserve(desc.labels.size());
    for (const std::string_view label : desc.labels) {
        if (label.empty() ||
            label.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.labels.push_back(label.data());
        view.label_lengths.push_back(
            static_cast<std::uint32_t>(label.size()));
    }
    return view;
}

inline libliui_ui_breadcrumb_desc public_breadcrumb_desc(
    const BreadcrumbDesc &desc, const BreadcrumbView &view) {
    libliui_ui_breadcrumb_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels = view.labels.data();
    public_desc.label_lengths = view.label_lengths.data();
    public_desc.item_count =
        static_cast<std::uint32_t>(view.labels.size());
    public_desc.separator =
        desc.separator.empty() ? nullptr : desc.separator.data();
    public_desc.separator_length =
        static_cast<std::uint32_t>(desc.separator.size());
    public_desc.hovered = desc.hovered;
    return public_desc;
}
} // namespace detail

inline std::expected<BreadcrumbSize, Error>
measure_breadcrumb(const Canvas &canvas, const BreadcrumbDesc &desc) {
    auto view = detail::make_breadcrumb_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_breadcrumb_desc public_desc =
        detail::public_breadcrumb_desc(desc, *view);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_breadcrumb_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return BreadcrumbSize{width, height};
}

inline std::expected<void, Error>
draw_breadcrumb(const Canvas &canvas, core::Rect rect,
                const BreadcrumbDesc &desc) {
    auto view = detail::make_breadcrumb_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    const libliui_ui_breadcrumb_desc public_desc =
        detail::public_breadcrumb_desc(desc, *view);
    return to_expected(libliui_ui_breadcrumb_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
