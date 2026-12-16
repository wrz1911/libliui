#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/search_field.h"

namespace libliui::ui {

enum class SearchFieldState : std::uint32_t {
    none = LIBLIUI_UI_SEARCH_FIELD_STATE_NONE,
    hovered = LIBLIUI_UI_SEARCH_FIELD_STATE_HOVERED,
    focused = LIBLIUI_UI_SEARCH_FIELD_STATE_FOCUSED,
    disabled = LIBLIUI_UI_SEARCH_FIELD_STATE_DISABLED,
};

constexpr SearchFieldState operator|(SearchFieldState a,
                                     SearchFieldState b) noexcept {
    return static_cast<SearchFieldState>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct SearchFieldDesc {
    std::string_view value;
    std::string_view placeholder;
    SearchFieldState state = SearchFieldState::none;
    float width = 0.0f;
};

struct SearchFieldSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_search_field_desc, Error>
make_search_field_desc(const SearchFieldDesc &desc) {
    if (desc.value.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        desc.placeholder.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_search_field_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.value = desc.value.empty() ? nullptr : desc.value.data();
    public_desc.value_length =
        static_cast<std::uint32_t>(desc.value.size());
    public_desc.placeholder =
        desc.placeholder.empty() ? nullptr : desc.placeholder.data();
    public_desc.placeholder_length =
        static_cast<std::uint32_t>(desc.placeholder.size());
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.width = desc.width;
    return public_desc;
}
} // namespace detail

inline std::expected<SearchFieldSize, Error>
measure_search_field(const Canvas &canvas, const SearchFieldDesc &desc) {
    auto public_desc = detail::make_search_field_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_search_field_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return SearchFieldSize{width, height};
}

inline std::expected<void, Error>
draw_search_field(const Canvas &canvas, core::Rect rect,
                  const SearchFieldDesc &desc) {
    auto public_desc = detail::make_search_field_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_search_field_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
