#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/text_area.h"

namespace libliui::ui {

enum class TextAreaState : std::uint32_t {
    none = LIBLIUI_UI_TEXT_AREA_STATE_NONE,
    hovered = LIBLIUI_UI_TEXT_AREA_STATE_HOVERED,
    focused = LIBLIUI_UI_TEXT_AREA_STATE_FOCUSED,
    disabled = LIBLIUI_UI_TEXT_AREA_STATE_DISABLED,
};

constexpr TextAreaState operator|(TextAreaState a, TextAreaState b) noexcept {
    return static_cast<TextAreaState>(static_cast<std::uint32_t>(a) |
                                      static_cast<std::uint32_t>(b));
}

struct TextAreaDesc {
    std::string_view value;
    std::string_view placeholder;
    TextAreaState state = TextAreaState::none;
    float width = 0.0f;
};

struct TextAreaSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<TextAreaSize, Error>
measure_text_area(const Canvas &canvas, const TextAreaDesc &desc) {
    if (desc.value.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.placeholder.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_text_area_desc public_desc{};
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
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_text_area_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TextAreaSize{width, height};
}

inline std::expected<void, Error>
draw_text_area(const Canvas &canvas, core::Rect rect,
               const TextAreaDesc &desc) {
    if (desc.value.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.placeholder.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_text_area_desc public_desc{};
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
    return to_expected(libliui_ui_text_area_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
