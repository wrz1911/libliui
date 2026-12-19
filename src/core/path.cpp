#include "libliui/core/path.h"

#include <cmath>
#include <cstdint>
#include <new>
#include <limits>

#include "geom/path.hpp"
#include "path_internal.hpp"

namespace {
    bool finite(float x, float y) {
        return std::isfinite(x) && std::isfinite(y);
    }

    bool valid_rect(libliui_rect rect) {
        return std::isfinite(rect.x) && std::isfinite(rect.y) &&
               std::isfinite(rect.width) && std::isfinite(rect.height) &&
               rect.width > 0.0f && rect.height > 0.0f;
    }

    libliui_result map_fill_rule(std::uint32_t rule,
                                 libliui::geom::FillRule &out) {
        switch (rule) {
            case LIBLIUI_CORE_PATH_FILL_NON_ZERO:
                out = libliui::geom::FillRule::non_zero;
                return LIBLIUI_RESULT_OK;
            case LIBLIUI_CORE_PATH_FILL_EVEN_ODD:
                out = libliui::geom::FillRule::even_odd;
                return LIBLIUI_RESULT_OK;
            default:
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
} // namespace

extern "C" libliui_result libliui_core_path_create(libliui_core_path **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    try {
        auto *path = new (std::nothrow) libliui_core_path();
        if (path == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out = path;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_core_path_destroy(libliui_core_path *path) {
    delete path;
}

extern "C" libliui_result libliui_core_path_clear(libliui_core_path *path) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    path->path.clear();
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_path_set_fill_rule(libliui_core_path *path, std::uint32_t rule) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui::geom::FillRule fill_rule;
    const libliui_result mapped = map_fill_rule(rule, fill_rule);
    if (mapped != LIBLIUI_RESULT_OK) {
        return mapped;
    }
    path->path.set_fill_rule(fill_rule);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_path_get_fill_rule(const libliui_core_path *path,
                                std::uint32_t *out) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = path->path.fill_rule() == libliui::geom::FillRule::even_odd
               ? LIBLIUI_CORE_PATH_FILL_EVEN_ODD
               : LIBLIUI_CORE_PATH_FILL_NON_ZERO;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_path_move_to(libliui_core_path *path, float x, float y) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite(x, y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.move_to(x, y) ? LIBLIUI_RESULT_OK
                                        : LIBLIUI_RESULT_INVALID_STATE;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_line_to(libliui_core_path *path, float x, float y) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite(x, y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.line_to(x, y) ? LIBLIUI_RESULT_OK
                                        : LIBLIUI_RESULT_INVALID_STATE;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_quad_to(libliui_core_path *path, float cx, float cy,
                          float x, float y) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite(cx, cy) || !finite(x, y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.quad_to(cx, cy, x, y) ? LIBLIUI_RESULT_OK
                                                : LIBLIUI_RESULT_INVALID_STATE;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_cubic_to(libliui_core_path *path, float c1x, float c1y,
                           float c2x, float c2y, float x, float y) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite(c1x, c1y) || !finite(c2x, c2y) || !finite(x, y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.cubic_to(c1x, c1y, c2x, c2y, x, y)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_STATE;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_arc_to(libliui_core_path *path, float x1, float y1,
                         float x2, float y2, float radius) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite(x1, y1) || !finite(x2, y2) || !std::isfinite(radius) ||
        radius < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.arc_to(x1, y1, x2, y2, radius)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_STATE;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_rect(libliui_core_path *path, libliui_rect rect) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.rect(rect.x, rect.y, rect.width, rect.height)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_ellipse(libliui_core_path *path, float cx, float cy,
                          float radius_x, float radius_y) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite(cx, cy) || !std::isfinite(radius_x) ||
        !std::isfinite(radius_y) || radius_x <= 0.0f ||
        radius_y <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.ellipse(cx, cy, radius_x, radius_y)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_circle(libliui_core_path *path, float cx, float cy,
                         float radius) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite(cx, cy) || !std::isfinite(radius) || radius <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.circle(cx, cy, radius) ? LIBLIUI_RESULT_OK
                                                 : LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_rounded_rect(libliui_core_path *path, libliui_rect rect,
                               float radius) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !std::isfinite(radius) || radius < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.rounded_rect(rect.x, rect.y, rect.width,
                                       rect.height, radius)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_arc(libliui_core_path *path, float cx, float cy,
                      float radius, float start_angle, float sweep_angle) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!finite(cx, cy) || !std::isfinite(radius) || radius <= 0.0f ||
        !std::isfinite(start_angle) || !std::isfinite(sweep_angle) ||
        sweep_angle == 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return path->path.arc(cx, cy, radius, start_angle, sweep_angle)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result libliui_core_path_close(libliui_core_path *path) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    try {
        return path->path.close() ? LIBLIUI_RESULT_OK
                                  : LIBLIUI_RESULT_INVALID_STATE;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_bounds(const libliui_core_path *path, libliui_rect *out) {
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const libliui::geom::Bounds bounds = path->path.bounds();
        if (!bounds.valid) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        *out = libliui_rect{static_cast<float>(bounds.min.x),
                            static_cast<float>(bounds.min.y),
                            static_cast<float>(bounds.max.x - bounds.min.x),
                            static_cast<float>(bounds.max.y - bounds.min.y)};
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_path_contains(const libliui_core_path *path, float x, float y,
                           float tolerance, bool *out_hit) {
    if (out_hit != nullptr) {
        *out_hit = false;
    }
    if (path == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out_hit == nullptr || !finite(x, y) || !std::isfinite(tolerance) ||
        tolerance <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        *out_hit = path->path.contains(
            libliui::geom::Point{static_cast<double>(x),
                                 static_cast<double>(y)},
            static_cast<double>(tolerance));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
