#include "internal.hpp"

#include <cmath>
#include <new>
#include <string_view>

#include "libliui/core/canvas.h"
#include "text/icons.hpp"
#include "ui/painter.hpp"

namespace {

bool valid_canvas(const libliui_core_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->active && canvas->painter != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_color(libliui_color color) noexcept {
    return std::isfinite(color.r) && std::isfinite(color.g) &&
           std::isfinite(color.b) && std::isfinite(color.a);
}

} // namespace

extern "C" libliui_result
libliui_core_register_icon(const char *name,
                           std::uint32_t name_length,
                           const char *svg,
                           std::uint32_t svg_length) {
    if (name == nullptr || name_length == 0 || svg == nullptr || svg_length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return libliui::text::register_icon(
                   std::string_view(name, name_length), std::string_view(svg, svg_length))
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_unregister_icon(const char *name, std::uint32_t name_length) {
    if (name == nullptr || name_length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        (void)libliui::text::unregister_icon(std::string_view(name, name_length));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_get_size(libliui_core_canvas *canvas,
                             float *out_width,
                             float *out_height,
                             float *out_scale) {
    if (out_width == nullptr || out_height == nullptr || out_scale == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    *out_width = canvas->width;
    *out_height = canvas->height;
    *out_scale = canvas->scale;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_canvas_fill_rect(libliui_core_canvas *canvas,
                              libliui_rect rect,
                              libliui_color color,
                              float radius) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(radius) || radius < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    try {
        canvas->painter->rect(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{color.r, color.g, color.b, color.a},
            radius);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_icon(libliui_core_canvas *canvas,
                              const char *name,
                              std::uint32_t name_length,
                              libliui_rect rect,
                              libliui_color color) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (name == nullptr || name_length == 0 || !valid_rect(rect) || !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    try {
        canvas->painter->icon(
            std::string_view(name, name_length),
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{color.r, color.g, color.b, color.a});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_text(libliui_core_canvas *canvas,
                              float x,
                              float baseline,
                              const char *utf8,
                              std::uint32_t utf8_length,
                              const libliui_text_style *style) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (style == nullptr || style->struct_size < sizeof(*style)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (style->flags != 0 || !std::isfinite(style->size) || style->size <= 0.0f ||
        !std::isfinite(x) || !std::isfinite(baseline)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!valid_color(style->color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    try {
        const libliui::ui::TextStyle text_style{
            .size = style->size,
            .color = libliui::ui::Color{style->color.r, style->color.g, style->color.b, style->color.a},
            .features = 0,
            .silhouette = false,
            .face = libliui::text::no_face,
        };
        const std::string_view text = utf8 == nullptr ? std::string_view{} : std::string_view(utf8, utf8_length);
        canvas->painter->text(x, baseline, text, text_style);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
