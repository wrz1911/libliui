#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/dialog.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct DialogDesc {
    std::string_view title;
    std::string_view detail;
    std::string_view action;
    std::string_view cancel;
};

struct DialogSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline std::expected<libliui_ui_dialog_desc, Error>
make_dialog_desc(const DialogDesc &desc) {
    const auto too_long = [](std::string_view value) {
        return value.size() > std::numeric_limits<std::uint32_t>::max();
    };
    if (desc.title.empty() || too_long(desc.title) || too_long(desc.detail) ||
        too_long(desc.action) || too_long(desc.cancel)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_dialog_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.title = desc.title.data();
    public_desc.title_length =
        static_cast<std::uint32_t>(desc.title.size());
    public_desc.detail = desc.detail.empty() ? nullptr : desc.detail.data();
    public_desc.detail_length =
        static_cast<std::uint32_t>(desc.detail.size());
    public_desc.action = desc.action.empty() ? nullptr : desc.action.data();
    public_desc.action_length =
        static_cast<std::uint32_t>(desc.action.size());
    public_desc.cancel = desc.cancel.empty() ? nullptr : desc.cancel.data();
    public_desc.cancel_length =
        static_cast<std::uint32_t>(desc.cancel.size());
    return public_desc;
}
} // namespace detail

inline std::expected<DialogSize, Error>
measure_dialog(const Canvas &canvas, const DialogDesc &desc) {
    auto public_desc = detail::make_dialog_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_dialog_measure(
        canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DialogSize{width, height};
}

inline std::expected<void, Error>
draw_dialog(const Canvas &canvas, core::Rect rect, const DialogDesc &desc) {
    auto public_desc = detail::make_dialog_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_dialog_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
