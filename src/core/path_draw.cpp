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

    bool to_internal_style(const libliui_core_stroke_style *style,
                           libliui::geom::StrokeStyle &out) {
        if (style == nullptr ||
            style->struct_size < sizeof(libliui_core_stroke_style) ||
            !std::isfinite(style->width) || style->width <= 0.0f ||
            !std::isfinite(style->miter_limit) ||
            style->miter_limit < 1.0f) {
            return false;
        }
        switch (style->cap) {
            case LIBLIUI_CORE_STROKE_CAP_BUTT:
                out.cap = libliui::geom::StrokeCap::butt;
                break;
            case LIBLIUI_CORE_STROKE_CAP_ROUND:
                out.cap = libliui::geom::StrokeCap::round;
                break;
            case LIBLIUI_CORE_STROKE_CAP_SQUARE:
                out.cap = libliui::geom::StrokeCap::square;
                break;
            default:
                return false;
        }
        switch (style->join) {
            case LIBLIUI_CORE_STROKE_JOIN_MITER:
                out.join = libliui::geom::StrokeJoin::miter;
                break;
            case LIBLIUI_CORE_STROKE_JOIN_ROUND:
                out.join = libliui::geom::StrokeJoin::round;
                break;
            case LIBLIUI_CORE_STROKE_JOIN_BEVEL:
                out.join = libliui::geom::StrokeJoin::bevel;
                break;
            default:
                return false;
        }
        out.width = style->width;
        out.miter_limit = style->miter_limit;
        return true;
    }

    libliui_result stroke_impl(libliui_core_canvas *canvas,
                                const libliui_core_path *path,
                                libliui_color color,
                                const libliui::geom::StrokeStyle &style) {
        if (canvas == nullptr || !canvas->active ||
            canvas->painter == nullptr || canvas->path_masks == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (path == nullptr || !valid_color(color) ||
            !std::isfinite(style.width) || style.width <= 0.0) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        try {
            const auto mask = canvas->path_masks->get_stroke(
                path->path, style, canvas->scale, canvas->transform);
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
    if (!std::isfinite(width) || width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::geom::StrokeStyle style;
    style.width = width;
    style.cap = libliui::geom::StrokeCap::round;
    style.join = libliui::geom::StrokeJoin::round;
    return stroke_impl(canvas, path, color, style);
}

extern "C" libliui_result
libliui_core_canvas_stroke_path_style(libliui_core_canvas *canvas,
                                      const libliui_core_path *path,
                                      libliui_color color,
                                      const libliui_core_stroke_style *style) {
    libliui::geom::StrokeStyle internal;
    if (!to_internal_style(style, internal)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return stroke_impl(canvas, path, color, internal);
}
