#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <string_view>

#include "libliui/core/canvas.h"
#include "libliui/core/layer.h"
#include "libliui/core/path.h"
#include "gfx/mask_blur.hpp"
#include "text/icons.hpp"
#include "text/public_style.hpp"
#include "ui/cell_glyphs.hpp"
#include "ui/painter.hpp"

namespace {

bool valid_canvas(const libliui_core_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->active && canvas->painter != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_color(libliui_color color) noexcept {
    return std::isfinite(color.r) && std::isfinite(color.g) &&
           std::isfinite(color.b) && std::isfinite(color.a);
}

bool valid_shadow(const libliui_shadow *shadow) noexcept {
    return shadow != nullptr &&
           shadow->struct_size >= sizeof(*shadow) &&
           valid_color(shadow->color) &&
           std::isfinite(shadow->offset_x) &&
           std::isfinite(shadow->offset_y) &&
           std::isfinite(shadow->blur) && shadow->blur >= 0.0f;
}

bool valid_text_style(const libliui_text_style *style) noexcept {
    return style != nullptr &&
           libliui::text::public_style::valid(*style);
}

libliui::ui::TextStyle make_text_style(const libliui_text_style *style,
                                       const libliui_shadow *shadow = nullptr) {
    libliui::ui::TextStyle result{
        .size = style->size,
        .color = libliui::ui::Color{style->color.r, style->color.g,
                                    style->color.b, style->color.a},
        .features = libliui::text::public_style::features(*style),
        .silhouette = false,
        .family = libliui::text::public_style::family(*style),
        .face = libliui::text::no_face,
        .line_height =
            libliui::text::public_style::line_height(*style),
        .letter_spacing =
            libliui::text::public_style::letter_spacing(*style),
        .decoration_color =
            [&] {
                const libliui_color color =
                    libliui::text::public_style::decoration_color(*style);
                return libliui::ui::Color{color.r, color.g, color.b,
                                          color.a};
            }(),
        .decoration_thickness =
            libliui::text::public_style::decoration_thickness(*style),
        .underline_style = static_cast<libliui::ui::TextUnderlineStyle>(
            libliui::text::public_style::underline_style(*style)),
    };
    if (shadow != nullptr && shadow->color.a > 0.0f) {
        result.shadow_color =
            libliui::ui::Color{shadow->color.r, shadow->color.g,
                               shadow->color.b, shadow->color.a};
        result.shadow_offset_x = shadow->offset_x;
        result.shadow_offset_y = shadow->offset_y;
        result.shadow_blur = shadow->blur;
    }
    return result;
}

namespace {
    bool legacy_transform_identity(const libliui::geom::Affine &transform) {
        constexpr double epsilon = 1.0e-9;
        return std::abs(transform.xx - 1.0) <= epsilon &&
               std::abs(transform.xy) <= epsilon &&
               std::abs(transform.yx) <= epsilon &&
               std::abs(transform.yy - 1.0) <= epsilon &&
               std::abs(transform.tx) <= epsilon &&
               std::abs(transform.ty) <= epsilon;
    }

    bool legacy_transform_invert(const libliui::geom::Affine &transform,
                                 libliui::geom::Affine &inverse) {
        const double determinant =
            transform.xx * transform.yy - transform.xy * transform.yx;
        if (!std::isfinite(determinant) ||
            std::abs(determinant) <= 1.0e-12) {
            return false;
        }
        inverse.xx = transform.yy / determinant;
        inverse.xy = -transform.xy / determinant;
        inverse.yx = -transform.yx / determinant;
        inverse.yy = transform.xx / determinant;
        inverse.tx = -(inverse.xx * transform.tx +
                       inverse.xy * transform.ty);
        inverse.ty = -(inverse.yx * transform.tx +
                       inverse.yy * transform.ty);
        return std::isfinite(inverse.xx) && std::isfinite(inverse.xy) &&
               std::isfinite(inverse.yx) && std::isfinite(inverse.yy) &&
               std::isfinite(inverse.tx) && std::isfinite(inverse.ty);
    }

    bool legacy_transform_needed(const libliui_core_canvas *canvas) {
        return canvas != nullptr && !canvas->legacy_transform_disabled &&
               !legacy_transform_identity(canvas->transform);
    }

    struct LegacyTransformSuspension {
        libliui_core_canvas *canvas = nullptr;
        bool previous = false;

        explicit LegacyTransformSuspension(libliui_core_canvas *value)
        : canvas(value), previous(value->legacy_transform_disabled) {
            canvas->legacy_transform_disabled = true;
        }

        ~LegacyTransformSuspension() {
            canvas->legacy_transform_disabled = previous;
        }
    };

    template <typename Draw>
    libliui_result legacy_transform_draw(libliui_core_canvas *canvas,
                                          Draw &&draw) {
        try {
            libliui::geom::Affine inverse;
            if (!legacy_transform_invert(canvas->transform, inverse)) {
                return LIBLIUI_RESULT_OK;
            }
            const libliui::gfx::MaterialId material =
                canvas->renderer != nullptr
                    ? canvas->renderer->legacy_transform_material()
                    : 0;
            if (material == 0) {
                return LIBLIUI_RESULT_INTERNAL;
            }
            const double width = canvas->width;
            const double height = canvas->height;
            if (!(width > 0.0) || !(height > 0.0)) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            std::array<std::array<float, 4>, 4> uniforms{};
            uniforms[0] = {
                static_cast<float>(inverse.xx),
                static_cast<float>(inverse.xy * height / width),
                static_cast<float>(inverse.tx / width), 0.0f};
            uniforms[1] = {
                static_cast<float>(inverse.yx * width / height),
                static_cast<float>(inverse.yy),
                static_cast<float>(inverse.ty / height), 0.0f};

            libliui_core_layer *layer = nullptr;
            libliui_result result =
                libliui_core_layer_create(canvas, &layer);
            if (result != LIBLIUI_RESULT_OK || layer == nullptr) {
                return result == LIBLIUI_RESULT_OK
                           ? LIBLIUI_RESULT_INVALID_STATE
                           : result;
            }
            struct LayerCleanup {
                libliui_core_layer *layer = nullptr;
                ~LayerCleanup() {
                    if (layer != nullptr) {
                        libliui_core_layer_destroy(layer);
                    }
                }
            } cleanup{layer};
            result = libliui_core_layer_configure_transform(
                layer, material, uniforms);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            result = libliui_core_canvas_begin_layer(canvas, layer);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            if (canvas->draw_observer != nullptr) {
                (void)libliui_core_canvas_set_draw_observer(
                    canvas, canvas->draw_observer,
                    canvas->draw_observer_userdata);
            }
            libliui_result draw_result = LIBLIUI_RESULT_OK;
            {
                LegacyTransformSuspension suspension(canvas);
                draw_result = draw();
            }
            const libliui_result end_result =
                libliui_core_canvas_end_layer(canvas);
            if (canvas->draw_observer != nullptr) {
                (void)libliui_core_canvas_set_draw_observer(
                    canvas, canvas->draw_observer,
                    canvas->draw_observer_userdata);
            }
            return draw_result != LIBLIUI_RESULT_OK ? draw_result
                                                    : end_result;
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }
} // namespace

libliui_result draw_text_impl(libliui_core_canvas *canvas, float x,
                              float baseline, const char *utf8,
                              std::uint32_t utf8_length,
                              const libliui_text_style *style,
                              const libliui_shadow *shadow) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_text_style(style) ||
        (shadow != nullptr && !valid_shadow(shadow))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!std::isfinite(x) || !std::isfinite(baseline)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const libliui::ui::TextStyle text_style =
            make_text_style(style, shadow);
        const std::string_view text =
            utf8 == nullptr ? std::string_view{}
                            : std::string_view(utf8, utf8_length);
        const float width =
            canvas->painter->text(x, baseline, text, text_style);
        if (width > 0.0f && !text.empty()) {
            canvas->painter->text_decorations(
                x, x + width, baseline, text_style,
                (style->flags & LIBLIUI_TEXT_STYLE_UNDERLINE) != 0,
                (style->flags & LIBLIUI_TEXT_STYLE_STRIKETHROUGH) != 0,
                (style->flags & LIBLIUI_TEXT_STYLE_OVERLINE) != 0);
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

} // namespace

extern "C" libliui_result
libliui_core_register_icon(const char *name,
                           std::uint32_t name_length,
                           const char *svg,
                           std::uint32_t svg_length) {
    if (name == nullptr || name_length == 0 || svg == nullptr || svg_length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return libliui::text::register_icon(
                   std::string_view(name, name_length), std::string_view(svg, svg_length))
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_unregister_icon(const char *name, std::uint32_t name_length) {
    if (name == nullptr || name_length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        (void)libliui::text::unregister_icon(std::string_view(name, name_length));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_get_size(libliui_core_canvas *canvas,
                             float *out_width,
                             float *out_height,
                             float *out_scale) {
    if (out_width == nullptr || out_height == nullptr || out_scale == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    *out_width = canvas->width;
    *out_height = canvas->height;
    *out_scale = canvas->scale;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_canvas_fill_rect(libliui_core_canvas *canvas,
                              libliui_rect rect,
                              libliui_color color,
                              float radius) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(radius) || radius < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_fill_rect(canvas, rect, color, radius);
        });
    }

    try {
        canvas->painter->rect(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{color.r, color.g, color.b, color.a},
            radius);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_stroke_rect(libliui_core_canvas *canvas,
                                libliui_rect rect,
                                libliui_color color,
                                float radius,
                                float width) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(radius) || radius < 0.0f ||
        !std::isfinite(width) || width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_stroke_rect(canvas, rect, color, radius, width);
        });
    }

    try {
        canvas->painter->rect(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{0.0f, 0.0f, 0.0f, 0.0f},
            radius,
            libliui::ui::Color{color.r, color.g, color.b, color.a},
            width);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_fill_rect_rotated(libliui_core_canvas *canvas,
                                      libliui_rect rect,
                                      libliui_color color,
                                      float radius,
                                      float angle) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(radius) ||
        radius < 0.0f || !std::isfinite(angle)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_fill_rect_rotated(canvas, rect, color, radius, angle);
        });
    }

    try {
        canvas->painter->rect(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{color.r, color.g, color.b, color.a},
            radius, libliui::ui::Color{0.0f, 0.0f, 0.0f, 0.0f}, 0.0f,
            angle);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_fill_rect_radii(libliui_core_canvas *canvas,
                                    libliui_rect rect,
                                    libliui_color color,
                                    const float *radii) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || radii == nullptr ||
        !std::isfinite(radii[0]) || !std::isfinite(radii[1]) ||
        !std::isfinite(radii[2]) || !std::isfinite(radii[3]) ||
        radii[0] < 0.0f || radii[1] < 0.0f || radii[2] < 0.0f ||
        radii[3] < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_fill_rect_radii(canvas, rect, color, radii);
        });
    }

    try {
        canvas->painter->rect(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{color.r, color.g, color.b, color.a},
            std::array<float, 4>{radii[0], radii[1], radii[2], radii[3]});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_stroke_rect_rotated(libliui_core_canvas *canvas,
                                        libliui_rect rect,
                                        libliui_color color,
                                        float radius,
                                        float width,
                                        float angle) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(radius) ||
        radius < 0.0f || !std::isfinite(width) || width <= 0.0f ||
        !std::isfinite(angle)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_stroke_rect_rotated(canvas, rect, color, radius, width, angle);
        });
    }

    try {
        canvas->painter->rect(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{0.0f, 0.0f, 0.0f, 0.0f}, radius,
            libliui::ui::Color{color.r, color.g, color.b, color.a}, width,
            angle);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_fill_rect_gradient(libliui_core_canvas *canvas,
                                       libliui_rect rect,
                                       libliui_color top,
                                       libliui_color bottom,
                                       float radius) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(top) || !valid_color(bottom) ||
        !std::isfinite(radius) || radius < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_fill_rect_gradient(canvas, rect, top, bottom, radius);
        });
    }

    try {
        canvas->painter->gradient(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{top.r, top.g, top.b, top.a},
            libliui::ui::Color{bottom.r, bottom.g, bottom.b, bottom.a},
            radius);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_fill_rect_gradient_horizontal(
    libliui_core_canvas *canvas,
    libliui_rect rect,
    libliui_color left,
    libliui_color right,
    float radius) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(left) || !valid_color(right) ||
        !std::isfinite(radius) || radius < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_fill_rect_gradient_horizontal(canvas, rect, left, right, radius);
        });
    }

    try {
        canvas->painter->hgradient(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{left.r, left.g, left.b, left.a},
            libliui::ui::Color{right.r, right.g, right.b, right.a}, radius);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_fill_rect_gradient_angled(
    libliui_core_canvas *canvas,
    libliui_rect rect,
    libliui_color start,
    libliui_color end,
    float radius,
    float angle) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(start) || !valid_color(end) ||
        !std::isfinite(radius) || radius < 0.0f ||
        !std::isfinite(angle)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_fill_rect_gradient_angled(canvas, rect, start, end, radius, angle);
        });
    }

    try {
        canvas->painter->gradient(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{start.r, start.g, start.b, start.a},
            libliui::ui::Color{end.r, end.g, end.b, end.a}, radius, angle);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_shimmer(libliui_core_canvas *canvas,
                                 libliui_rect rect,
                                 libliui_color base,
                                 libliui_color highlight,
                                 float radius,
                                 const libliui_core_shimmer *band) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(base) ||
        !valid_color(highlight) || !std::isfinite(radius) ||
        radius < 0.0f || band == nullptr ||
        band->struct_size < sizeof(*band) || !std::isfinite(band->dx) ||
        !std::isfinite(band->dy) || !std::isfinite(band->at) ||
        !std::isfinite(band->half_width) || band->half_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_shimmer(canvas, rect, base, highlight, radius, band);
        });
    }

    try {
        libliui::ui::Shimmer shimmer{};
        shimmer.dx = band->dx;
        shimmer.dy = band->dy;
        shimmer.at = band->at;
        shimmer.half_width = band->half_width;
        canvas->painter->shimmer(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{base.r, base.g, base.b, base.a},
            libliui::ui::Color{highlight.r, highlight.g, highlight.b,
                               highlight.a},
            radius, shimmer);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_wave(libliui_core_canvas *canvas,
                              libliui_rect rect,
                              float filled,
                              float amplitude,
                              float wavelength,
                              float phase,
                              libliui_color color,
                              libliui_color rest) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !valid_color(rest) ||
        !std::isfinite(filled) || !std::isfinite(amplitude) ||
        amplitude < 0.0f || !std::isfinite(wavelength) ||
        wavelength <= 0.0f || !std::isfinite(phase)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_wave(canvas, rect, filled, amplitude, wavelength, phase, color, rest);
        });
    }

    try {
        canvas->painter->wave(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            std::clamp(filled, 0.0f, rect.width), amplitude, wavelength,
            phase, libliui::ui::Color{color.r, color.g, color.b, color.a},
            libliui::ui::Color{rest.r, rest.g, rest.b, rest.a});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_hairline(libliui_core_canvas *canvas,
                                  libliui_rect rect,
                                  libliui_color color) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_hairline(canvas, rect, color);
        });
    }

    try {
        canvas->painter->hairline(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{color.r, color.g, color.b, color.a});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_arc(libliui_core_canvas *canvas,
                             libliui_rect rect,
                             float thickness,
                             float start_angle,
                             float sweep_angle,
                             libliui_color color) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(thickness) ||
        thickness <= 0.0f || !std::isfinite(start_angle) || !std::isfinite(sweep_angle)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_arc(canvas, rect, thickness, start_angle, sweep_angle, color);
        });
    }

    try {
        canvas->painter->arc(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            thickness,
            start_angle,
            sweep_angle,
            libliui::ui::Color{color.r, color.g, color.b, color.a});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_shadow(libliui_core_canvas *canvas,
                                libliui_rect rect,
                                libliui_color color,
                                float radius,
                                float blur) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(radius) || radius < 0.0f ||
        !std::isfinite(blur) || blur <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_shadow(canvas, rect, color, radius, blur);
        });
    }

    try {
        canvas->painter->shadow(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            radius,
            blur,
            libliui::ui::Color{color.r, color.g, color.b, color.a});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_shadow_rotated(libliui_core_canvas *canvas,
                                        libliui_rect rect,
                                        libliui_color color,
                                        float radius,
                                        float blur,
                                        float angle) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(radius) ||
        radius < 0.0f || !std::isfinite(blur) || blur <= 0.0f ||
        !std::isfinite(angle)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_shadow_rotated(canvas, rect, color, radius, blur, angle);
        });
    }

    try {
        canvas->painter->shadow(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            radius, blur,
            libliui::ui::Color{color.r, color.g, color.b, color.a}, false,
            std::nullopt, angle);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_shadow_cutout(libliui_core_canvas *canvas,
                                       libliui_rect rect,
                                       libliui_color color,
                                       float radius,
                                       float blur) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect) || !valid_color(color) || !std::isfinite(radius) ||
        radius < 0.0f || !std::isfinite(blur) || blur <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_shadow_cutout(canvas, rect, color, radius, blur);
        });
    }

    try {
        canvas->painter->shadow(
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            radius, blur,
            libliui::ui::Color{color.r, color.g, color.b, color.a}, true,
            std::nullopt);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_push_clip(libliui_core_canvas *canvas, libliui_rect rect) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    if (legacy_transform_needed(canvas)) {
        libliui_core_path *clip_path = nullptr;
        libliui_result result = libliui_core_path_create(&clip_path);
        if (result == LIBLIUI_RESULT_OK && clip_path == nullptr) {
            result = LIBLIUI_RESULT_INVALID_STATE;
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_path_move_to(clip_path, rect.x, rect.y);
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_path_line_to(
                clip_path, rect.x + rect.width, rect.y);
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_path_line_to(
                clip_path, rect.x + rect.width, rect.y + rect.height);
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_path_line_to(
                clip_path, rect.x, rect.y + rect.height);
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_path_close(clip_path);
        }
        if (result == LIBLIUI_RESULT_OK) {
            result = libliui_core_canvas_push_clip_path(canvas, clip_path);
        }
        if (clip_path != nullptr) {
            libliui_core_path_destroy(clip_path);
        }
        if (result == LIBLIUI_RESULT_OK) {
            if (!canvas->path_clip_legacy.empty()) {
                canvas->path_clip_legacy.back() = 1;
            } else {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }
        return result;
    }
    try {
        canvas->painter->push_clip(libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height});
        ++canvas->clip_depth;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_pop_clip(libliui_core_canvas *canvas) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (canvas->clip_depth > 0) {
        canvas->painter->pop_clip();
        --canvas->clip_depth;
        return LIBLIUI_RESULT_OK;
    }
    if (canvas->active_layer != nullptr &&
        !canvas->path_clip_layers.empty() &&
        canvas->active_layer == canvas->path_clip_layers.back() &&
        !canvas->path_clip_legacy.empty() &&
        canvas->path_clip_legacy.back() != 0) {
        return libliui_core_canvas_pop_clip_path(canvas);
    }
    return LIBLIUI_RESULT_INVALID_STATE;
}

namespace {

bool texture_source_format(std::uint32_t color_space,
                           std::uint32_t pixel_format,
                           std::uint32_t &bytes_per_pixel,
                           VkFormat &format) noexcept {
    if (color_space > LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020) {
        return false;
    }
    if (pixel_format == LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM) {
        bytes_per_pixel = 4;
        format = VK_FORMAT_R8G8B8A8_UNORM;
        return true;
    }
    if (pixel_format == LIBLIUI_CORE_PIXEL_FORMAT_RGBA16_SFLOAT) {
        bytes_per_pixel = 8;
        format = VK_FORMAT_R16G16B16A16_SFLOAT;
        return true;
    }
    return false;
}

libliui_result create_texture_impl(
    libliui_core_canvas *canvas, std::uint32_t width,
    std::uint32_t height, const void *pixels, std::uint32_t pitch,
    std::uint32_t color_space, std::uint32_t pixel_format,
    libliui_core_texture **out_texture) {
    if (!valid_canvas(canvas) || out_texture == nullptr || width == 0 ||
        height == 0 || pixels == nullptr ||
        canvas->renderer == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_texture = nullptr;
    std::uint32_t bytes_per_pixel = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    if (!texture_source_format(color_space, pixel_format,
                               bytes_per_pixel, format)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::uint64_t row_bytes =
        static_cast<std::uint64_t>(width) * bytes_per_pixel;
    if (row_bytes > std::numeric_limits<std::uint32_t>::max()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (pitch == 0) {
        pitch = static_cast<std::uint32_t>(row_bytes);
    }
    if (pitch < row_bytes) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    auto *texture = new (std::nothrow) libliui_core_texture{};
    if (texture == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    texture->renderer = canvas->renderer;
    texture->generation = canvas->renderer->generation();
    texture->width = width;
    texture->height = height;
    texture->color_space = color_space;
    bool created = false;
    try {
        texture->alpha.resize(static_cast<std::size_t>(width) * height);
        const auto *source = static_cast<const std::uint8_t *>(pixels);
        if (pixel_format == LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM) {
            for (std::uint32_t y = 0; y < height; ++y) {
                for (std::uint32_t x = 0; x < width; ++x) {
                    texture->alpha[
                        static_cast<std::size_t>(y) * width + x] =
                        source[static_cast<std::size_t>(y) * pitch +
                               x * 4u + 3u];
                }
            }
        } else {
            for (std::uint32_t y = 0; y < height; ++y) {
                for (std::uint32_t x = 0; x < width; ++x) {
                    const std::size_t offset =
                        static_cast<std::size_t>(y) * pitch + x * 8u;
                    std::uint16_t half_alpha = 0;
                    std::memcpy(&half_alpha, source + offset + 6u, 2u);
                    const float alpha = std::clamp(
                        libliui::gfx::finite_or_zero(
                            libliui::gfx::half_to_float(half_alpha)),
                        0.0f, 1.0f);
                    texture->alpha[
                        static_cast<std::size_t>(y) * width + x] =
                        static_cast<std::uint8_t>(
                            std::lround(alpha * 255.0f));
                }
            }
        }
        texture->id = canvas->renderer->create_texture(
            width, height, format, true);
        created = true;
        canvas->renderer->upload(texture->id, 0, 0, width, height, pixels,
                                 pitch);
        *out_texture = texture;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        if (created) {
            canvas->renderer->destroy_texture(texture->id);
        }
        delete texture;
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        if (created) {
            canvas->renderer->destroy_texture(texture->id);
        }
        delete texture;
        return LIBLIUI_RESULT_INTERNAL;
    }
}

} // namespace

extern "C" libliui_result
libliui_core_canvas_create_texture(libliui_core_canvas *canvas,
                                   std::uint32_t width,
                                   std::uint32_t height,
                                   const std::uint8_t *pixels,
                                   std::uint32_t pitch,
                                   libliui_core_texture **out_texture) {
    return create_texture_impl(
        canvas, width, height, pixels, pitch,
        LIBLIUI_CORE_COLOR_SPACE_SRGB,
        LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM, out_texture);
}

extern "C" libliui_result
libliui_core_canvas_create_texture_ex(
    libliui_core_canvas *canvas, const libliui_core_texture_desc *desc,
    libliui_core_texture **out_texture) {
    if (desc == nullptr || out_texture == nullptr ||
        desc->struct_size < sizeof(*desc)) {
        if (out_texture != nullptr) {
            *out_texture = nullptr;
        }
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return create_texture_impl(
        canvas, desc->width, desc->height, desc->pixels, desc->pitch,
        desc->color_space, desc->pixel_format, out_texture);
}

extern "C" libliui_result
libliui_core_canvas_draw_texture(libliui_core_canvas *canvas,
                                 const libliui_core_texture *texture,
                                 libliui_rect rect, libliui_color tint,
                                 float radius, float angle) {
    if (!valid_canvas(canvas) || texture == nullptr ||
        texture->renderer != canvas->renderer ||
        texture->generation != canvas->renderer->generation() ||
        !valid_rect(rect) ||
        !valid_color(tint) || !std::isfinite(radius) || radius < 0.0f ||
        !std::isfinite(angle)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_texture(canvas, texture, rect, tint, radius, angle);
        });
    }

    canvas->painter->image(
        {rect.x, rect.y, rect.width, rect.height}, texture->id, radius,
        {tint.r, tint.g, tint.b, tint.a}, {0.0f, 0.0f, 1.0f, 1.0f}, false,
        angle, false, 0u, texture->color_space);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_canvas_draw_texture_shadow(
    libliui_core_canvas *canvas, const libliui_core_texture *texture,
    libliui_rect rect, const libliui_shadow *shadow) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (texture == nullptr || texture->renderer != canvas->renderer ||
        texture->generation != canvas->renderer->generation() ||
        !valid_rect(rect) || !valid_shadow(shadow) ||
        texture->alpha.empty()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_texture_shadow(canvas, texture, rect, shadow);
        });
    }

    const float scale_x = static_cast<float>(texture->width) / rect.width;
    const float scale_y = static_cast<float>(texture->height) / rect.height;
    const float blur_source = shadow->blur * std::max(scale_x, scale_y);
    const std::uint32_t blur_q = static_cast<std::uint32_t>(
        std::max(0.0f, std::round(blur_source * 4.0f)));
    auto *cache = const_cast<libliui_core_texture *>(texture);
    const libliui_core_texture_shadow *cached = nullptr;
    for (const auto &entry : cache->shadows) {
        if (entry.blur_q == blur_q) {
            cached = &entry;
            break;
        }
    }
    if (cached == nullptr) {
        try {
            const auto mask = libliui::gfx::blur_alpha_mask(
                texture->alpha.data(), static_cast<int>(texture->width),
                static_cast<int>(texture->height),
                static_cast<int>(texture->width), 0, 1,
                static_cast<float>(blur_q) / 4.0f);
            if (mask.width == 0 || mask.height == 0) {
                return LIBLIUI_RESULT_INTERNAL;
            }
            libliui_core_texture_shadow entry;
            entry.id = canvas->renderer->create_texture(
                mask.width, mask.height, VK_FORMAT_R8_UNORM, true);
            bool created = true;
            try {
                canvas->renderer->upload(
                    entry.id, 0, 0, mask.width, mask.height,
                    mask.pixels.data(), mask.width);
            } catch (...) {
                canvas->renderer->destroy_texture(entry.id);
                created = false;
                throw;
            }
            if (!created) {
                return LIBLIUI_RESULT_INTERNAL;
            }
            entry.width = mask.width;
            entry.height = mask.height;
            entry.pad = mask.pad;
            entry.blur_q = blur_q;
            entry.source_width = static_cast<float>(texture->width);
            entry.source_height = static_cast<float>(texture->height);
            cache->shadows.push_back(entry);
            cached = &cache->shadows.back();
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }
    canvas->painter->texture_shadow(
        {rect.x, rect.y, rect.width, rect.height}, cached->id,
        libliui::ui::Color{shadow->color.r, shadow->color.g,
                           shadow->color.b, shadow->color.a},
        shadow->offset_x, shadow->offset_y, cached->source_width,
        cached->source_height, static_cast<float>(cached->width),
        static_cast<float>(cached->height), static_cast<float>(cached->pad));
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_core_texture_destroy(libliui_core_texture *texture) {
    if (texture == nullptr) {
        return;
    }
    try {
        if (texture->renderer != nullptr &&
            texture->generation ==
                texture->renderer->generation()) {
            for (const libliui_core_texture_shadow &shadow : texture->shadows) {
                texture->renderer->defer_destroy_texture(shadow.id);
            }
            texture->renderer->defer_destroy_texture(texture->id);
        }
    } catch (...) {
    }
    delete texture;
}

extern "C" libliui_result
libliui_core_texture_get_size(const libliui_core_texture *texture,
                              std::uint32_t *out_width,
                              std::uint32_t *out_height) {
    if (texture == nullptr || out_width == nullptr ||
        out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = texture->width;
    *out_height = texture->height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_canvas_draw_icon(libliui_core_canvas *canvas,
                              const char *name,
                              std::uint32_t name_length,
                              libliui_rect rect,
                              libliui_color color) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (name == nullptr || name_length == 0 || !valid_rect(rect) || !valid_color(color)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_icon(canvas, name, name_length, rect, color);
        });
    }

    try {
        canvas->painter->icon(
            std::string_view(name, name_length),
            libliui::ui::Rect{rect.x, rect.y, rect.width, rect.height},
            libliui::ui::Color{color.r, color.g, color.b, color.a});
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_text(libliui_core_canvas *canvas,
                              float x,
                              float baseline,
                              const char *utf8,
                              std::uint32_t utf8_length,
                              const libliui_text_style *style) {
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_text(canvas, x, baseline, utf8, utf8_length, style);
        });
    }

    return draw_text_impl(canvas, x, baseline, utf8, utf8_length, style,
                          nullptr);
}

extern "C" libliui_result
libliui_core_canvas_draw_text_shadow(libliui_core_canvas *canvas, float x,
                                     float baseline, const char *utf8,
                                     std::uint32_t utf8_length,
                                     const libliui_text_style *style,
                                     const libliui_shadow *shadow) {
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_text_shadow(canvas, x, baseline, utf8, utf8_length, style, shadow);
        });
    }

    return draw_text_impl(canvas, x, baseline, utf8, utf8_length, style,
                          shadow);
}

extern "C" libliui_result
libliui_core_canvas_measure_text(libliui_core_canvas *canvas,
                                 const char *utf8,
                                 std::uint32_t utf8_length,
                                 const libliui_text_style *style,
                                 float *out_width) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out_width == nullptr || !valid_text_style(style)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (utf8 == nullptr && utf8_length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    try {
        const libliui::ui::TextStyle text_style = make_text_style(style);
        const std::string_view text = utf8 == nullptr ? std::string_view{} : std::string_view(utf8, utf8_length);
        *out_width = canvas->painter->measure(text, text_style);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_text_metrics(libliui_core_canvas *canvas,
                                 const libliui_text_style *style,
                                 libliui_core_text_metrics *out_metrics) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (out_metrics == nullptr ||
        out_metrics->struct_size < sizeof(*out_metrics) ||
        !valid_text_style(style)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const libliui::ui::TextStyle text_style =
            make_text_style(style);
        const float base_ascent = canvas->painter->ascent(text_style);
        const float base_descent = canvas->painter->descent(text_style);
        const float specified = text_style.line_height;
        const float line_height =
            std::max(base_ascent + base_descent, specified);
        const float ascent =
            base_ascent + (line_height - base_ascent - base_descent) * 0.5f;
        const float descent = line_height - ascent;
        out_metrics->ascent = ascent;
        out_metrics->descent = descent;
        out_metrics->line_height = line_height;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_draw_text_cells(libliui_core_canvas *canvas,
                                    float x, float y,
                                    float cell_width, float cell_height,
                                    const libliui_core_text_cell *cells,
                                    std::uint32_t cell_count) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(cell_width) || !std::isfinite(cell_height) ||
        cell_width <= 0.0f || cell_height <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (cell_count != 0 && cells == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    constexpr double float_max =
        static_cast<double>(std::numeric_limits<float>::max());
    for (std::uint32_t i = 0; i < cell_count; ++i) {
        const libliui_core_text_cell &cell = cells[i];
        if (cell.struct_size < sizeof(cell) ||
            (cell.utf8 == nullptr && cell.utf8_length != 0) ||
            cell.span == 0 || !valid_text_style(&cell.style)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const double left =
            static_cast<double>(x) +
            static_cast<double>(cell.column) * cell_width;
        const double top =
            static_cast<double>(y) +
            static_cast<double>(cell.row) * cell_height;
        const double right =
            left + static_cast<double>(cell.span) * cell_width;
        const double bottom = top + cell_height;
        if (!std::isfinite(left) || !std::isfinite(top) ||
            !std::isfinite(right) || !std::isfinite(bottom) ||
            std::abs(left) > float_max || std::abs(top) > float_max ||
            std::abs(right) > float_max || std::abs(bottom) > float_max) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    if (legacy_transform_needed(canvas)) {
        return legacy_transform_draw(canvas, [&]() {
            return libliui_core_canvas_draw_text_cells(
                canvas, x, y, cell_width, cell_height, cells, cell_count);
        });
    }
    if (cell_count == 0) {
        return LIBLIUI_RESULT_OK;
    }
    try {
        for (std::uint32_t i = 0; i < cell_count; ++i) {
            const libliui_core_text_cell &cell = cells[i];
            const libliui::ui::TextStyle style =
                make_text_style(&cell.style);
            const float left =
                x + static_cast<float>(cell.column) * cell_width;
            const float top =
                y + static_cast<float>(cell.row) * cell_height;
            const float width =
                static_cast<float>(cell.span) * cell_width;
            const float ascent = canvas->painter->ascent(style);
            const float descent = canvas->painter->descent(style);
            const float line_height =
                std::max(ascent + descent, style.line_height);
            const float adjusted_ascent =
                ascent + (line_height - ascent - descent) * 0.5f;
            const float baseline =
                top + (cell_height - line_height) * 0.5f +
                adjusted_ascent;
            const std::string_view text =
                cell.utf8_length != 0
                    ? std::string_view(cell.utf8, cell.utf8_length)
                    : std::string_view{};
            const libliui::ui::Rect cell_box{left, top, width, cell_height};
            const bool procedural =
                !text.empty() &&
                libliui::ui::cell_glyphs::draw(*canvas->painter, text,
                                               cell_box, style.color);
            const libliui::text::Shaped *shaped = nullptr;
            if (!procedural && !text.empty()) {
                shaped = &canvas->painter->shape(text, style);
                const float cluster_width = shaped->width * style.size;
                const float draw_x =
                    left + (width - cluster_width) * 0.5f;
                canvas->painter->glyphs_range(
                    *shaped, 0, shaped->glyphs.size(), draw_x, baseline,
                    style);
            }
            const bool underline =
                (cell.style.flags & LIBLIUI_TEXT_STYLE_UNDERLINE) != 0;
            const bool strikethrough =
                (cell.style.flags & LIBLIUI_TEXT_STYLE_STRIKETHROUGH) != 0;
            const bool overline =
                (cell.style.flags & LIBLIUI_TEXT_STYLE_OVERLINE) != 0;
            if (underline || strikethrough || overline) {
                std::uint16_t face = libliui::text::no_face;
                if (shaped != nullptr && !shaped->glyphs.empty()) {
                    face = shaped->glyphs.front().face;
                } else {
                    face = canvas->painter->resolved_face(style);
                }
                canvas->painter->text_decorations(
                    left, left + width, baseline, style, underline,
                    strikethrough, overline, face);
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_canvas_set_text_oversample(libliui_core_canvas *canvas,
                                        float factor) {
    if (!valid_canvas(canvas)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (!std::isfinite(factor) || factor < 1.0f || factor > 4.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    canvas->painter->set_text_oversample(factor);
    return LIBLIUI_RESULT_OK;
}
