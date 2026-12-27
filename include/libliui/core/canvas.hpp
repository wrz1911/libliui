#pragma once

#include <cmath>
#include <cstdint>
#include <array>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <utility>

#include "libliui/core/canvas.h"
#include "libliui/core/error.hpp"

namespace libliui::core {

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

enum class ColorSpace : std::uint32_t {
    srgb = LIBLIUI_CORE_COLOR_SPACE_SRGB,
    scrgb_linear = LIBLIUI_CORE_COLOR_SPACE_SCRGB_LINEAR,
    bt2100_pq = LIBLIUI_CORE_COLOR_SPACE_BT2100_PQ,
    display_p3 = LIBLIUI_CORE_COLOR_SPACE_DISPLAY_P3,
    linear_bt2020 = LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020,
};

enum class PixelFormat : std::uint32_t {
    rgba8 = LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM,
    rgba16f = LIBLIUI_CORE_PIXEL_FORMAT_RGBA16_SFLOAT,
};

struct Matrix {
    float xx = 1.0f;
    float xy = 0.0f;
    float yx = 0.0f;
    float yy = 1.0f;
    float tx = 0.0f;
    float ty = 0.0f;
};

struct Shadow {
    Color color{0.0f, 0.0f, 0.0f, 0.0f};
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    float blur = 0.0f;
};

struct TextStyle {
    float size = 14.0f;
    Color color;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikethrough = false;
    bool overline = false;
    bool alternate = false;
    std::uint32_t weight = 0;
    std::string_view family;
    float line_height = 0.0f;
    float letter_spacing = 0.0f;
    Color decoration_color{0.0f, 0.0f, 0.0f, 0.0f};
    float decoration_thickness = 0.0f;
    libliui_text_underline_style underline_style =
        LIBLIUI_TEXT_UNDERLINE_SINGLE;
    Shadow shadow;
};

namespace detail {
inline libliui_shadow public_shadow(const Shadow &shadow) {
    return libliui_shadow{sizeof(libliui_shadow),
                          libliui_color{shadow.color.r, shadow.color.g,
                                        shadow.color.b, shadow.color.a},
                          shadow.offset_x, shadow.offset_y, shadow.blur};
}

inline libliui_text_style public_text_style(const TextStyle &style) {
    libliui_text_style result{};
    result.struct_size = sizeof(result);
    result.flags = (style.bold ? LIBLIUI_TEXT_STYLE_BOLD : 0u) |
                   (style.italic ? LIBLIUI_TEXT_STYLE_ITALIC : 0u) |
                   (style.underline ? LIBLIUI_TEXT_STYLE_UNDERLINE : 0u) |
                   (style.strikethrough
                        ? LIBLIUI_TEXT_STYLE_STRIKETHROUGH
                        : 0u) |
                   (style.overline ? LIBLIUI_TEXT_STYLE_OVERLINE : 0u) |
                   (style.alternate ? LIBLIUI_TEXT_STYLE_ALTERNATE : 0u);
    result.size = style.size;
    result.color =
        libliui_color{style.color.r, style.color.g, style.color.b,
                      style.color.a};
    result.weight = style.weight;
    result.family =
        style.family.empty() ? nullptr : style.family.data();
    result.family_length =
        static_cast<std::uint32_t>(style.family.size());
    result.line_height = style.line_height;
    result.letter_spacing = style.letter_spacing;
    result.decoration_color =
        libliui_color{style.decoration_color.r,
                      style.decoration_color.g,
                      style.decoration_color.b,
                      style.decoration_color.a};
    result.decoration_thickness = style.decoration_thickness;
    result.underline_style =
        static_cast<std::uint32_t>(style.underline_style);
    return result;
}
} // namespace detail

struct TextMetrics {
    float ascent = 0.0f;
    float descent = 0.0f;
    float line_height = 0.0f;
};

class Texture {
public:
    struct Size {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    Texture() = default;
    ~Texture() {
        if (handle_ != nullptr) {
            libliui_core_texture_destroy(handle_);
        }
    }

    Texture(const Texture &) = delete;
    Texture &operator=(const Texture &) = delete;

    Texture(Texture &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    Texture &operator=(Texture &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_texture_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] libliui_core_texture *native_handle() const noexcept {
        return handle_;
    }

    [[nodiscard]] std::expected<Size, Error> size() const {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        const libliui_result result = libliui_core_texture_get_size(
            handle_, &width, &height);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Size{width, height};
    }

private:
    friend class Canvas;
    explicit Texture(libliui_core_texture *handle) noexcept : handle_(handle) {}

    libliui_core_texture *handle_ = nullptr;
};

class Canvas {
public:
    /*
     * Non-owning view over a raw core canvas, for frame-local bridges (for
     * example a xun custom leaf calling libliui::ui helpers). The returned
     * object must not outlive the raw canvas.
     */
    [[nodiscard]] static Canvas from_native(libliui_core_canvas *handle) noexcept {
        return Canvas(handle);
    }

    struct Size {
        float width = 0.0f;
        float height = 0.0f;
        float scale = 1.0f;
    };

    [[nodiscard]] std::expected<Size, Error> size() const {
        float width = 0.0f, height = 0.0f, scale = 1.0f;
        const libliui_result result = libliui_core_canvas_get_size(handle_, &width, &height, &scale);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Size{width, height, scale};
    }

    // Non-owning frame-lifetime handle for advanced integration with
    // libliui_ui drawing helpers. Do not store beyond the frame callback.
    [[nodiscard]] libliui_core_canvas *native_handle() const noexcept {
        return handle_;
    }

    [[nodiscard]] std::expected<void, Error>
    fill_rect(Rect rect, Color color, float radius = 0.0f) const {
        return to_expected(libliui_core_canvas_fill_rect(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a},
            radius));
    }

    [[nodiscard]] std::expected<void, Error>
    fill_rect_rotated(Rect rect, Color color, float radius,
                      float angle) const {
        return to_expected(libliui_core_canvas_fill_rect_rotated(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a},
            radius, angle));
    }

    [[nodiscard]] std::expected<void, Error>
    fill_rect_radii(Rect rect, Color color,
                    std::array<float, 4> radii) const {
        return to_expected(libliui_core_canvas_fill_rect_radii(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a},
            radii.data()));
    }

    [[nodiscard]] std::expected<void, Error>
    stroke_rect(Rect rect, Color color, float radius = 0.0f, float width = 1.0f) const {
        return to_expected(libliui_core_canvas_stroke_rect(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a},
            radius,
            width));
    }

    [[nodiscard]] std::expected<void, Error>
    stroke_rect_rotated(Rect rect, Color color, float radius, float width,
                        float angle) const {
        return to_expected(libliui_core_canvas_stroke_rect_rotated(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a},
            radius, width, angle));
    }

    [[nodiscard]] std::expected<void, Error>
    fill_rect_gradient(Rect rect, Color top, Color bottom, float radius = 0.0f) const {
        return to_expected(libliui_core_canvas_fill_rect_gradient(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{top.r, top.g, top.b, top.a},
            libliui_color{bottom.r, bottom.g, bottom.b, bottom.a},
            radius));
    }

    [[nodiscard]] std::expected<void, Error>
    fill_rect_gradient_horizontal(Rect rect, Color left, Color right,
                                  float radius = 0.0f) const {
        return to_expected(
            libliui_core_canvas_fill_rect_gradient_horizontal(
                handle_,
                libliui_rect{rect.x, rect.y, rect.width, rect.height},
                libliui_color{left.r, left.g, left.b, left.a},
                libliui_color{right.r, right.g, right.b, right.a},
                radius));
    }

    [[nodiscard]] std::expected<void, Error>
    fill_rect_gradient_angled(Rect rect, Color start, Color end, float radius,
                              float angle) const {
        return to_expected(
            libliui_core_canvas_fill_rect_gradient_angled(
                handle_,
                libliui_rect{rect.x, rect.y, rect.width, rect.height},
                libliui_color{start.r, start.g, start.b, start.a},
                libliui_color{end.r, end.g, end.b, end.a}, radius, angle));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_shimmer(Rect rect, Color base, Color highlight, float radius,
                 float dx, float dy, float at, float half_width) const {
        libliui_core_shimmer band{};
        band.struct_size = sizeof(band);
        band.dx = dx;
        band.dy = dy;
        band.at = at;
        band.half_width = half_width;
        return to_expected(libliui_core_canvas_draw_shimmer(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{base.r, base.g, base.b, base.a},
            libliui_color{highlight.r, highlight.g, highlight.b,
                          highlight.a},
            radius, &band));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_wave(Rect rect, float filled, float amplitude, float wavelength,
              float phase, Color color, Color rest) const {
        return to_expected(libliui_core_canvas_draw_wave(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height}, filled,
            amplitude, wavelength, phase,
            libliui_color{color.r, color.g, color.b, color.a},
            libliui_color{rest.r, rest.g, rest.b, rest.a}));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_hairline(Rect rect, Color color) const {
        return to_expected(libliui_core_canvas_draw_hairline(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a}));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_arc(Rect rect, float thickness, float start_angle, float sweep_angle, Color color) const {
        return to_expected(libliui_core_canvas_draw_arc(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            thickness,
            start_angle,
            sweep_angle,
            libliui_color{color.r, color.g, color.b, color.a}));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_shadow(Rect rect, Color color, float radius = 0.0f, float blur = 12.0f) const {
        return to_expected(libliui_core_canvas_draw_shadow(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a},
            radius,
            blur));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_shadow_rotated(Rect rect, Color color, float radius, float blur,
                        float angle) const {
        return to_expected(libliui_core_canvas_draw_shadow_rotated(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a}, radius, blur,
            angle));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_shadow_cutout(Rect rect, Color color, float radius = 0.0f,
                       float blur = 12.0f) const {
        return to_expected(libliui_core_canvas_draw_shadow_cutout(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a}, radius,
            blur));
    }

    [[nodiscard]] std::expected<Texture, Error>
    create_texture(std::uint32_t width, std::uint32_t height,
                   std::span<const std::uint8_t> pixels,
                   std::uint32_t pitch = 0) const {
        libliui_core_texture *texture = nullptr;
        const libliui_result result = libliui_core_canvas_create_texture(
            handle_, width, height, pixels.data(), pitch, &texture);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Texture{texture};
    }

    [[nodiscard]] std::expected<Texture, Error>
    create_texture_ex(std::uint32_t width, std::uint32_t height,
                      std::span<const std::uint8_t> pixels,
                      std::uint32_t pitch, ColorSpace color_space,
                      PixelFormat pixel_format) const {
        const std::uint64_t bytes_per_pixel =
            pixel_format == PixelFormat::rgba8
                ? 4u
                : pixel_format == PixelFormat::rgba16f ? 8u : 0u;
        if (width == 0 || height == 0 || bytes_per_pixel == 0) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const std::uint64_t row =
            static_cast<std::uint64_t>(width) * bytes_per_pixel;
        const std::uint64_t stride = pitch == 0 ? row : pitch;
        if (row > std::numeric_limits<std::uint32_t>::max() ||
            stride < row ||
            static_cast<std::uint64_t>(pixels.size()) <
                static_cast<std::uint64_t>(height) * stride) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_texture_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.width = width;
        desc.height = height;
        desc.color_space = static_cast<std::uint32_t>(color_space);
        desc.pixel_format = static_cast<std::uint32_t>(pixel_format);
        desc.pitch = pitch;
        desc.pixels = pixels.data();
        libliui_core_texture *texture = nullptr;
        const libliui_result result =
            libliui_core_canvas_create_texture_ex(
                handle_, &desc, &texture);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Texture{texture};
    }

    [[nodiscard]] std::expected<void, Error>
    draw_texture(Rect rect, const Texture &texture,
                 Color tint = Color{1.0f, 1.0f, 1.0f, 1.0f},
                 float radius = 0.0f, float angle = 0.0f) const {
        return to_expected(libliui_core_canvas_draw_texture(
            handle_, texture.native_handle(),
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{tint.r, tint.g, tint.b, tint.a}, radius, angle));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_texture_shadow(Rect rect, const Texture &texture,
                        Shadow shadow) const {
        const libliui_shadow c_shadow = detail::public_shadow(shadow);
        return to_expected(libliui_core_canvas_draw_texture_shadow(
            handle_, texture.native_handle(),
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            &c_shadow));
    }

    [[nodiscard]] std::expected<void, Error> save() const {
        return to_expected(libliui_core_canvas_save(handle_));
    }

    [[nodiscard]] std::expected<void, Error> restore() const {
        return to_expected(libliui_core_canvas_restore(handle_));
    }

    [[nodiscard]] std::expected<void, Error> translate(float x, float y) const {
        return to_expected(libliui_core_canvas_translate(handle_, x, y));
    }

    [[nodiscard]] std::expected<void, Error> scale(float x, float y) const {
        return to_expected(libliui_core_canvas_scale(handle_, x, y));
    }

    [[nodiscard]] std::expected<void, Error> rotate(float radians) const {
        return to_expected(libliui_core_canvas_rotate(handle_, radians));
    }

    [[nodiscard]] std::expected<void, Error> set_alpha(float alpha) const {
        return to_expected(libliui_core_canvas_set_alpha(handle_, alpha));
    }

    [[nodiscard]] std::expected<float, Error> alpha() const {
        float value = 0.0f;
        const libliui_result result =
            libliui_core_canvas_get_alpha(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return value;
    }

    [[nodiscard]] std::expected<Matrix, Error> transform() const {
        libliui_core_matrix matrix{};
        const libliui_result result =
            libliui_core_canvas_get_transform(handle_, &matrix);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Matrix{matrix.xx, matrix.xy, matrix.yx,
                      matrix.yy, matrix.tx, matrix.ty};
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> layer_depth() const {
        std::uint32_t depth = 0;
        const libliui_result result =
            libliui_core_canvas_get_layer_depth(handle_, &depth);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return depth;
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> clip_depth() const {
        std::uint32_t depth = 0;
        const libliui_result result =
            libliui_core_canvas_get_clip_depth(handle_, &depth);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return depth;
    }

    [[nodiscard]] std::expected<void, Error> push_clip(Rect rect) const {
        return to_expected(libliui_core_canvas_push_clip(
            handle_,
            libliui_rect{rect.x, rect.y, rect.width, rect.height}));
    }

    [[nodiscard]] std::expected<void, Error> pop_clip() const {
        return to_expected(libliui_core_canvas_pop_clip(handle_));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_text(float x, float baseline, std::string_view text, TextStyle style) const {
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const libliui_text_style c_style =
            detail::public_text_style(style);
        if (style.shadow.color.a > 0.0f) {
            const libliui_shadow c_shadow =
                detail::public_shadow(style.shadow);
            return to_expected(libliui_core_canvas_draw_text_shadow(
                handle_, x, baseline, text.data(),
                static_cast<std::uint32_t>(text.size()), &c_style,
                &c_shadow));
        }
        return to_expected(libliui_core_canvas_draw_text(
            handle_, x, baseline, text.data(),
            static_cast<std::uint32_t>(text.size()), &c_style));
    }

    [[nodiscard]] std::expected<float, Error>
    measure_text(std::string_view text, TextStyle style) const {
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const libliui_text_style c_style =
            detail::public_text_style(style);
        float width = 0.0f;
        const libliui_result result = libliui_core_canvas_measure_text(
            handle_,
            text.data(),
            static_cast<std::uint32_t>(text.size()),
            &c_style,
            &width);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return width;
    }

    [[nodiscard]] std::expected<TextMetrics, Error>
    text_metrics(TextStyle style) const {
        if (!std::isfinite(style.size) || style.size <= 0.0f) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const libliui_text_style c_style =
            detail::public_text_style(style);
        libliui_core_text_metrics metrics{};
        metrics.struct_size = sizeof(metrics);
        const libliui_result result = libliui_core_canvas_text_metrics(
            handle_, &c_style, &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return TextMetrics{metrics.ascent, metrics.descent,
                           metrics.line_height};
    }

    [[nodiscard]] std::expected<void, Error>
    set_text_oversample(float factor) const {
        return to_expected(
            libliui_core_canvas_set_text_oversample(handle_, factor));
    }

    [[nodiscard]] std::expected<void, Error>
    draw_icon(std::string_view name, Rect rect, Color color) const {
        if (name.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_canvas_draw_icon(
            handle_,
            name.data(),
            static_cast<std::uint32_t>(name.size()),
            libliui_rect{rect.x, rect.y, rect.width, rect.height},
            libliui_color{color.r, color.g, color.b, color.a}));
    }

private:
    friend class Window;
    explicit Canvas(libliui_core_canvas *handle) noexcept : handle_(handle) {}

    libliui_core_canvas *handle_ = nullptr;
};

[[nodiscard]] inline std::expected<void, Error>
register_icon(std::string_view name, std::string_view svg) {
    if (name.size() > std::numeric_limits<std::uint32_t>::max() ||
        svg.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    return to_expected(libliui_core_register_icon(
        name.data(),
        static_cast<std::uint32_t>(name.size()),
        svg.data(),
        static_cast<std::uint32_t>(svg.size())));
}

[[nodiscard]] inline std::expected<void, Error> unregister_icon(std::string_view name) {
    if (name.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    return to_expected(libliui_core_unregister_icon(
        name.data(), static_cast<std::uint32_t>(name.size())));
}

} // namespace libliui::core
