#include "internal.hpp"

#include <cmath>
#include <new>

#include "libliui/core/canvas.h"
#include "ui/painter.hpp"

namespace {
    bool valid_canvas(const libliui_core_canvas *canvas) {
        return canvas != nullptr && canvas->active &&
               canvas->painter != nullptr;
    }

    bool finite_float(float value) {
        return std::isfinite(value);
    }
} // namespace

extern "C" libliui_result libliui_core_canvas_save(
    libliui_core_canvas *canvas) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    try {
        canvas->painter->push_state();
        try {
            canvas->transform_stack.push_back(canvas->transform);
        } catch (...) {
            (void)canvas->painter->pop_state();
            throw;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result libliui_core_canvas_set_draw_observer(
    libliui_core_canvas *canvas,
    libliui_core_canvas_draw_observer_fn observer, void *userdata) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    canvas->draw_observer = observer;
    canvas->draw_observer_userdata = userdata;
    if (observer == nullptr) {
        canvas->painter->set_draw_observer({});
    } else {
        canvas->painter->set_draw_observer(
            [canvas](std::uint32_t kind, libliui::ui::Rect bounds) {
                if (canvas->draw_observer != nullptr) {
                    canvas->draw_observer(
                        canvas->draw_observer_userdata, kind,
                        libliui_rect{bounds.x, bounds.y, bounds.w,
                                     bounds.h});
                }
            });
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_canvas_restore(
    libliui_core_canvas *canvas) {
    if (!valid_canvas(canvas) || canvas->transform_stack.empty()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!canvas->painter->pop_state()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    canvas->transform = canvas->transform_stack.back();
    canvas->transform_stack.pop_back();
    canvas->clip_depth =
        static_cast<std::uint32_t>(canvas->painter->clip_depth());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_canvas_translate(
    libliui_core_canvas *canvas, float x, float y) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite_float(x) || !finite_float(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    canvas->transform = canvas->transform.concat(
        libliui::geom::Affine::translation(x, y));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_canvas_scale(
    libliui_core_canvas *canvas, float x, float y) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite_float(x) || !finite_float(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    canvas->transform = canvas->transform.concat(
        libliui::geom::Affine::scaling(x, y));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_canvas_rotate(
    libliui_core_canvas *canvas, float radians) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite_float(radians)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    canvas->transform = canvas->transform.concat(
        libliui::geom::Affine::rotation(radians));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_canvas_set_alpha(
    libliui_core_canvas *canvas, float alpha) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite_float(alpha) || alpha < 0.0f || alpha > 1.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    canvas->painter->set_alpha(alpha);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_canvas_get_alpha(
    const libliui_core_canvas *canvas, float *out_alpha) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out_alpha == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_alpha = canvas->painter->alpha();
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_core_canvas_get_transform(
    const libliui_core_canvas *canvas, libliui_core_matrix *out_matrix) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out_matrix == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui::geom::Affine &transform = canvas->transform;
    *out_matrix = libliui_core_matrix{
        static_cast<float>(transform.xx), static_cast<float>(transform.xy),
        static_cast<float>(transform.yx), static_cast<float>(transform.yy),
        static_cast<float>(transform.tx), static_cast<float>(transform.ty)};
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_canvas_get_layer_depth(const libliui_core_canvas *canvas,
                                    uint32_t *out_depth) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out_depth == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_depth = static_cast<uint32_t>(canvas->layer_stack.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_canvas_get_clip_depth(const libliui_core_canvas *canvas,
                                   uint32_t *out_depth) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out_depth == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_depth = canvas->clip_depth +
                 static_cast<uint32_t>(canvas->path_clip_layers.size());
    return LIBLIUI_RESULT_OK;
}
