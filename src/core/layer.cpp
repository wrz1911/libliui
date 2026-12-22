#include "internal.hpp"

#include <cmath>
#include <memory>
#include <new>
#include <optional>

#include "libliui/core/layer.h"
#include "material_internal.hpp"
#include "path_internal.hpp"
#include "ui/painter.hpp"

struct libliui_core_layer {
    libliui::gfx::Renderer *renderer = nullptr;
    std::uint64_t generation = 0;
    libliui::gfx::TextureId texture = 0;
    std::uint32_t pixel_width = 0;
    std::uint32_t pixel_height = 0;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float scale = 1.0f;
    float alpha = 1.0f;
    float blur = 0.0f;
    libliui_core_layer_blend blend_mode = LIBLIUI_CORE_LAYER_BLEND_NORMAL;
    uint32_t color_space = LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020;
    libliui::gfx::MaterialId material_id = 0;
    std::array<std::array<float, 4>, 4> material_uniforms{};
    bool has_material_uniforms = false;
    libliui::gfx::TextureId filter_texture = 0;
    std::uint32_t filter_width = 0;
    std::uint32_t filter_height = 0;
    std::unique_ptr<libliui::ui::Painter> painter;
    std::optional<libliui::geom::Path> mask_path;

    ~libliui_core_layer() {
        if (renderer != nullptr &&
            generation == renderer->generation()) {
            // A frame callback may destroy a layer before the renderer has
            // submitted its render jobs. Keep the textures alive until the
            // draw that consumes them has been submitted.
            if (texture != 0) {
                renderer->defer_destroy_texture(texture);
            }
            if (filter_texture != 0) {
                renderer->defer_destroy_texture(filter_texture);
            }
        }
    }
};

namespace {
    bool valid_canvas(const libliui_core_canvas *canvas) {
        return canvas != nullptr && canvas->active &&
               canvas->painter != nullptr && canvas->renderer != nullptr;
    }

    bool layer_current(const libliui_core_layer *layer) {
        return layer != nullptr && layer->renderer != nullptr &&
               layer->generation == layer->renderer->generation();
    }
} // namespace

extern "C" libliui_result
libliui_core_layer_create(libliui_core_canvas *canvas,
                          libliui_core_layer **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    if (!valid_canvas(canvas) || canvas->width <= 0.0f ||
        canvas->height <= 0.0f || !std::isfinite(canvas->scale) ||
        canvas->scale <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    try {
        auto layer = std::make_unique<libliui_core_layer>();
        layer->renderer = canvas->renderer;
        layer->generation = canvas->renderer->generation();
        layer->width = canvas->width;
        layer->height = canvas->height;
        layer->scale = canvas->scale;
        layer->pixel_width = static_cast<std::uint32_t>(
            std::max(1.0f, std::ceil(canvas->width * canvas->scale)));
        layer->pixel_height = static_cast<std::uint32_t>(
            std::max(1.0f, std::ceil(canvas->height * canvas->scale)));
        layer->texture = canvas->renderer->create_render_texture(
            layer->pixel_width, layer->pixel_height);
        *out = layer.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_core_layer_destroy(libliui_core_layer *layer) {
    delete layer;
}

extern "C" libliui_result
libliui_core_layer_set_alpha(libliui_core_layer *layer, float alpha) {
    if (layer == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!layer_current(layer)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!std::isfinite(alpha) || alpha < 0.0f || alpha > 1.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    layer->alpha = alpha;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_layer_set_blur(libliui_core_layer *layer, float radius) {
    if (layer == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!layer_current(layer)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!std::isfinite(radius) || radius < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    layer->blur = radius;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_layer_set_color_space(libliui_core_layer *layer,
                                   libliui_core_color_space color_space) {
    if (layer == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!layer_current(layer)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (color_space < LIBLIUI_CORE_COLOR_SPACE_SRGB ||
        color_space > LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (color_space != LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020 &&
        layer->material_id != 0) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    layer->color_space = static_cast<uint32_t>(color_space);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_layer_set_blend(libliui_core_layer *layer,
                             libliui_core_layer_blend mode) {
    if (layer == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!layer_current(layer)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (mode < LIBLIUI_CORE_LAYER_BLEND_NORMAL ||
        mode > LIBLIUI_CORE_LAYER_BLEND_COPY) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    layer->blend_mode = mode;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_layer_get_state(const libliui_core_layer *layer,
                             libliui_core_layer_state *out_state) {
    constexpr std::size_t kStateBaseSize =
        offsetof(libliui_core_layer_state, color_space);
    if (layer == nullptr || out_state == nullptr ||
        out_state->struct_size < kStateBaseSize) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!layer_current(layer)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    out_state->bounds = libliui_rect{layer->x, layer->y, layer->width,
                                     layer->height};
    out_state->alpha = layer->alpha;
    out_state->blur = layer->blur;
    out_state->blend_mode = layer->blend_mode;
    out_state->flags = 0;
    if (layer->mask_path.has_value()) {
        out_state->flags |= LIBLIUI_CORE_LAYER_STATE_HAS_MASK;
    }
    if (layer->material_id != 0) {
        out_state->flags |= LIBLIUI_CORE_LAYER_STATE_HAS_MATERIAL;
    }
    if (layer->texture != 0) {
        out_state->flags |= LIBLIUI_CORE_LAYER_STATE_HAS_TEXTURE;
    }
    if (out_state->struct_size >= sizeof(*out_state)) {
        out_state->color_space = layer->color_space;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_layer_set_material(libliui_core_layer *layer,
                                const libliui_core_material *material) {
    if (layer == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!layer_current(layer)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (material == nullptr) {
        layer->material_id = 0;
        return LIBLIUI_RESULT_OK;
    }
    if (material->renderer != layer->renderer || material->id == 0 ||
        material->generation != material->renderer->generation()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (layer->color_space != LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    layer->material_id = material->id;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_layer_set_mask(libliui_core_layer *layer,
                            const libliui_core_path *mask) {
    if (layer == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!layer_current(layer)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    try {
        if (mask == nullptr) {
            layer->mask_path.reset();
        } else {
            layer->mask_path = mask->path;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_core_layer_configure_transform(
    libliui_core_layer *layer, libliui::gfx::MaterialId material_id,
    const std::array<std::array<float, 4>, 4> &uniforms) {
    if (layer == nullptr || material_id == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!layer_current(layer)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    layer->material_id = material_id;
    layer->material_uniforms = uniforms;
    layer->has_material_uniforms = true;
    return LIBLIUI_RESULT_OK;
}

namespace {
    libliui_result begin_layer_impl(libliui_core_canvas *canvas,
                                    libliui_core_layer *layer, float x,
                                    float y, float width, float height) {
        if (!valid_canvas(canvas) || layer == nullptr ||
            layer->renderer != canvas->renderer ||
            layer->generation != layer->renderer->generation() ||
            canvas->painter == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        for (const libliui_core_canvas::LayerFrame &frame :
             canvas->layer_stack) {
            if (frame.active_layer == layer) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }
        if (canvas->active_layer == layer) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (!std::isfinite(x) || !std::isfinite(y) ||
            !std::isfinite(width) || !std::isfinite(height) ||
            width <= 0.0f || height <= 0.0f ||
            !std::isfinite(canvas->scale) || canvas->scale <= 0.0f) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        try {
            const std::uint32_t pixel_width = static_cast<std::uint32_t>(
                std::max(1.0f, std::ceil(width * canvas->scale)));
            const std::uint32_t pixel_height = static_cast<std::uint32_t>(
                std::max(1.0f, std::ceil(height * canvas->scale)));
            if (layer->texture == 0 || layer->pixel_width != pixel_width ||
                layer->pixel_height != pixel_height) {
                if (layer->texture != 0) {
                    // Earlier compositing prims may still reference the
                    // previous layer texture in this frame.
                    layer->renderer->defer_destroy_texture(layer->texture);
                }
                layer->texture = layer->renderer->create_render_texture(
                    pixel_width, pixel_height);
                layer->pixel_width = pixel_width;
                layer->pixel_height = pixel_height;
            }
            layer->x = x;
            layer->y = y;
            layer->width = width;
            layer->height = height;
            layer->scale = canvas->scale;

            auto sub = canvas->painter->make_capture(canvas->scale, -x, -y);
            canvas->layer_stack.push_back(
                libliui_core_canvas::LayerFrame{
                    .painter = canvas->painter,
                    .parent_painter = canvas->parent_painter,
                    .active_layer = canvas->active_layer,
                    .transform = canvas->transform,
                    .transform_stack = canvas->transform_stack.size(),
                    .clip_depth = canvas->clip_depth});
            canvas->parent_painter = canvas->painter;
            canvas->active_layer = layer;
            canvas->parent_transform = canvas->transform;
            canvas->parent_transform_stack = canvas->transform_stack.size();
            layer->painter = std::move(sub);
            canvas->painter = layer->painter.get();
            if (canvas->draw_observer != nullptr) {
                (void)libliui_core_canvas_set_draw_observer(
                    canvas, canvas->draw_observer,
                    canvas->draw_observer_userdata);
            }
            canvas->clip_depth = 0;
            return LIBLIUI_RESULT_OK;
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }
} // namespace

extern "C" libliui_result
libliui_core_canvas_begin_layer(libliui_core_canvas *canvas,
                                libliui_core_layer *layer) {
    if (canvas == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return begin_layer_impl(canvas, layer, 0.0f, 0.0f, canvas->width,
                            canvas->height);
}

extern "C" libliui_result
libliui_core_canvas_begin_layer_bounds(libliui_core_canvas *canvas,
                                       libliui_core_layer *layer,
                                       libliui_rect bounds) {
    if (canvas == nullptr || !valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
        !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
        bounds.width <= 0.0f || bounds.height <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui::geom::Point p0 =
        canvas->transform.apply(libliui::geom::Point{bounds.x, bounds.y});
    const libliui::geom::Point p1 = canvas->transform.apply(
        libliui::geom::Point{bounds.x + bounds.width, bounds.y});
    const libliui::geom::Point p2 = canvas->transform.apply(
        libliui::geom::Point{bounds.x + bounds.width,
                             bounds.y + bounds.height});
    const libliui::geom::Point p3 = canvas->transform.apply(
        libliui::geom::Point{bounds.x, bounds.y + bounds.height});
    const double min_x = std::min({p0.x, p1.x, p2.x, p3.x});
    const double min_y = std::min({p0.y, p1.y, p2.y, p3.y});
    const double max_x = std::max({p0.x, p1.x, p2.x, p3.x});
    const double max_y = std::max({p0.y, p1.y, p2.y, p3.y});
    return begin_layer_impl(canvas, layer, static_cast<float>(min_x),
                            static_cast<float>(min_y),
                            static_cast<float>(max_x - min_x),
                            static_cast<float>(max_y - min_y));
}

extern "C" libliui_result
libliui_core_canvas_end_layer(libliui_core_canvas *canvas) {
    if (!valid_canvas(canvas) || canvas->active_layer == nullptr ||
        canvas->parent_painter == nullptr ||
        canvas->active_layer->painter == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui_core_layer *layer = canvas->active_layer;
    libliui::ui::Painter *parent = canvas->parent_painter;
    try {
        const auto prims = layer->painter->prims();
        libliui::gfx::OutputColorSpace output_space =
            libliui::gfx::OutputColorSpace::linear_working;
        bool working_linear = true;
        switch (layer->color_space) {
            case LIBLIUI_CORE_COLOR_SPACE_SRGB:
                output_space = libliui::gfx::OutputColorSpace::srgb;
                working_linear = false;
                break;
            case LIBLIUI_CORE_COLOR_SPACE_SCRGB_LINEAR:
                output_space = libliui::gfx::OutputColorSpace::scrgb_linear;
                break;
            case LIBLIUI_CORE_COLOR_SPACE_BT2100_PQ:
                output_space = libliui::gfx::OutputColorSpace::bt2100_pq;
                break;
            case LIBLIUI_CORE_COLOR_SPACE_DISPLAY_P3:
                output_space = libliui::gfx::OutputColorSpace::display_p3;
                break;
            case LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020:
            default:
                break;
        }
        auto &dest = layer->renderer->render_texture(
            layer->texture, output_space, working_linear);
        dest.assign(prims.begin(), prims.end());
        if (dest.empty()) {
            // A render texture only gets a clear pass when it has primitives;
            // an offscreen group with no draws must not retain old content.
            libliui::gfx::Prim transparent{};
            transparent.clip = {0.0f, 0.0f, 0.0f, 0.0f};
            transparent.info[0] = static_cast<std::uint32_t>(
                libliui::gfx::Kind::rect);
            dest.push_back(transparent);
        }
        const libliui_core_canvas::LayerFrame frame =
            canvas->layer_stack.back();
        layer->painter.reset();
        canvas->painter = frame.painter;
        if (canvas->draw_observer != nullptr) {
            (void)libliui_core_canvas_set_draw_observer(
                canvas, canvas->draw_observer,
                canvas->draw_observer_userdata);
        }
        canvas->parent_painter = frame.parent_painter;
        canvas->active_layer = frame.active_layer;
        canvas->transform = frame.transform;
        canvas->transform_stack.resize(frame.transform_stack);
        canvas->parent_transform = frame.transform;
        canvas->parent_transform_stack = frame.transform_stack;
        canvas->clip_depth = frame.clip_depth;
        canvas->layer_stack.pop_back();
        libliui::gfx::TextureId composite_texture = layer->texture;
        if (layer->material_id != 0 && layer->filter_texture == 0) {
            layer->filter_texture = layer->renderer->create_render_texture(
                layer->pixel_width, layer->pixel_height);
            layer->filter_width = layer->pixel_width;
            layer->filter_height = layer->pixel_height;
        } else if (layer->material_id != 0 &&
                   (layer->filter_width != layer->pixel_width ||
                    layer->filter_height != layer->pixel_height)) {
            layer->renderer->defer_destroy_texture(layer->filter_texture);
            layer->filter_texture = layer->renderer->create_render_texture(
                layer->pixel_width, layer->pixel_height);
            layer->filter_width = layer->pixel_width;
            layer->filter_height = layer->pixel_height;
        }
        if (layer->material_id != 0 && layer->filter_texture != 0 &&
            (layer->has_material_uniforms
                 ? layer->renderer->apply_material_with_uniforms(
                       layer->filter_texture, layer->texture,
                       layer->material_id, layer->material_uniforms)
                 : layer->renderer->apply_material(
                       layer->filter_texture, layer->texture,
                       layer->material_id))) {
            composite_texture = layer->filter_texture;
        }
        if (layer->alpha > 0.0f) {
            const libliui::ui::Rect layer_rect{layer->x, layer->y,
                                               layer->width, layer->height};
            const bool wants_mask = layer->mask_path.has_value();
            libliui::gfx::TextureId mask_texture = 0;
            libliui::ui::Rect mask_rect{};
            if (wants_mask) {
                const auto mask = canvas->path_masks->get(
                    *layer->mask_path, canvas->scale, canvas->transform);
                if (mask.has_value()) {
                    mask_texture = mask->texture;
                    mask_rect = libliui::ui::Rect{
                        static_cast<float>(mask->x),
                        static_cast<float>(mask->y),
                        static_cast<float>(mask->width),
                        static_cast<float>(mask->height)};
                }
            }
            const libliui::ui::Color tint{1.0f, 1.0f, 1.0f, layer->alpha};
            if (layer->blur > 0.0f) {
                if (!wants_mask || mask_texture != 0) {
                    parent->filtered_layer(layer_rect, composite_texture,
                                           mask_texture, mask_rect, tint,
                                           layer->blur, layer->blend_mode,
                                           layer->color_space);
                }
            } else if (wants_mask) {
                if (mask_texture != 0) {
                    parent->masked_layer(layer_rect, composite_texture,
                                         mask_texture, mask_rect, tint,
                                         layer->blend_mode, layer->color_space);
                }
            } else {
                parent->image(layer_rect, composite_texture, 0.0f, tint,
                              {0.0f, 0.0f, 1.0f, 1.0f}, false, 0.0f, false,
                              layer->blend_mode, layer->color_space);
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
