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
#include "libliui/ui/tabs.h"

namespace libliui::ui {

enum class TabsState : std::uint32_t {
    none = LIBLIUI_UI_TABS_STATE_NONE,
    focused = LIBLIUI_UI_TABS_STATE_FOCUSED,
    disabled = LIBLIUI_UI_TABS_STATE_DISABLED,
};

constexpr TabsState operator|(TabsState a, TabsState b) noexcept {
    return static_cast<TabsState>(static_cast<std::uint32_t>(a) |
                                  static_cast<std::uint32_t>(b));
}

struct TabsDesc {
    std::span<const std::string_view> labels;
    int selected = 0;
    int hovered = -1;
    TabsState state = TabsState::none;
    float height = 0.0f;
};

struct TabsSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
struct TabsView {
    std::vector<const char *> labels;
    std::vector<std::uint32_t> lengths;
};

inline std::expected<TabsView, Error> make_tabs_view(const TabsDesc &desc) {
    TabsView view;
    view.labels.reserve(desc.labels.size());
    view.lengths.reserve(desc.labels.size());
    for (const std::string_view label : desc.labels) {
        if (label.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        view.labels.push_back(label.empty() ? nullptr : label.data());
        view.lengths.push_back(
            static_cast<std::uint32_t>(label.size()));
    }
    return view;
}
} // namespace detail

inline std::expected<TabsSize, Error>
measure_tabs(const Canvas &canvas, const TabsDesc &desc) {
    auto view = detail::make_tabs_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    libliui_ui_tabs_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels =
        view->labels.empty() ? nullptr : view->labels.data();
    public_desc.label_lengths =
        view->lengths.empty() ? nullptr : view->lengths.data();
    public_desc.tab_count =
        static_cast<std::uint32_t>(view->labels.size());
    public_desc.selected = desc.selected;
    public_desc.hovered = desc.hovered;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.height = desc.height;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_tabs_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TabsSize{width, height};
}

inline std::expected<void, Error>
draw_tabs(const Canvas &canvas, core::Rect rect, const TabsDesc &desc) {
    auto view = detail::make_tabs_view(desc);
    if (!view) {
        return std::unexpected(view.error());
    }
    libliui_ui_tabs_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.labels =
        view->labels.empty() ? nullptr : view->labels.data();
    public_desc.label_lengths =
        view->lengths.empty() ? nullptr : view->lengths.data();
    public_desc.tab_count =
        static_cast<std::uint32_t>(view->labels.size());
    public_desc.selected = desc.selected;
    public_desc.hovered = desc.hovered;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.height = desc.height;
    return to_expected(libliui_ui_tabs_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
