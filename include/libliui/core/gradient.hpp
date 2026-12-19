#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <utility>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/core/gradient.h"

namespace libliui::core {

struct GradientStop {
    float offset = 0.0f;
    Color color{0.0f, 0.0f, 0.0f, 1.0f};
};

class Gradient {
public:
    Gradient() = default;

    [[nodiscard]] static std::expected<Gradient, Error>
    create(const Canvas &canvas, std::span<const GradientStop> stops) {
        std::vector<libliui_core_gradient_stop> native_stops;
        native_stops.reserve(stops.size());
        for (const GradientStop &stop : stops) {
            native_stops.push_back(
                libliui_core_gradient_stop{stop.offset,
                                           libliui_color{stop.color.r,
                                                         stop.color.g,
                                                         stop.color.b,
                                                         stop.color.a}});
        }
        libliui_core_gradient_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.stops = native_stops.empty() ? nullptr : native_stops.data();
        desc.stop_count = static_cast<std::uint32_t>(native_stops.size());
        libliui_core_gradient *handle = nullptr;
        const libliui_result result =
            libliui_core_gradient_create(canvas.native_handle(), &desc,
                                         &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Gradient(handle);
    }

    ~Gradient() {
        if (handle_ != nullptr) {
            libliui_core_gradient_destroy(handle_);
        }
    }

    Gradient(const Gradient &) = delete;
    Gradient &operator=(const Gradient &) = delete;

    Gradient(Gradient &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Gradient &operator=(Gradient &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_gradient_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] libliui_core_gradient *native_handle() const noexcept {
        return handle_;
    }

private:
    explicit Gradient(libliui_core_gradient *handle) noexcept
    : handle_(handle) {}

    libliui_core_gradient *handle_ = nullptr;
};

} // namespace libliui::core
