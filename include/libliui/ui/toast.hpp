#pragma once

#include <cstdint>
#include <expected>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/toast.h"

namespace libliui::ui {

struct ToastDesc {
    std::string_view text;
    std::string_view icon;
    bool error = false;
};

struct ToastSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<ToastSize, Error>
measure_toast(const Canvas &canvas, const ToastDesc &desc) {
    libliui_ui_toast_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.text = desc.text.empty() ? nullptr : desc.text.data();
    public_desc.text_length =
        static_cast<std::uint32_t>(desc.text.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.error = desc.error;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_toast_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ToastSize{width, height};
}

inline std::expected<void, Error>
draw_toast(const Canvas &canvas, core::Rect rect, const ToastDesc &desc) {
    libliui_ui_toast_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.text = desc.text.empty() ? nullptr : desc.text.data();
    public_desc.text_length =
        static_cast<std::uint32_t>(desc.text.size());
    public_desc.icon = desc.icon.empty() ? nullptr : desc.icon.data();
    public_desc.icon_length =
        static_cast<std::uint32_t>(desc.icon.size());
    public_desc.error = desc.error;
    return to_expected(libliui_ui_toast_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
