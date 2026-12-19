#include "internal.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <span>

#include "libliui/core/material.h"
#include "image_internal.hpp"
#include "material_internal.hpp"

namespace {
    bool valid_canvas(const libliui_core_canvas *canvas) {
        return canvas != nullptr && canvas->active &&
               canvas->painter != nullptr && canvas->renderer != nullptr;
    }

    bool current(const libliui_core_material *material) {
        return material != nullptr && material->renderer != nullptr &&
               material->generation ==
                   material->renderer->generation();
    }
} // namespace

namespace {
    libliui_result create_material_impl(
        libliui_core_canvas *canvas, const std::uint8_t *vertex_spirv,
        std::size_t vertex_spirv_size, const std::uint8_t *fragment_spirv,
        std::size_t fragment_spirv_size,
        libliui_core_material **out_material) {
        if (out_material == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        *out_material = nullptr;
        if (!valid_canvas(canvas) || fragment_spirv == nullptr ||
            fragment_spirv_size == 0 || fragment_spirv_size % 4u != 0u ||
            (vertex_spirv != nullptr &&
             (vertex_spirv_size == 0 || vertex_spirv_size % 4u != 0u))) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        try {
            const libliui::gfx::MaterialId id =
                vertex_spirv == nullptr
                    ? canvas->renderer->create_material(
                          std::span<const std::uint8_t>(fragment_spirv,
                                                        fragment_spirv_size))
                    : canvas->renderer->create_material(
                          std::span<const std::uint8_t>(vertex_spirv,
                                                        vertex_spirv_size),
                          std::span<const std::uint8_t>(fragment_spirv,
                                                        fragment_spirv_size));
            if (id == 0) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            try {
                auto material = std::make_unique<libliui_core_material>();
                material->renderer = canvas->renderer;
                material->generation = canvas->renderer->generation();
                material->id = id;
                *out_material = material.release();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                canvas->renderer->destroy_material(id);
                throw;
            }
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }
} // namespace

extern "C" libliui_result
libliui_core_material_create(libliui_core_canvas *canvas,
                             const std::uint8_t *fragment_spirv,
                             std::size_t fragment_spirv_size,
                             libliui_core_material **out_material) {
    return create_material_impl(canvas, nullptr, 0, fragment_spirv,
                                fragment_spirv_size, out_material);
}

extern "C" libliui_result
libliui_core_material_create_with_vertex(
    libliui_core_canvas *canvas, const std::uint8_t *vertex_spirv,
    std::size_t vertex_spirv_size, const std::uint8_t *fragment_spirv,
    std::size_t fragment_spirv_size,
    libliui_core_material **out_material) {
    if (vertex_spirv == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return create_material_impl(canvas, vertex_spirv, vertex_spirv_size,
                                fragment_spirv, fragment_spirv_size,
                                out_material);
}

extern "C" libliui_result
libliui_core_material_set_params(libliui_core_material *material,
                                 const float params[4]) {
    if (material == nullptr || params == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (int i = 0; i < 4; ++i) {
        if (!std::isfinite(params[i])) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    return current(material) &&
                   material->renderer->set_material_params(
                       material->id, {params[0], params[1], params[2],
                                      params[3]})
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_INVALID_STATE;
}

extern "C" libliui_result
libliui_core_material_set_extra_params(libliui_core_material *material,
                                       const float params[3]) {
    if (material == nullptr || params == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(params[i])) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    return current(material) &&
                   material->renderer->set_material_extra_params(
                       material->id, {params[0], params[1], params[2]})
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_INVALID_STATE;
}

extern "C" libliui_result
libliui_core_material_set_uniform(libliui_core_material *material,
                                  std::uint32_t slot,
                                  const float values[4]) {
    if (material == nullptr || slot >= 4u || values == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (int i = 0; i < 4; ++i) {
        if (!std::isfinite(values[i])) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    return current(material) &&
                   material->renderer->set_material_uniform(
                       material->id, slot,
                       {values[0], values[1], values[2], values[3]})
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_INVALID_STATE;
}

extern "C" libliui_result
libliui_core_material_set_uniform_buffer(libliui_core_material *material,
                                         const float *values,
                                         std::size_t value_count) {
    if (material == nullptr || value_count > 64u ||
        (value_count != 0 && values == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (std::size_t i = 0; i < value_count; ++i) {
        if (!std::isfinite(values[i])) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    if (!current(material)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return material->renderer->set_material_uniform_buffer(
               material->id,
               std::span<const float>(values, value_count))
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_INVALID_STATE;
}

extern "C" libliui_result
libliui_core_material_set_texture(libliui_core_material *material,
                                  std::uint32_t slot,
                                  const libliui_core_image *image) {
    if (material == nullptr || slot >= 4u) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!current(material)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (image != nullptr &&
        (image->renderer != material->renderer || image->id == 0 ||
         image->generation != image->renderer->generation())) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const libliui::gfx::TextureId texture =
        image == nullptr ? 0 : image->id;
    return material->renderer->set_material_texture(material->id, slot,
                                                     texture)
               ? LIBLIUI_RESULT_OK
               : LIBLIUI_RESULT_INVALID_STATE;
}

extern "C" void
libliui_core_material_destroy(libliui_core_material *material) {
    if (material == nullptr) {
        return;
    }
    if (current(material) && material->id != 0) {
        // A filter pipeline may still be referenced by the frame currently
        // being recorded or submitted. The renderer releases its resources
        // after that submission completes.
        material->renderer->defer_destroy_material_late(material->id);
    }
    delete material;
}
