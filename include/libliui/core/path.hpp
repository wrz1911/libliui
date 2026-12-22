#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <utility>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/core/gradient.hpp"
#include "libliui/core/image.hpp"
#include "libliui/core/path.h"

namespace libliui::core {

enum class FillRule : std::uint32_t {
    non_zero = LIBLIUI_CORE_PATH_FILL_NON_ZERO,
    even_odd = LIBLIUI_CORE_PATH_FILL_EVEN_ODD
};

class Path {
public:
    // Prefer create() when construction failure must be handled. The default
    // constructor is kept for source compatibility; invalid() reports a
    // failed allocation instead of silently producing an unusable handle.
    Path() {
        libliui_core_path *handle = nullptr;
        if (libliui_core_path_create(&handle) != LIBLIUI_RESULT_OK) {
            handle_ = nullptr;
        } else {
            handle_ = handle;
        }
    }

    [[nodiscard]] static std::expected<Path, Error> create() {
        libliui_core_path *handle = nullptr;
        const libliui_result result = libliui_core_path_create(&handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Path(handle);
    }

    [[nodiscard]] bool valid() const noexcept {
        return handle_ != nullptr;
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

    [[nodiscard]] std::expected<void, Error>
    arc_to(float x1, float y1, float x2, float y2, float radius) const {
        return to_expected(libliui_core_path_arc_to(
            handle_, x1, y1, x2, y2, radius));
    }

    // Convenience shape constructors: closed shapes append a new subpath;
    // arc connects to an open subpath when present and leaves it open.
    [[nodiscard]] std::expected<void, Error> rect(Rect rect) const {
        return to_expected(libliui_core_path_rect(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height}));
    }

    [[nodiscard]] std::expected<void, Error>
    ellipse(float cx, float cy, float radius_x, float radius_y) const {
        return to_expected(libliui_core_path_ellipse(
            handle_, cx, cy, radius_x, radius_y));
    }

    [[nodiscard]] std::expected<void, Error>
    circle(float cx, float cy, float radius) const {
        return to_expected(libliui_core_path_circle(handle_, cx, cy, radius));
    }

    [[nodiscard]] std::expected<void, Error>
    rounded_rect(Rect rect, float radius) const {
        return to_expected(libliui_core_path_rounded_rect(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height}, radius));
    }

    [[nodiscard]] std::expected<void, Error>
    arc(float cx, float cy, float radius, float start_angle,
        float sweep_angle) const {
        return to_expected(libliui_core_path_arc(
            handle_, cx, cy, radius, start_angle, sweep_angle));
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
    explicit Path(libliui_core_path *handle) noexcept : handle_(handle) {}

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
    // Appended dash pattern, in logical pixels. Empty means a solid stroke;
    // odd counts are repeated to make an alternating dash/gap list. The
    // pattern and offset restart at each subpath.
    std::vector<float> dashes;
    float dash_offset = 0.0f;
};

enum class PaintKind : std::uint32_t {
    solid = LIBLIUI_CORE_PAINT_SOLID,
    linear_gradient = LIBLIUI_CORE_PAINT_LINEAR_GRADIENT,
    radial_gradient = LIBLIUI_CORE_PAINT_RADIAL_GRADIENT,
    image = LIBLIUI_CORE_PAINT_IMAGE,
    material = LIBLIUI_CORE_PAINT_MATERIAL,
    conic_gradient = LIBLIUI_CORE_PAINT_CONIC_GRADIENT
};

enum class PaintBlend : std::uint32_t {
    normal = LIBLIUI_CORE_PAINT_BLEND_NORMAL,
    add = LIBLIUI_CORE_PAINT_BLEND_ADD,
    multiply = LIBLIUI_CORE_PAINT_BLEND_MULTIPLY,
    screen = LIBLIUI_CORE_PAINT_BLEND_SCREEN,
    destination_over = LIBLIUI_CORE_PAINT_BLEND_DESTINATION_OVER,
    destination_out = LIBLIUI_CORE_PAINT_BLEND_DESTINATION_OUT,
    source_atop = LIBLIUI_CORE_PAINT_BLEND_SOURCE_ATOP,
    xor_mode = LIBLIUI_CORE_PAINT_BLEND_XOR,
    source_in = LIBLIUI_CORE_PAINT_BLEND_SOURCE_IN,
    source_out = LIBLIUI_CORE_PAINT_BLEND_SOURCE_OUT,
    destination_in = LIBLIUI_CORE_PAINT_BLEND_DESTINATION_IN,
    destination_atop = LIBLIUI_CORE_PAINT_BLEND_DESTINATION_ATOP,
    copy = LIBLIUI_CORE_PAINT_BLEND_COPY
};

enum class PatternRepeat : std::uint32_t {
    repeat = LIBLIUI_CORE_PATTERN_REPEAT,
    repeat_x = LIBLIUI_CORE_PATTERN_REPEAT_X,
    repeat_y = LIBLIUI_CORE_PATTERN_REPEAT_Y,
    no_repeat = LIBLIUI_CORE_PATTERN_NO_REPEAT
};

enum class PaintFilter : std::uint32_t {
    none = LIBLIUI_CORE_PAINT_FILTER_NONE,
    blur = LIBLIUI_CORE_PAINT_FILTER_BLUR,
    color_matrix = LIBLIUI_CORE_PAINT_FILTER_COLOR_MATRIX,
    shadow = LIBLIUI_CORE_PAINT_FILTER_SHADOW,
    glow = LIBLIUI_CORE_PAINT_FILTER_GLOW
};

struct Paint {
    PaintKind kind = PaintKind::solid;
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    Color color2{1.0f, 1.0f, 1.0f, 1.0f};
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    float radius = 0.0f;
    const libliui_core_texture *image = nullptr;
    const libliui_core_image *image_object = nullptr;
    const libliui_core_material *material_object = nullptr;
    // When true, image Paint samples outside its rect using Image wrap.
    bool image_tile = false;
    // Axis-specific tiling; tile axes sample with Image wrap, other axes are
    // clipped to the image rect. image_tile tiles both axes.
    bool image_tile_x = false;
    bool image_tile_y = false;
    // Optional multi-stop gradient resource for linear/radial/conic Paint values.
    // The Gradient must outlive every draw that uses this Paint.
    const Gradient *gradient_object = nullptr;
    // Conic start angle in radians, clockwise from +x in path-local space.
    float start_angle = 0.0f;
    // Image Paint pattern mode: implicit Canvas-origin anchoring, independent
    // of the current transform. The matrix maps pattern image pixels to
    // Canvas logical coordinates (row-major xx,xy,yx,yy,tx,ty).
    bool pattern = false;
    std::array<float, 6> pattern_matrix{
        1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    PatternRepeat pattern_repeat = PatternRepeat::repeat;
    PaintBlend blend = PaintBlend::normal;
    PaintFilter filter = PaintFilter::none;
    float filter_radius = 0.0f;
    // Row-major 4x5 matrix: rows are (r,g,b,a,offset), applied in
    // working-space straight RGBA and re-premultiplied.
    std::array<float, 20> color_matrix{
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    Shadow shadow{};

    constexpr Paint &set_blend(PaintBlend mode) noexcept {
        blend = mode;
        return *this;
    }

    constexpr Paint &set_filter(PaintFilter mode) noexcept {
        filter = mode;
        return *this;
    }

    Paint &set_color_matrix(const std::array<float, 20> &matrix) noexcept {
        color_matrix = matrix;
        filter = PaintFilter::color_matrix;
        return *this;
    }

    Paint &set_shadow(const Shadow &value) noexcept {
        shadow = value;
        filter = PaintFilter::shadow;
        return *this;
    }

    Paint &set_glow(const Shadow &value) noexcept {
        shadow = value;
        filter = PaintFilter::glow;
        return *this;
    }

    [[nodiscard]] constexpr std::uint32_t c_flags() const noexcept {
        const std::uint32_t blend_bits =
            static_cast<std::uint32_t>(blend);
        return (blend_bits & 0x3u) |
               ((blend_bits & 0x4u) ? LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH
                                    : 0u) |
               ((blend_bits & 0x8u) ? LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2
                                    : 0u) |
               ((static_cast<std::uint32_t>(filter) & 0x7u) << 2) |
               (image_tile ? LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE : 0u) |
               (image_tile_x ? LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X : 0u) |
               (image_tile_y ? LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_Y : 0u) |
               (pattern ? LIBLIUI_CORE_PAINT_FLAG_PATTERN : 0u);
    }

    constexpr Paint &set_image_tile(bool enabled = true) noexcept {
        image_tile = enabled;
        return *this;
    }

    constexpr Paint &set_image_tile_x(bool enabled = true) noexcept {
        image_tile_x = enabled;
        return *this;
    }

    constexpr Paint &set_image_tile_y(bool enabled = true) noexcept {
        image_tile_y = enabled;
        return *this;
    }

    Paint &set_pattern_matrix(const std::array<float, 6> &matrix) noexcept {
        pattern = true;
        pattern_matrix = matrix;
        return *this;
    }

    Paint &set_pattern_repeat(PatternRepeat repeat) noexcept {
        pattern = true;
        pattern_repeat = repeat;
        return *this;
    }

    static Paint solid(Color color) {
        Paint paint;
        paint.kind = PaintKind::solid;
        paint.color = color;
        return paint;
    }

    static Paint linear_gradient(Color start, Color end, float x0, float y0,
                                 float x1, float y1) {
        Paint paint;
        paint.kind = PaintKind::linear_gradient;
        paint.color = start;
        paint.color2 = end;
        paint.x0 = x0;
        paint.y0 = y0;
        paint.x1 = x1;
        paint.y1 = y1;
        return paint;
    }

    static Paint linear_gradient(const Gradient &gradient, float x0,
                                 float y0, float x1, float y1) {
        Paint paint;
        paint.kind = PaintKind::linear_gradient;
        paint.gradient_object = &gradient;
        paint.x0 = x0;
        paint.y0 = y0;
        paint.x1 = x1;
        paint.y1 = y1;
        return paint;
    }

    static Paint radial_gradient(Color start, Color end, float cx, float cy,
                                 float radius) {
        Paint paint;
        paint.kind = PaintKind::radial_gradient;
        paint.color = start;
        paint.color2 = end;
        paint.x0 = cx;
        paint.y0 = cy;
        paint.radius = radius;
        return paint;
    }

    static Paint radial_gradient(const Gradient &gradient, float cx, float cy,
                                 float radius) {
        Paint paint;
        paint.kind = PaintKind::radial_gradient;
        paint.gradient_object = &gradient;
        paint.x0 = cx;
        paint.y0 = cy;
        paint.radius = radius;
        return paint;
    }

    static Paint conic_gradient(Color start, Color end, float cx, float cy,
                                float start_angle) {
        Paint paint;
        paint.kind = PaintKind::conic_gradient;
        paint.color = start;
        paint.color2 = end;
        paint.x0 = cx;
        paint.y0 = cy;
        paint.start_angle = start_angle;
        return paint;
    }

    static Paint conic_gradient(const Gradient &gradient, float cx, float cy,
                                float start_angle) {
        Paint paint;
        paint.kind = PaintKind::conic_gradient;
        paint.gradient_object = &gradient;
        paint.x0 = cx;
        paint.y0 = cy;
        paint.start_angle = start_angle;
        return paint;
    }

    // The texture must outlive every draw that uses this Paint. The image is
    // placed in path-local coordinates and clipped to rect; outside rect is
    // transparent.
    static Paint from_image(const Image &image, Rect rect,
                            Color tint = Color{1.0f, 1.0f, 1.0f, 1.0f}) {
        Paint paint;
        paint.kind = PaintKind::image;
        paint.color = tint;
        paint.image_object = image.native_handle();
        paint.x0 = rect.x;
        paint.y0 = rect.y;
        paint.x1 = rect.x + rect.width;
        paint.y1 = rect.y + rect.height;
        return paint;
    }

    static Paint image_pattern(
        const Image &image,
        std::array<float, 6> matrix = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
        PatternRepeat repeat = PatternRepeat::repeat,
        Color tint = Color{1.0f, 1.0f, 1.0f, 1.0f}) {
        Paint paint;
        paint.kind = PaintKind::image;
        paint.color = tint;
        paint.image_object = image.native_handle();
        paint.pattern = true;
        paint.pattern_matrix = matrix;
        paint.pattern_repeat = repeat;
        return paint;
    }

    static Paint from_image(const Texture &texture, Rect rect,
                            Color tint = Color{1.0f, 1.0f, 1.0f, 1.0f}) {
        Paint paint;
        paint.kind = PaintKind::image;
        paint.color = tint;
        paint.image = texture.native_handle();
        paint.x0 = rect.x;
        paint.y0 = rect.y;
        paint.x1 = rect.x + rect.width;
        paint.y1 = rect.y + rect.height;
        return paint;
    }

};

namespace detail {
inline libliui_core_paint to_public_paint(const Paint &paint) {
    libliui_core_paint out{};
    out.struct_size = sizeof(out);
    out.kind = static_cast<std::uint32_t>(paint.kind);
    out.color = libliui_color{paint.color.r, paint.color.g, paint.color.b,
                              paint.color.a};
    out.color2 = libliui_color{paint.color2.r, paint.color2.g,
                               paint.color2.b, paint.color2.a};
    out.x0 = paint.x0;
    out.y0 = paint.y0;
    out.x1 = paint.x1;
    out.y1 = paint.y1;
    out.flags = paint.c_flags();
    out.radius = paint.radius;
    out.image = paint.image;
    out.image_object = paint.image_object;
    out.material_object = paint.material_object;
    out.gradient_object = paint.gradient_object != nullptr
                              ? paint.gradient_object->native_handle()
                              : nullptr;
    out.start_angle = paint.start_angle;
    for (std::size_t i = 0; i < paint.pattern_matrix.size(); ++i) {
        out.pattern_matrix[i] = paint.pattern_matrix[i];
    }
    out.pattern_repeat =
        static_cast<std::uint32_t>(paint.pattern_repeat);
    out.filter_radius = paint.filter_radius;
    for (std::size_t i = 0; i < paint.color_matrix.size(); ++i) {
        out.color_matrix[i] = paint.color_matrix[i];
    }
    out.shadow = public_shadow(paint.shadow);
    return out;
}

inline libliui_core_stroke_style
to_public_stroke_style(const StrokeStyle &style) {
    libliui_core_stroke_style out{};
    out.struct_size = sizeof(out);
    out.width = style.width;
    out.cap = static_cast<std::uint32_t>(style.cap);
    out.join = static_cast<std::uint32_t>(style.join);
    out.miter_limit = style.miter_limit;
    out.dashes = style.dashes.empty() ? nullptr : style.dashes.data();
    out.dash_count = static_cast<std::uint32_t>(style.dashes.size());
    out.dash_offset = style.dash_offset;
    return out;
}
} // namespace detail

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
fill_path_paint(const Canvas &canvas, const Path &path, const Paint &paint) {
    const libliui_core_paint public_paint = detail::to_public_paint(paint);
    return to_expected(libliui_core_canvas_fill_path_paint(
        canvas.native_handle(), path.native_handle(), &public_paint));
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
    const libliui_core_stroke_style public_style =
        detail::to_public_stroke_style(style);
    return to_expected(libliui_core_canvas_stroke_path_style(
        canvas.native_handle(), path.native_handle(),
        libliui_color{color.r, color.g, color.b, color.a}, &public_style));
}

[[nodiscard]] inline std::expected<void, Error>
stroke_path_paint(const Canvas &canvas, const Path &path, const Paint &paint,
                  const StrokeStyle &style) {
    const libliui_core_paint public_paint = detail::to_public_paint(paint);
    const libliui_core_stroke_style public_style =
        detail::to_public_stroke_style(style);
    return to_expected(libliui_core_canvas_stroke_path_paint(
        canvas.native_handle(), path.native_handle(), &public_paint,
        &public_style));
}


[[nodiscard]] inline std::expected<void, Error>
push_clip_path(const Canvas &canvas, const Path &path) {
    return to_expected(libliui_core_canvas_push_clip_path(
        canvas.native_handle(), path.native_handle()));
}

[[nodiscard]] inline std::expected<void, Error>
pop_clip_path(const Canvas &canvas) {
    return to_expected(
        libliui_core_canvas_pop_clip_path(canvas.native_handle()));
}

} // namespace libliui::core
