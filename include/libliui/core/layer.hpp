#pragma once

#include <expected>
#include <utility>

#include "libliui/core/canvas.hpp"
#include "libliui/core/layer.h"
#include "libliui/core/path.hpp"

namespace libliui::core {

class Layer {
public:
    Layer() = default;

    static std::expected<Layer, Error> create(const Canvas &canvas) {
        libliui_core_layer *handle = nullptr;
        const libliui_result result =
            libliui_core_layer_create(canvas.native_handle(), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Layer(handle);
    }

    ~Layer() {
        if (handle_ != nullptr) {
            libliui_core_layer_destroy(handle_);
        }
    }

    Layer(const Layer &) = delete;
    Layer &operator=(const Layer &) = delete;

    Layer(Layer &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Layer &operator=(Layer &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_layer_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] libliui_core_layer *native_handle() const noexcept {
        return handle_;
    }

    [[nodiscard]] std::expected<void, Error> set_alpha(float alpha) const {
        return to_expected(libliui_core_layer_set_alpha(handle_, alpha));
    }

    [[nodiscard]] std::expected<void, Error> set_blur(float radius) const {
        return to_expected(libliui_core_layer_set_blur(handle_, radius));
    }

    [[nodiscard]] std::expected<void, Error>
    set_blend(libliui_core_layer_blend mode) const {
        return to_expected(libliui_core_layer_set_blend(handle_, mode));
    }

    [[nodiscard]] std::expected<libliui_core_layer_state, Error>
    state() const {
        libliui_core_layer_state state{};
        state.struct_size = sizeof(state);
        const libliui_result result =
            libliui_core_layer_get_state(handle_, &state);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return state;
    }

    [[nodiscard]] std::expected<void, Error> set_mask(const Path &path) const {
        return to_expected(
            libliui_core_layer_set_mask(handle_, path.native_handle()));
    }

    [[nodiscard]] std::expected<void, Error> clear_mask() const {
        return to_expected(libliui_core_layer_set_mask(handle_, nullptr));
    }

private:
    explicit Layer(libliui_core_layer *handle) noexcept : handle_(handle) {}

    libliui_core_layer *handle_ = nullptr;
};

[[nodiscard]] inline std::expected<void, Error>
begin_layer(const Canvas &canvas, const Layer &layer) {
    return to_expected(libliui_core_canvas_begin_layer(
        canvas.native_handle(), layer.native_handle()));
}

[[nodiscard]] inline std::expected<void, Error>
begin_layer(const Canvas &canvas, const Layer &layer, Rect bounds) {
    return to_expected(libliui_core_canvas_begin_layer_bounds(
        canvas.native_handle(), layer.native_handle(),
        libliui_rect{bounds.x, bounds.y, bounds.width, bounds.height}));
}

[[nodiscard]] inline std::expected<void, Error>
end_layer(const Canvas &canvas) {
    return to_expected(libliui_core_canvas_end_layer(canvas.native_handle()));
}

} // namespace libliui::core
