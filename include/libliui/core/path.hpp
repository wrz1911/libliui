#pragma once

#include <cstdint>
#include <expected>
#include <utility>

#include "libliui/core/canvas.hpp"
#include "libliui/core/path.h"

namespace libliui::core {

enum class FillRule : std::uint32_t {
    non_zero = LIBLIUI_CORE_PATH_FILL_NON_ZERO,
    even_odd = LIBLIUI_CORE_PATH_FILL_EVEN_ODD
};

class Path {
public:
    Path() {
        libliui_core_path *handle = nullptr;
        if (libliui_core_path_create(&handle) != LIBLIUI_RESULT_OK) {
            handle_ = nullptr;
        } else {
            handle_ = handle;
        }
    }

    ~Path() {
        if (handle_ != nullptr) {
            libliui_core_path_destroy(handle_);
        }
    }

    Path(const Path &) = delete;
    Path &operator=(const Path &) = delete;

    Path(Path &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Path &operator=(Path &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_path_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] libliui_core_path *native_handle() const noexcept {
        return handle_;
    }

    [[nodiscard]] std::expected<void, Error> clear() const {
        return to_expected(libliui_core_path_clear(handle_));
    }

    [[nodiscard]] std::expected<void, Error> set_fill_rule(FillRule rule) const {
        return to_expected(libliui_core_path_set_fill_rule(
            handle_, static_cast<std::uint32_t>(rule)));
    }

    [[nodiscard]] std::expected<FillRule, Error> fill_rule() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_core_path_get_fill_rule(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (value != LIBLIUI_CORE_PATH_FILL_NON_ZERO &&
            value != LIBLIUI_CORE_PATH_FILL_EVEN_ODD) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        return static_cast<FillRule>(value);
    }

    [[nodiscard]] std::expected<void, Error> move_to(float x, float y) const {
        return to_expected(libliui_core_path_move_to(handle_, x, y));
    }

    [[nodiscard]] std::expected<void, Error> line_to(float x, float y) const {
        return to_expected(libliui_core_path_line_to(handle_, x, y));
    }

    [[nodiscard]] std::expected<void, Error>
    quad_to(float cx, float cy, float x, float y) const {
        return to_expected(libliui_core_path_quad_to(handle_, cx, cy, x, y));
    }

    [[nodiscard]] std::expected<void, Error>
    cubic_to(float c1x, float c1y, float c2x, float c2y, float x,
             float y) const {
        return to_expected(libliui_core_path_cubic_to(
            handle_, c1x, c1y, c2x, c2y, x, y));
    }

    [[nodiscard]] std::expected<void, Error> close() const {
        return to_expected(libliui_core_path_close(handle_));
    }

    [[nodiscard]] std::expected<Rect, Error> bounds() const {
        libliui_rect rect{};
        const libliui_result result =
            libliui_core_path_bounds(handle_, &rect);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Rect{rect.x, rect.y, rect.width, rect.height};
    }

    [[nodiscard]] std::expected<bool, Error>
    contains(float x, float y, float tolerance = 0.25f) const {
        bool hit = false;
        const libliui_result result = libliui_core_path_contains(
            handle_, x, y, tolerance, &hit);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return hit;
    }

private:
    libliui_core_path *handle_ = nullptr;
};

enum class StrokeCap : std::uint32_t {
    butt = LIBLIUI_CORE_STROKE_CAP_BUTT,
    round = LIBLIUI_CORE_STROKE_CAP_ROUND,
    square = LIBLIUI_CORE_STROKE_CAP_SQUARE
};

enum class StrokeJoin : std::uint32_t {
    miter = LIBLIUI_CORE_STROKE_JOIN_MITER,
    round = LIBLIUI_CORE_STROKE_JOIN_ROUND,
    bevel = LIBLIUI_CORE_STROKE_JOIN_BEVEL
};

struct StrokeStyle {
    float width = 1.0f;
    StrokeCap cap = StrokeCap::round;
    StrokeJoin join = StrokeJoin::round;
    float miter_limit = 4.0f;
};

// Canvas::fill_path is intentionally a free helper for now; the C++ Canvas
// wrapper remains header-only and path.hpp is the header that knows both
// objects without creating a header cycle.
[[nodiscard]] inline std::expected<void, Error>
fill_path(const Canvas &canvas, const Path &path, Color color) {
    return to_expected(libliui_core_canvas_fill_path(
        canvas.native_handle(), path.native_handle(),
        libliui_color{color.r, color.g, color.b, color.a}));
}

[[nodiscard]] inline std::expected<void, Error>
stroke_path(const Canvas &canvas, const Path &path, Color color,
            float width) {
    return to_expected(libliui_core_canvas_stroke_path(
        canvas.native_handle(), path.native_handle(),
        libliui_color{color.r, color.g, color.b, color.a}, width));
}

[[nodiscard]] inline std::expected<void, Error>
stroke_path_style(const Canvas &canvas, const Path &path, Color color,
                  const StrokeStyle &style) {
    const libliui_core_stroke_style public_style{
        sizeof(libliui_core_stroke_style),
        style.width,
        static_cast<std::uint32_t>(style.cap),
        static_cast<std::uint32_t>(style.join),
        style.miter_limit};
    return to_expected(libliui_core_canvas_stroke_path_style(
        canvas.native_handle(), path.native_handle(),
        libliui_color{color.r, color.g, color.b, color.a}, &public_style));
}

} // namespace libliui::core
