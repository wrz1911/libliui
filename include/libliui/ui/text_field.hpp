#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/text_field.h"

namespace libliui::ui {

enum class TextFieldState : std::uint32_t {
    none = LIBLIUI_UI_TEXT_FIELD_STATE_NONE,
    hovered = LIBLIUI_UI_TEXT_FIELD_STATE_HOVERED,
    focused = LIBLIUI_UI_TEXT_FIELD_STATE_FOCUSED,
    disabled = LIBLIUI_UI_TEXT_FIELD_STATE_DISABLED,
};

constexpr TextFieldState operator|(TextFieldState a,
                                   TextFieldState b) noexcept {
    return static_cast<TextFieldState>(static_cast<std::uint32_t>(a) |
                                       static_cast<std::uint32_t>(b));
}

struct TextFieldDesc {
    std::string_view value;
    std::string_view placeholder;
    std::string_view icon;
    std::string_view shortcut;
    TextFieldState state = TextFieldState::none;
    bool secret = false;
    float height = 0.0f;
};

struct TextFieldSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline bool text_field_desc_valid(const TextFieldDesc &desc) noexcept {
    return desc.value.size() <= std::numeric_limits<std::uint32_t>::max() &&
           desc.placeholder.size() <=
               std::numeric_limits<std::uint32_t>::max() &&
           desc.icon.size() <= std::numeric_limits<std::uint32_t>::max() &&
           desc.shortcut.size() <= std::numeric_limits<std::uint32_t>::max();
}

inline libliui_ui_text_field_desc
to_public_text_field(const TextFieldDesc &desc) {
    libliui_ui_text_field_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.value = desc.value.empty() ? nullptr : desc.value.data();
    public_desc.value_length =
        static_cast<std::uint32_t>(desc.value.size());
    public_desc.placeholder =
        desc.placeholder.empty() ? nullptr : desc.placeholder.data();
    public_desc.placeholder_length =
        static_cast<std::uint32_t>(desc.placeholder.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.shortcut =
        desc.shortcut.empty() ? nullptr : desc.shortcut.data();
    public_desc.shortcut_length =
        static_cast<std::uint32_t>(desc.shortcut.size());
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.secret = desc.secret;
    public_desc.height = desc.height;
    return public_desc;
}

inline std::expected<TextFieldSize, Error>
measure_text_field(const Canvas &canvas, const TextFieldDesc &desc) {
    if (!text_field_desc_valid(desc)) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const libliui_ui_text_field_desc public_desc =
        to_public_text_field(desc);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_text_field_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return TextFieldSize{width, height};
}

inline std::expected<void, Error>
draw_text_field(const Canvas &canvas, core::Rect rect,
                const TextFieldDesc &desc) {
    if (!text_field_desc_valid(desc)) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const libliui_ui_text_field_desc public_desc =
        to_public_text_field(desc);
    return to_expected(libliui_ui_text_field_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
