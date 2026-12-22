#include "internal.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <new>
#include <span>
#include <vector>

#include "image_internal.hpp"
#include "gfx/color.hpp"
#include "gradient_internal.hpp"
#include "geom/stroke.hpp"
#include "material_internal.hpp"
#include "libliui/core/layer.h"
#include "libliui/core/layer.h"
#include "libliui/core/path.h"
#include "path_internal.hpp"
#include "ui/painter.hpp"

namespace {
    struct PaintData {
        bool gradient = false;
        bool radial = false;
        bool conic = false;
        libliui_color color{};
        libliui_color color2{};
        float x0 = 0.0f;
        float y0 = 0.0f;
        float x1 = 0.0f;
        float y1 = 0.0f;
        float radius = 0.0f;
        float start_angle = 0.0f;
        const libliui_core_texture *image = nullptr;
        const libliui_core_image *image_object = nullptr;
        const libliui_core_material *material = nullptr;
        bool image_tile = false;
        bool image_tile_x = false;
        bool image_tile_y = false;
        bool pattern = false;
        std::array<float, 6> pattern_matrix{
            1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
        std::uint32_t pattern_repeat = 0;
        const libliui_core_gradient *gradient_object = nullptr;
        std::uint32_t blend = 0;
        std::uint32_t filter = 0;
        float filter_radius = 0.0f;
        std::array<float, 20> color_matrix{};
        libliui_color shadow_color{};
        float shadow_offset_x = 0.0f;
        float shadow_offset_y = 0.0f;
        float shadow_blur = 0.0f;
    };

    bool valid_color(libliui_color color) {
        return std::isfinite(color.r) && std::isfinite(color.g) &&
               std::isfinite(color.b) && std::isfinite(color.a);
    }

    bool to_internal_paint(const libliui_core_paint *paint, PaintData &out) {
        constexpr std::size_t kPaintBaseSize =
            offsetof(libliui_core_paint, radius);
        if (paint == nullptr || paint->struct_size < kPaintBaseSize) {
            return false;
        }
        out.blend =
            (paint->flags & 3u) |
            ((paint->flags & LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH) != 0u
                 ? 4u
                 : 0u) |
            ((paint->flags & LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2) != 0u
                 ? 8u
                 : 0u);
        out.filter = (paint->flags >> 2) & 7u;
        out.image_tile =
            (paint->flags & LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE) != 0u;
        out.image_tile_x =
            (paint->flags & LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X) != 0u;
        out.image_tile_y =
            (paint->flags & LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_Y) != 0u;
        out.pattern =
            (paint->flags & LIBLIUI_CORE_PAINT_FLAG_PATTERN) != 0u;
        if (out.pattern) {
            constexpr std::size_t kPaintPatternSize =
                offsetof(libliui_core_paint, pattern_repeat) +
                sizeof(paint->pattern_repeat);
            if (paint->struct_size < kPaintPatternSize ||
                paint->pattern_repeat >
                    LIBLIUI_CORE_PATTERN_NO_REPEAT) {
                return false;
            }
            out.pattern_repeat = paint->pattern_repeat;
            for (std::size_t i = 0; i < out.pattern_matrix.size(); ++i) {
                if (!std::isfinite(paint->pattern_matrix[i])) {
                    return false;
                }
                out.pattern_matrix[i] = paint->pattern_matrix[i];
            }
            bool any_matrix = false;
            for (const float value : out.pattern_matrix) {
                any_matrix = any_matrix || value != 0.0f;
            }
            if (!any_matrix) {
                out.pattern_matrix = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                      0.0f};
            }
        }
        out.conic = false;
        if (out.filter > LIBLIUI_CORE_PAINT_FILTER_GLOW) {
            return false;
        }
        if (out.blend > LIBLIUI_CORE_PAINT_BLEND_COPY) {
            return false;
        }
        if (out.filter == LIBLIUI_CORE_PAINT_FILTER_BLUR) {
            constexpr std::size_t kPaintFilterSize =
                offsetof(libliui_core_paint, filter_radius) +
                sizeof(paint->filter_radius);
            if (paint->struct_size < kPaintFilterSize ||
                !std::isfinite(paint->filter_radius) ||
                paint->filter_radius < 0.0f) {
                return false;
            }
            out.filter_radius = paint->filter_radius;
        }
        if (out.filter == LIBLIUI_CORE_PAINT_FILTER_COLOR_MATRIX) {
            constexpr std::size_t kPaintColorMatrixSize =
                offsetof(libliui_core_paint, color_matrix) +
                sizeof(paint->color_matrix);
            if (paint->struct_size < kPaintColorMatrixSize) {
                return false;
            }
            for (std::size_t i = 0; i < out.color_matrix.size(); ++i) {
                if (!std::isfinite(paint->color_matrix[i])) {
                    return false;
                }
                out.color_matrix[i] = paint->color_matrix[i];
            }
        }
        if (out.filter == LIBLIUI_CORE_PAINT_FILTER_SHADOW ||
            out.filter == LIBLIUI_CORE_PAINT_FILTER_GLOW) {
            constexpr std::size_t kPaintShadowSize =
                offsetof(libliui_core_paint, shadow) +
                sizeof(paint->shadow);
            if (paint->struct_size < kPaintShadowSize ||
                !valid_color(paint->shadow.color) ||
                !std::isfinite(paint->shadow.offset_x) ||
                !std::isfinite(paint->shadow.offset_y) ||
                !std::isfinite(paint->shadow.blur) ||
                paint->shadow.blur < 0.0f) {
                return false;
            }
            out.shadow_color = paint->shadow.color;
            out.shadow_offset_x = paint->shadow.offset_x;
            out.shadow_offset_y = paint->shadow.offset_y;
            out.shadow_blur = paint->shadow.blur;
        }
        constexpr std::size_t kPaintGradientSize =
            offsetof(libliui_core_paint, gradient_object) +
            sizeof(paint->gradient_object);
        if (paint->struct_size >= kPaintGradientSize) {
            out.gradient_object = paint->gradient_object;
        } else {
            out.gradient_object = nullptr;
        }
        if (out.gradient_object != nullptr &&
            paint->kind != LIBLIUI_CORE_PAINT_LINEAR_GRADIENT &&
            paint->kind != LIBLIUI_CORE_PAINT_RADIAL_GRADIENT &&
            paint->kind != LIBLIUI_CORE_PAINT_CONIC_GRADIENT) {
            return false;
        }
        switch (paint->kind) {
            case LIBLIUI_CORE_PAINT_SOLID:
                if (!valid_color(paint->color)) {
                    return false;
                }
                out.color = paint->color;
                out.gradient = false;
                out.radial = false;
                out.image = nullptr;
                out.image_object = nullptr;
                out.material = nullptr;
                return true;
            case LIBLIUI_CORE_PAINT_LINEAR_GRADIENT:
                if (!valid_color(paint->color) ||
                    !valid_color(paint->color2) ||
                    !std::isfinite(paint->x0) || !std::isfinite(paint->y0) ||
                    !std::isfinite(paint->x1) || !std::isfinite(paint->y1)) {
                    return false;
                }
                out.color = paint->color;
                out.color2 = paint->color2;
                out.x0 = paint->x0;
                out.y0 = paint->y0;
                out.x1 = paint->x1;
                out.y1 = paint->y1;
                out.gradient = true;
                out.radial = false;
                out.image = nullptr;
                out.image_object = nullptr;
                out.material = nullptr;
                return true;
            case LIBLIUI_CORE_PAINT_RADIAL_GRADIENT:
                if (paint->struct_size <
                        offsetof(libliui_core_paint, image) ||
                    !valid_color(paint->color) ||
                    !valid_color(paint->color2) ||
                    !std::isfinite(paint->x0) || !std::isfinite(paint->y0) ||
                    !std::isfinite(paint->radius) || paint->radius <= 0.0f) {
                    return false;
                }
                out.color = paint->color;
                out.color2 = paint->color2;
                out.x0 = paint->x0;
                out.y0 = paint->y0;
                out.radius = paint->radius;
                out.gradient = true;
                out.radial = true;
                out.conic = false;
                out.image = nullptr;
                out.image_object = nullptr;
                out.material = nullptr;
                return true;
            case LIBLIUI_CORE_PAINT_CONIC_GRADIENT: {
                constexpr std::size_t kPaintConicSize =
                    offsetof(libliui_core_paint, start_angle) +
                    sizeof(paint->start_angle);
                if (paint->struct_size < kPaintConicSize ||
                    !valid_color(paint->color) ||
                    !valid_color(paint->color2) ||
                    !std::isfinite(paint->x0) ||
                    !std::isfinite(paint->y0) ||
                    !std::isfinite(paint->start_angle)) {
                    return false;
                }
                out.color = paint->color;
                out.color2 = paint->color2;
                out.x0 = paint->x0;
                out.y0 = paint->y0;
                out.start_angle = paint->start_angle;
                out.gradient = true;
                out.radial = false;
                out.conic = true;
                out.image = nullptr;
                out.image_object = nullptr;
                out.material = nullptr;
                return true;
            }
            case LIBLIUI_CORE_PAINT_MATERIAL: {
                constexpr std::size_t kPaintMaterialSize =
                    offsetof(libliui_core_paint, material_object) +
                    sizeof(paint->material_object);
                if (paint->struct_size < kPaintMaterialSize ||
                    paint->material_object == nullptr) {
                    return false;
                }
                out.material = paint->material_object;
                out.gradient = false;
                out.radial = false;
                out.image = nullptr;
                out.image_object = nullptr;
                return true;
            }
            case LIBLIUI_CORE_PAINT_IMAGE: {
                constexpr std::size_t kPaintImageSize =
                    offsetof(libliui_core_paint, image_object);
                if (paint->struct_size < kPaintImageSize ||
                    !valid_color(paint->color) ||
                    !std::isfinite(paint->x0) || !std::isfinite(paint->y0) ||
                    !std::isfinite(paint->x1) || !std::isfinite(paint->y1) ||
                    (!out.pattern && (paint->x1 <= paint->x0 ||
                                      paint->y1 <= paint->y0))) {
                    return false;
                }
                const libliui_core_image *image_object = nullptr;
                const libliui_core_texture *image = paint->image;
                constexpr std::size_t kPaintImageObjectSize =
                    offsetof(libliui_core_paint, image_object) +
                    sizeof(paint->image_object);
                if (paint->struct_size >= kPaintImageObjectSize &&
                    paint->image_object != nullptr) {
                    image_object = paint->image_object;
                    image = nullptr;
                }
                if (image_object == nullptr && image == nullptr) {
                    return false;
                }
                if (out.pattern && image_object == nullptr) {
                    return false;
                }
                if (out.pattern) {
                    const float xx = out.pattern_matrix[0];
                    const float xy = out.pattern_matrix[1];
                    const float yx = out.pattern_matrix[2];
                    const float yy = out.pattern_matrix[3];
                    const double det =
                        static_cast<double>(xx) * yy -
                        static_cast<double>(xy) * yx;
                    if (!std::isfinite(det) || std::abs(det) < 1.0e-12) {
                        return false;
                    }
                }
                out.color = paint->color;
                out.x0 = paint->x0;
                out.y0 = paint->y0;
                out.x1 = paint->x1;
                out.y1 = paint->y1;
                out.image = image;
                out.image_object = image_object;
                out.material = nullptr;
                out.gradient = false;
                out.radial = false;
                return true;
            }
            default:
                return false;
        }
    }

    bool to_internal_style(const libliui_core_stroke_style *style,
                           libliui::geom::StrokeStyle &out) {
        constexpr std::size_t base_size =
            offsetof(libliui_core_stroke_style, miter_limit) +
            sizeof(float);
        if (style == nullptr ||
            style->struct_size < base_size ||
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
        out.dashes.clear();
        out.dash_offset = 0.0;
        if (style->struct_size >= sizeof(libliui_core_stroke_style)) {
            if (!std::isfinite(style->dash_offset)) {
                return false;
            }
            out.dash_offset = style->dash_offset;
            if (style->dash_count > 0) {
                if (style->dashes == nullptr) {
                    return false;
                }
                out.dashes.reserve(style->dash_count);
                for (std::uint32_t i = 0; i < style->dash_count; ++i) {
                    const float value = style->dashes[i];
                    if (!std::isfinite(value) || value <= 0.0f) {
                        return false;
                    }
                    out.dashes.push_back(static_cast<double>(value));
                }
                if (out.dashes.size() % 2u != 0u) {
                    const std::vector<double> copy = out.dashes;
                    out.dashes.insert(out.dashes.end(), copy.begin(),
                                      copy.end());
                }
            }
        }
        return true;
    }

    bool canvas_ready(const libliui_core_canvas *canvas) {
        return canvas != nullptr && canvas->active &&
               canvas->painter != nullptr && canvas->path_masks != nullptr;
    }

    bool gradient_ready(const libliui_core_canvas *canvas,
                        const libliui_core_gradient *gradient,
                        libliui::gfx::TextureId &texture) {
        if (canvas == nullptr || canvas->renderer == nullptr ||
            gradient == nullptr || gradient->renderer != canvas->renderer ||
            !gradient->texture_ready ||
            gradient->generation != canvas->renderer->generation()) {
            return false;
        }
        texture = gradient->texture;
        return true;
    }

    bool draw_mask(libliui_core_canvas *canvas,
                   const libliui::ui::PathMaskTexture &mask,
                   const PaintData &paint) {
        const libliui::ui::Rect rect{
            static_cast<float>(mask.x), static_cast<float>(mask.y),
            static_cast<float>(mask.width), static_cast<float>(mask.height)};
        const libliui::ui::Color start{paint.color.r, paint.color.g,
                                       paint.color.b, paint.color.a};
        const libliui::ui::Color end{paint.color2.r, paint.color2.g,
                                     paint.color2.b, paint.color2.a};
        bool use_gradient_lut = false;
        libliui::gfx::TextureId gradient_lut = 0;
        if (paint.gradient_object != nullptr) {
            if (!gradient_ready(canvas, paint.gradient_object,
                                gradient_lut)) {
                return false;
            }
            use_gradient_lut = true;
        }
        if (paint.gradient && (paint.radial || paint.conic)) {
            const libliui::geom::Affine &transform = canvas->transform;
            const double det = transform.xx * transform.yy -
                               transform.xy * transform.yx;
            if (!std::isfinite(det) || std::abs(det) < 1.0e-12 ||
                !std::isfinite(canvas->scale) || canvas->scale == 0.0f) {
                return false;
            }
            const double inv_scale = 1.0 / canvas->scale;
            const double inv_xx = transform.yy / det * inv_scale;
            const double inv_xy = -transform.xy / det * inv_scale;
            const double inv_yx = -transform.yx / det * inv_scale;
            const double inv_yy = transform.xx / det * inv_scale;
            const libliui::geom::Point center = transform.apply(
                libliui::geom::Point{paint.x0, paint.y0});
            if (paint.conic) {
                if (use_gradient_lut) {
                    canvas->painter->mask_conic_gradient_lut(
                        rect, mask.texture, gradient_lut,
                        static_cast<float>(center.x),
                        static_cast<float>(center.y), paint.start_angle,
                        static_cast<float>(inv_xx),
                        static_cast<float>(inv_xy),
                        static_cast<float>(inv_yx),
                        static_cast<float>(inv_yy), paint.blend);
                } else {
                    canvas->painter->mask_conic_gradient(
                        rect, mask.texture, start, end,
                        static_cast<float>(center.x),
                        static_cast<float>(center.y), paint.start_angle,
                        static_cast<float>(inv_xx),
                        static_cast<float>(inv_xy),
                        static_cast<float>(inv_yx),
                        static_cast<float>(inv_yy), paint.blend);
                }
            } else if (use_gradient_lut) {
                canvas->painter->mask_radial_gradient_lut(
                    rect, mask.texture, gradient_lut,
                    static_cast<float>(center.x),
                    static_cast<float>(center.y), paint.radius,
                    static_cast<float>(inv_xx),
                    static_cast<float>(inv_xy),
                    static_cast<float>(inv_yx),
                    static_cast<float>(inv_yy), paint.blend);
            } else {
                canvas->painter->mask_radial_gradient(
                    rect, mask.texture, start, end,
                    static_cast<float>(center.x),
                    static_cast<float>(center.y), paint.radius,
                    static_cast<float>(inv_xx),
                    static_cast<float>(inv_xy),
                    static_cast<float>(inv_yx),
                    static_cast<float>(inv_yy), paint.blend);
            }
        } else if (paint.image_object != nullptr || paint.image != nullptr) {
            const libliui::gfx::TextureId image_id =
                paint.image_object != nullptr ? paint.image_object->id
                                              : paint.image->id;
            const std::uint32_t image_color_space =
                paint.image_object != nullptr
                    ? paint.image_object->color_space
                    : paint.image->color_space;
            libliui::gfx::Renderer *image_renderer =
                paint.image_object != nullptr ? paint.image_object->renderer
                                              : paint.image->renderer;
            const std::uint64_t image_generation =
                paint.image_object != nullptr
                    ? paint.image_object->generation
                    : 0;
            if (image_renderer != canvas->renderer || image_id == 0 ||
                (paint.image_object != nullptr &&
                 image_generation != image_renderer->generation()) ||
                (paint.image != nullptr &&
                 paint.image->generation !=
                     image_renderer->generation())) {
                return false;
            }
            if (paint.pattern) {
                if (paint.image_object == nullptr ||
                    !std::isfinite(canvas->scale) ||
                    canvas->scale == 0.0f) {
                    return false;
                }
                const float xx = paint.pattern_matrix[0];
                const float xy = paint.pattern_matrix[1];
                const float yx = paint.pattern_matrix[2];
                const float yy = paint.pattern_matrix[3];
                const double pattern_det =
                    static_cast<double>(xx) * yy -
                    static_cast<double>(xy) * yx;
                if (!std::isfinite(pattern_det) ||
                    std::abs(pattern_det) < 1.0e-12) {
                    return false;
                }
                const double inv_scale = 1.0 / canvas->scale;
                const double inv_xx =
                    yy / pattern_det * inv_scale;
                const double inv_xy =
                    -xy / pattern_det * inv_scale;
                const double inv_yx =
                    -yx / pattern_det * inv_scale;
                const double inv_yy =
                    xx / pattern_det * inv_scale;
                canvas->painter->mask_pattern(
                    rect, mask.texture, image_id, start,
                    static_cast<float>(
                        paint.image_object->width),
                    static_cast<float>(
                        paint.image_object->height),
                    paint.pattern_matrix[4],
                    paint.pattern_matrix[5],
                    static_cast<float>(inv_xx),
                    static_cast<float>(inv_xy),
                    static_cast<float>(inv_yx),
                    static_cast<float>(inv_yy), paint.blend,
                    image_color_space, paint.pattern_repeat);
                return true;
            }
            const libliui::geom::Affine &transform = canvas->transform;
            const double det = transform.xx * transform.yy -
                               transform.xy * transform.yx;
            if (!std::isfinite(det) || std::abs(det) < 1.0e-12 ||
                !std::isfinite(canvas->scale) || canvas->scale == 0.0f) {
                return false;
            }
            const double inv_scale = 1.0 / canvas->scale;
            const double inv_xx = transform.yy / det * inv_scale;
            const double inv_xy = -transform.xy / det * inv_scale;
            const double inv_yx = -transform.yx / det * inv_scale;
            const double inv_yy = transform.xx / det * inv_scale;
            const libliui::geom::Point origin =
                transform.apply(libliui::geom::Point{0.0, 0.0});
            canvas->painter->mask_image(
                rect, mask.texture, image_id, start, paint.x0,
                paint.y0, paint.x1, paint.y1,
                static_cast<float>(origin.x), static_cast<float>(origin.y),
                static_cast<float>(inv_xx), static_cast<float>(inv_xy),
                static_cast<float>(inv_yx), static_cast<float>(inv_yy),
                paint.blend, image_color_space, paint.image_tile,
                paint.image_tile_x, paint.image_tile_y);
        } else if (paint.gradient) {
            const libliui::geom::Point from = canvas->transform.apply(
                libliui::geom::Point{paint.x0, paint.y0});
            const libliui::geom::Point to = canvas->transform.apply(
                libliui::geom::Point{paint.x1, paint.y1});
            if (use_gradient_lut) {
                canvas->painter->mask_gradient_lut(
                    rect, mask.texture, gradient_lut,
                    static_cast<float>(from.x), static_cast<float>(from.y),
                    static_cast<float>(to.x), static_cast<float>(to.y),
                    paint.blend);
            } else {
                canvas->painter->mask_gradient(
                    rect, mask.texture, start, end,
                    static_cast<float>(from.x), static_cast<float>(from.y),
                    static_cast<float>(to.x), static_cast<float>(to.y),
                    paint.blend);
            }
        } else {
            canvas->painter->image(rect, mask.texture, 0.0f, start,
                                   {0.0f, 0.0f, 1.0f, 1.0f}, false, 0.0f,
                                   true, paint.blend);
        }
        return true;
    }

    libliui_result fill_material_impl(libliui_core_canvas *canvas,
                                      const libliui_core_path *path,
                                      const libliui_core_material *material,
                                      std::uint32_t blend) {
        if (!canvas_ready(canvas) || material == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (material->renderer != canvas->renderer || material->id == 0 ||
            material->generation != canvas->renderer->generation()) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        libliui_core_layer *layer = nullptr;
        libliui_result result = libliui_core_layer_create(canvas, &layer);
        if (result != LIBLIUI_RESULT_OK || layer == nullptr) {
            return result == LIBLIUI_RESULT_OK ? LIBLIUI_RESULT_INVALID_STATE
                                               : result;
        }
        result = libliui_core_layer_set_mask(layer, path);
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_layer_set_material(layer, material);
        }
        if (result == LIBLIUI_RESULT_OK && blend != 0) {
            result = libliui_core_layer_set_blend(
                layer, static_cast<libliui_core_layer_blend>(blend));
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_canvas_begin_layer(canvas, layer);
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_canvas_fill_path(
                canvas, path, libliui_color{1.0f, 1.0f, 1.0f, 1.0f});
            const libliui_result ended =
                libliui_core_canvas_end_layer(canvas);
            if (result == LIBLIUI_RESULT_OK) {
                result = ended;
            }
        }
        libliui_core_layer_destroy(layer);
        return result;
    }

    template <typename Draw>
    libliui_result full_canvas_blend_impl(libliui_core_canvas *canvas,
                                          std::uint32_t blend,
                                          Draw &&draw) {
        libliui_core_layer *layer = nullptr;
        libliui_result result = libliui_core_layer_create(canvas, &layer);
        if (result != LIBLIUI_RESULT_OK || layer == nullptr) {
            return result == LIBLIUI_RESULT_OK ? LIBLIUI_RESULT_INVALID_STATE
                                               : result;
        }
        result = libliui_core_layer_set_blend(
            layer, static_cast<libliui_core_layer_blend>(blend));
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_canvas_begin_layer(canvas, layer);
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = draw();
            const libliui_result ended =
                libliui_core_canvas_end_layer(canvas);
            if (result == LIBLIUI_RESULT_OK) {
                result = ended;
            }
        }
        libliui_core_layer_destroy(layer);
        return result;
    }

    template <typename Draw>
    libliui_result paint_filter_impl(libliui_core_canvas *canvas,
                                      const PaintData &paint,
                                      Draw &&draw) {
        if (paint.filter == LIBLIUI_CORE_PAINT_FILTER_NONE) {
            if (paint.blend < 8) {
                return draw(paint);
            }
            return full_canvas_blend_impl(
                canvas, paint.blend, [&] {
                    PaintData inner = paint;
                    inner.blend = 0;
                    return draw(inner);
                });
        }
        if (paint.filter == LIBLIUI_CORE_PAINT_FILTER_SHADOW ||
            paint.filter == LIBLIUI_CORE_PAINT_FILTER_GLOW) {
            libliui_core_layer *outer = nullptr;
            libliui_result result =
                libliui_core_layer_create(canvas, &outer);
            if (result != LIBLIUI_RESULT_OK || outer == nullptr) {
                return result == LIBLIUI_RESULT_OK
                           ? LIBLIUI_RESULT_INVALID_STATE
                           : result;
            }
            bool outer_active = false;
            if (paint.blend != 0) {
                result = libliui_core_layer_set_blend(
                    outer,
                    static_cast<libliui_core_layer_blend>(paint.blend));
            }
            if (result == LIBLIUI_RESULT_OK) {
                result = libliui_core_canvas_begin_layer(canvas, outer);
                outer_active = result == LIBLIUI_RESULT_OK;
            }
            libliui_core_layer *shadow = nullptr;
            if (result == LIBLIUI_RESULT_OK) {
                result = libliui_core_layer_create(canvas, &shadow);
                if (result == LIBLIUI_RESULT_OK && shadow == nullptr) {
                    result = LIBLIUI_RESULT_INVALID_STATE;
                }
            }
            bool shadow_active = false;
            if (result == LIBLIUI_RESULT_OK &&
                paint.shadow_blur > 0.0f) {
                result = libliui_core_layer_set_blur(
                    shadow, paint.shadow_blur);
            }
            if (result == LIBLIUI_RESULT_OK) {
                result = libliui_core_canvas_begin_layer(canvas, shadow);
                shadow_active = result == LIBLIUI_RESULT_OK;
            }
            if (result == LIBLIUI_RESULT_OK &&
                paint.filter == LIBLIUI_CORE_PAINT_FILTER_SHADOW &&
                (paint.shadow_offset_x != 0.0f ||
                 paint.shadow_offset_y != 0.0f)) {
                result = libliui_core_canvas_translate(
                    canvas, paint.shadow_offset_x,
                    paint.shadow_offset_y);
            }
            if (result == LIBLIUI_RESULT_OK) {
                PaintData colored = paint;
                colored.blend = 0;
                colored.filter = LIBLIUI_CORE_PAINT_FILTER_COLOR_MATRIX;
                colored.filter_radius = 0.0f;
                const std::array<float, 3> working =
                    libliui::gfx::working_from_srgb(
                        {paint.shadow_color.r, paint.shadow_color.g,
                         paint.shadow_color.b});
                colored.color_matrix = {
                    0.0f, 0.0f, 0.0f, 0.0f, working[0],
                    0.0f, 0.0f, 0.0f, 0.0f, working[1],
                    0.0f, 0.0f, 0.0f, 0.0f, working[2],
                    0.0f, 0.0f, 0.0f, paint.shadow_color.a, 0.0f};
                result = draw(colored);
            }
            if (shadow_active) {
                const libliui_result ended =
                    libliui_core_canvas_end_layer(canvas);
                if (result == LIBLIUI_RESULT_OK) {
                    result = ended;
                }
            }
            if (shadow != nullptr) {
                libliui_core_layer_destroy(shadow);
            }
            if (result == LIBLIUI_RESULT_OK) {
                PaintData original = paint;
                original.blend = 0;
                original.filter = LIBLIUI_CORE_PAINT_FILTER_NONE;
                original.filter_radius = 0.0f;
                result = draw(original);
            }
            if (outer_active) {
                const libliui_result ended =
                    libliui_core_canvas_end_layer(canvas);
                if (result == LIBLIUI_RESULT_OK) {
                    result = ended;
                }
            }
            libliui_core_layer_destroy(outer);
            return result;
        }
        if (paint.filter != LIBLIUI_CORE_PAINT_FILTER_BLUR &&
            paint.filter != LIBLIUI_CORE_PAINT_FILTER_COLOR_MATRIX) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        libliui_core_layer *layer = nullptr;
        libliui_result result = libliui_core_layer_create(canvas, &layer);
        if (result != LIBLIUI_RESULT_OK || layer == nullptr) {
            return result == LIBLIUI_RESULT_OK ? LIBLIUI_RESULT_INVALID_STATE
                                               : result;
        }
        libliui::gfx::MaterialId material_id = 0;
        struct MaterialCleanup {
            libliui::gfx::Renderer *renderer = nullptr;
            libliui::gfx::MaterialId id = 0;
            ~MaterialCleanup() {
                if (renderer != nullptr && id != 0) {
                    renderer->defer_destroy_material(id);
                }
            }
        } material_cleanup{canvas->renderer, 0};
        if (paint.filter == LIBLIUI_CORE_PAINT_FILTER_BLUR) {
            result = libliui_core_layer_set_blur(layer, paint.filter_radius);
        } else {
            material_id = canvas->renderer->create_color_matrix_material();
            if (material_id == 0) {
                result = LIBLIUI_RESULT_INVALID_STATE;
            }
            if (result == LIBLIUI_RESULT_OK) {
                material_cleanup.id = material_id;
                const auto &m = paint.color_matrix;
                const std::array<float, 20> ubo{
                    m[0], m[1], m[2], m[3], m[5], m[6], m[7], m[8],
                    m[10], m[11], m[12], m[13], m[15], m[16], m[17],
                    m[18], m[4], m[9], m[14], m[19]};
                if (!canvas->renderer->set_material_uniform_buffer(
                        material_id, std::span<const float>(ubo))) {
                    result = LIBLIUI_RESULT_INVALID_STATE;
                }
            }
            if (result == LIBLIUI_RESULT_OK) {
                libliui_core_material material{};
                material.renderer = canvas->renderer;
                material.generation = canvas->renderer->generation();
                material.id = material_id;
                result = libliui_core_layer_set_material(layer, &material);
            }
        }
        if (result == LIBLIUI_RESULT_OK && paint.blend != 0) {
            result = libliui_core_layer_set_blend(
                layer, static_cast<libliui_core_layer_blend>(paint.blend));
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_canvas_begin_layer(canvas, layer);
        }
        if (result == LIBLIUI_RESULT_OK) {
            PaintData inner = paint;
            inner.blend = 0;
            inner.filter = 0;
            inner.filter_radius = 0.0f;
            result = draw(inner);
            const libliui_result ended =
                libliui_core_canvas_end_layer(canvas);
            if (result == LIBLIUI_RESULT_OK) {
                result = ended;
            }
        }
        libliui_core_layer_destroy(layer);
        return result;
    }

    libliui_result fill_impl(libliui_core_canvas *canvas,
                              const libliui_core_path *path,
                              const PaintData &paint) {
        if (!canvas_ready(canvas)) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (path == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (paint.filter != LIBLIUI_CORE_PAINT_FILTER_NONE) {
            return paint_filter_impl(canvas, paint, [&](const PaintData &inner) {
                return fill_impl(canvas, path, inner);
            });
        }
        if (paint.material != nullptr) {
            return fill_material_impl(canvas, path, paint.material,
                                      paint.blend);
        }
        if (paint.blend >= 8) {
            return paint_filter_impl(
                canvas, paint, [&](const PaintData &inner) {
                    return fill_impl(canvas, path, inner);
                });
        }
        try {
            const auto mask = canvas->path_masks->get(
                path->path, canvas->scale, canvas->transform);
            if (!mask.has_value()) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            if (!draw_mask(canvas, *mask, paint)) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            return LIBLIUI_RESULT_OK;
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }

    libliui_result stroke_impl(libliui_core_canvas *canvas,
                                const libliui_core_path *path,
                                const PaintData &paint,
                                const libliui::geom::StrokeStyle &style) {
        if (!canvas_ready(canvas)) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (path == nullptr || !std::isfinite(style.width) ||
            style.width <= 0.0) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (paint.filter != LIBLIUI_CORE_PAINT_FILTER_NONE) {
            return paint_filter_impl(canvas, paint, [&](const PaintData &inner) {
                return stroke_impl(canvas, path, inner, style);
            });
        }
        if (paint.material != nullptr) {
            try {
                const double effective_scale =
                    canvas->scale *
                    std::max(canvas->transform.max_scale(), 1.0e-6);
                const double tolerance =
                    std::max(0.0001, 0.25 / effective_scale);
                libliui_core_path outline;
                outline.path = libliui::geom::build_stroke_outline(
                    path->path, style, tolerance);
                return fill_material_impl(canvas, &outline, paint.material,
                                          paint.blend);
            } catch (const std::bad_alloc &) {
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            } catch (...) {
                return LIBLIUI_RESULT_INTERNAL;
            }
        }
        if (paint.blend >= 8) {
            return paint_filter_impl(
                canvas, paint, [&](const PaintData &inner) {
                    return stroke_impl(canvas, path, inner, style);
                });
        }
        try {
            const auto mask = canvas->path_masks->get_stroke(
                path->path, style, canvas->scale, canvas->transform);
            if (!mask.has_value()) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            if (!draw_mask(canvas, *mask, paint)) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            return LIBLIUI_RESULT_OK;
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }

    PaintData solid_paint(libliui_color color) {
        PaintData paint;
        paint.color = color;
        return paint;
    }
} // namespace

extern "C" libliui_result
libliui_core_canvas_fill_path(libliui_core_canvas *canvas,
                              const libliui_core_path *path,
                              libliui_color color) {
    if (!valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return fill_impl(canvas, path, solid_paint(color));
}

extern "C" libliui_result
libliui_core_canvas_fill_path_paint(libliui_core_canvas *canvas,
                                    const libliui_core_path *path,
                                    const libliui_core_paint *paint) {
    PaintData internal_paint;
    if (!to_internal_paint(paint, internal_paint)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return fill_impl(canvas, path, internal_paint);
}

extern "C" libliui_result
libliui_core_canvas_stroke_path(libliui_core_canvas *canvas,
                                const libliui_core_path *path,
                                libliui_color color, float width) {
    if (!valid_color(color) || !std::isfinite(width) || width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::geom::StrokeStyle style;
    style.width = width;
    style.cap = libliui::geom::StrokeCap::round;
    style.join = libliui::geom::StrokeJoin::round;
    return stroke_impl(canvas, path, solid_paint(color), style);
}

extern "C" libliui_result
libliui_core_canvas_stroke_path_style(libliui_core_canvas *canvas,
                                      const libliui_core_path *path,
                                      libliui_color color,
                                      const libliui_core_stroke_style *style) {
    if (!valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::geom::StrokeStyle internal;
    try {
        if (!to_internal_style(style, internal)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    return stroke_impl(canvas, path, solid_paint(color), internal);
}

extern "C" libliui_result
libliui_core_canvas_stroke_path_paint(libliui_core_canvas *canvas,
                                      const libliui_core_path *path,
                                      const libliui_core_paint *paint,
                                      const libliui_core_stroke_style *style) {
    PaintData internal_paint;
    if (!to_internal_paint(paint, internal_paint)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::geom::StrokeStyle internal_style;
    try {
        if (!to_internal_style(style, internal_style)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    return stroke_impl(canvas, path, internal_paint, internal_style);
}

extern "C" libliui_result
libliui_core_canvas_push_clip_path(libliui_core_canvas *canvas,
                                   const libliui_core_path *path) {
    if (!canvas_ready(canvas) || path == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_core_layer *layer = nullptr;
    libliui_result result = libliui_core_layer_create(canvas, &layer);
    if (result != LIBLIUI_RESULT_OK || layer == nullptr) {
        return result == LIBLIUI_RESULT_OK ? LIBLIUI_RESULT_INVALID_STATE
                                           : result;
    }
    result = libliui_core_layer_set_mask(layer, path);
    if (result == LIBLIUI_RESULT_OK) {
        result = libliui_core_canvas_begin_layer(canvas, layer);
    }
    if (result != LIBLIUI_RESULT_OK) {
        libliui_core_layer_destroy(layer);
        return result;
    }
    canvas->path_clip_layers.push_back(layer);
    canvas->path_clip_legacy.push_back(0);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_canvas_pop_clip_path(libliui_core_canvas *canvas) {
    if (!canvas_ready(canvas) || canvas->path_clip_layers.empty() ||
        canvas->active_layer != canvas->path_clip_layers.back()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui_core_layer *layer = canvas->path_clip_layers.back();
    const libliui_result result = libliui_core_canvas_end_layer(canvas);
    if (result == LIBLIUI_RESULT_OK) {
        canvas->path_clip_layers.pop_back();
        canvas->path_clip_legacy.pop_back();
        libliui_core_layer_destroy(layer);
    }
    return result;
}
