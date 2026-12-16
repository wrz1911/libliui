#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/image.h"

namespace libliui::ui {

struct ImageDesc {
    const core::Texture *texture = nullptr;
    float width = 0.0f;
    float height = 0.0f;
    float radius = 0.0f;
    core::Color tint{1.0f, 1.0f, 1.0f, 1.0f};
};

struct ImageSize {
    float width = 0.0f;
    float height = 0.0f;
};

namespace detail {
inline libliui_ui_image_desc make_image_desc(const ImageDesc &desc) {
    libliui_ui_image_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.texture =
        desc.texture != nullptr ? desc.texture->native_handle() : nullptr;
    public_desc.width = desc.width;
    public_desc.height = desc.height;
    public_desc.radius = desc.radius;
    public_desc.tint = libliui_color{desc.tint.r, desc.tint.g, desc.tint.b,
                                      desc.tint.a};
    return public_desc;
}
} // namespace detail

inline std::expected<ImageSize, Error>
measure_image(const Canvas &canvas, const ImageDesc &desc) {
    const libliui_ui_image_desc public_desc = detail::make_image_desc(desc);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_image_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ImageSize{width, height};
}

inline std::expected<void, Error>
draw_image(const Canvas &canvas, core::Rect rect, const ImageDesc &desc) {
    const libliui_ui_image_desc public_desc = detail::make_image_desc(desc);
    return to_expected(libliui_ui_image_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

} // namespace libliui::ui
