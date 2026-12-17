#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/label.h"

namespace libliui::ui {

enum class LabelAlign : std::uint32_t {
    left = LIBLIUI_UI_LABEL_ALIGN_LEFT,
    center = LIBLIUI_UI_LABEL_ALIGN_CENTER,
    right = LIBLIUI_UI_LABEL_ALIGN_RIGHT,
};

struct LabelDesc {
    std::string_view text;
    TextRole role = TextRole::label;
    ThemeColor color = ThemeColor::text;
    LabelAlign align = LabelAlign::left;
};

struct LabelSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_label_desc, Error>
make_label_desc(const LabelDesc &desc) {
    if (desc.text.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_label_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.text = desc.text.empty() ? nullptr : desc.text.data();
    public_desc.text_length =
        static_cast<std::uint32_t>(desc.text.size());
    public_desc.role = static_cast<std::uint32_t>(desc.role);
    public_desc.color = static_cast<std::uint32_t>(desc.color);
    public_desc.align = static_cast<std::uint32_t>(desc.align);
    return public_desc;
}
} // namespace detail

inline std::expected<LabelSize, Error>
measure_label(const Canvas &canvas, const LabelDesc &desc) {
    auto public_desc = detail::make_label_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_label_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return LabelSize{width, height};
}

inline std::expected<void, Error>
draw_label(const Canvas &canvas, core::Rect rect, const LabelDesc &desc) {
    auto public_desc = detail::make_label_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_label_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

// One-line label for the common case; LabelDesc remains the full escape hatch.
inline std::expected<void, Error>
draw_label(const Canvas &canvas, core::Rect rect, std::string_view text,
           TextRole role = TextRole::label,
           ThemeColor color = ThemeColor::text,
           LabelAlign align = LabelAlign::left) {
    return draw_label(canvas, rect,
                      LabelDesc{.text = text, .role = role, .color = color,
                                .align = align});
}

} // namespace libliui::ui
