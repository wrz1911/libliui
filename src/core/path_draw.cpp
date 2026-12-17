#include "internal.hpp"

#include <cmath>
#include <new>

#include "libliui/core/path.h"
#include "path_internal.hpp"
#include "ui/painter.hpp"

namespace {
    bool valid_color(libliui_color color) {
        return std::isfinite(color.r) && std::isfinite(color.g) &&
               std::isfinite(color.b) && std::isfinite(color.a);
    }
} // namespace

extern "C" libliui_result
libliui_core_canvas_fill_path(libliui_core_canvas *canvas,
                              const libliui_core_path *path,
                              libliui_color color) {
    if (canvas == nullptr || !canvas->active || canvas->painter == nullptr ||
        canvas->path_masks == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (path == nullptr || !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const auto mask = canvas->path_masks->get(
            path->path, canvas->scale, canvas->transform);
        if (!mask.has_value()) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        canvas->painter->image(
            libliui::ui::Rect{static_cast<float>(mask->x),
                              static_cast<float>(mask->y),
                              static_cast<float>(mask->width),
                              static_cast<float>(mask->height)},
            mask->texture, 0.0f,
            libliui::ui::Color{color.r, color.g, color.b, color.a});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_stroke_path(libliui_core_canvas *canvas,
                                const libliui_core_path *path,
                                libliui_color color, float width) {
    if (canvas == nullptr || !canvas->active || canvas->painter == nullptr ||
        canvas->path_masks == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (path == nullptr || !valid_color(color) || !std::isfinite(width) ||
        width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const auto mask = canvas->path_masks->get_stroke(
            path->path, width, canvas->scale, canvas->transform);
        if (!mask.has_value()) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        canvas->painter->image(
            libliui::ui::Rect{static_cast<float>(mask->x),
                              static_cast<float>(mask->y),
                              static_cast<float>(mask->width),
                              static_cast<float>(mask->height)},
            mask->texture, 0.0f,
            libliui::ui::Color{color.r, color.g, color.b, color.a});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
