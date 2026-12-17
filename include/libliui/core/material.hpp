#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <span>
#include <utility>

#include "libliui/core/canvas.hpp"
#include "libliui/core/image.hpp"
#include "libliui/core/layer.hpp"
#include "libliui/core/material.h"

namespace libliui::core {

class Material {
public:
    Material() = default;

    static std::expected<Material, Error>
    create(const Canvas &canvas, std::span<const std::uint8_t> fragment_spirv) {
        libliui_core_material *handle = nullptr;
        const libliui_result result = libliui_core_material_create(
            canvas.native_handle(), fragment_spirv.data(),
            fragment_spirv.size(), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Material(handle);
    }

    static std::expected<Material, Error>
    create_with_vertex(const Canvas &canvas,
                       std::span<const std::uint8_t> vertex_spirv,
                       std::span<const std::uint8_t> fragment_spirv) {
        libliui_core_material *handle = nullptr;
        const libliui_result result = libliui_core_material_create_with_vertex(
            canvas.native_handle(), vertex_spirv.data(),
            vertex_spirv.size(), fragment_spirv.data(),
            fragment_spirv.size(), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Material(handle);
    }

    ~Material() {
        if (handle_ != nullptr) {
            libliui_core_material_destroy(handle_);
        }
    }

    Material(const Material &) = delete;
    Material &operator=(const Material &) = delete;

    Material(Material &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Material &operator=(Material &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_material_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] libliui_core_material *native_handle() const noexcept {
        return handle_;
    }

    [[nodiscard]] std::expected<void, Error>
    set_params(const std::array<float, 4> &params) const {
        const float values[4] = {params[0], params[1], params[2], params[3]};
        return to_expected(
            libliui_core_material_set_params(handle_, values));
    }

    [[nodiscard]] std::expected<void, Error>
    set_extra_params(const std::array<float, 3> &params) const {
        const float values[3] = {params[0], params[1], params[2]};
        return to_expected(
            libliui_core_material_set_extra_params(handle_, values));
    }

    [[nodiscard]] std::expected<void, Error>
    set_uniform(std::uint32_t slot,
                const std::array<float, 4> &values) const {
        const float data[4] = {values[0], values[1], values[2], values[3]};
        return to_expected(
            libliui_core_material_set_uniform(handle_, slot, data));
    }

    [[nodiscard]] std::expected<void, Error>
    set_uniform_buffer(std::span<const float> values) const {
        return to_expected(libliui_core_material_set_uniform_buffer(
            handle_, values.data(), values.size()));
    }

    [[nodiscard]] std::expected<void, Error>
    set_texture(std::uint32_t slot, const Image &image) const {
        return to_expected(libliui_core_material_set_texture(
            handle_, slot, image.native_handle()));
    }

    [[nodiscard]] std::expected<void, Error>
    clear_texture(std::uint32_t slot) const {
        return to_expected(libliui_core_material_set_texture(handle_, slot,
                                                              nullptr));
    }

private:
    explicit Material(libliui_core_material *handle) noexcept : handle_(handle) {}
    libliui_core_material *handle_ = nullptr;
};

// Material Paint fills or strokes a path through a temporary Layer filter. The
// shader receives white path coverage as source and shares the material's
// params, extra params, uniforms and texture slots.
inline Paint paint_from_material(const Material &material) {
    Paint paint;
    paint.kind = PaintKind::material;
    paint.material_object = material.native_handle();
    return paint;
}

[[nodiscard]] inline std::expected<void, Error>
set_layer_material(const Layer &layer, const Material &material) {
    return to_expected(libliui_core_layer_set_material(
        layer.native_handle(), material.native_handle()));
}

[[nodiscard]] inline std::expected<void, Error>
clear_layer_material(const Layer &layer) {
    return to_expected(
        libliui_core_layer_set_material(layer.native_handle(), nullptr));
}

} // namespace libliui::core
