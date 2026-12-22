#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "internal.hpp"
#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/gradient.hpp"
#include "libliui/core/layer.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/text.hpp"
#include "libliui/core/window.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Color;
using libliui::core::Layer;
using libliui::core::LayerBlend;
using libliui::core::Rect;
using libliui::core::Path;
using libliui::core::TextStyle;
using libliui::core::Texture;
using libliui::core::Window;

struct Results {
    bool frame = false;
    bool stroke = false;
    bool rotated_fill = false;
    bool rotated_stroke = false;
    bool radii_fill = false;
    bool gradient = false;
    bool hgradient = false;
    bool angled_gradient = false;
    bool shimmer = false;
    bool wave = false;
    bool hairline = false;
    bool arc = false;
    bool shadow = false;
    bool shadow_rotated = false;
    bool shadow_cutout = false;
    bool texture_created = false;
    bool texture_drawn = false;
    bool texture_shadow = false;
    bool text_shadow = false;
    bool text_oversample = false;
    bool text_outline = false;
    bool text_decorations = false;
    bool path_fill = false;
    bool path_stroke = false;
    bool styled_stroke = false;
    bool paint_fill = false;
    bool paint_stroke = false;
    bool radial_paint = false;
    bool multi_gradient_paint = false;
    bool conic_gradient_paint = false;
    bool image_paint = false;
    bool temporary_gradient_draw = false;
    bool legacy_paint_size = false;
    bool layer_create = false;
    bool layer_begin = false;
    bool layer_nesting = false;
    bool layer_fill = false;
    bool layer_end = false;
    bool layer_blend = false;
    bool layer_bounds = false;
    bool layer_mask = false;
    bool state_stack = false;
    bool clip = false;
    bool measure = false;
    bool metrics = false;
    bool capture_requested = false;
    bool capture_called = false;
    bool capture_nonblack = false;
    bool async_capture_requested = false;
    bool async_capture_called = false;
    bool async_capture_nonblack = false;
    std::uint32_t capture_width = 0;
    std::uint32_t capture_height = 0;
    std::size_t capture_bytes = 0;
    int bad_stroke = -1;
    int bad_arc = -1;
    int bad_clip = -1;
    int double_pop = -1;
    float measured = 0.0f;
    float ascent = 0.0f;
    float descent = 0.0f;
    float line_height = 0.0f;
};

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        }
    }

    auto application = Application::create(Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "canvas test requires a Wayland session\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    Results results;
    std::optional<libliui::core::Gradient> multi_gradient;
    std::optional<Texture> texture;
    std::optional<Layer> layer;
    std::optional<Layer> nested_layer;
    std::optional<Layer> bounded_layer;
    Window::Callbacks callbacks;
    callbacks.frame = [&](Canvas &canvas) {
        if (results.frame) {
            return;
        }
        results.frame = true;
        const Rect rect{20.0f, 20.0f, 140.0f, 80.0f};
        const Color color{0.8f, 0.3f, 0.2f, 1.0f};
        results.rotated_fill =
            canvas.fill_rect_rotated({20.0f, 300.0f, 120.0f, 48.0f}, color,
                                     8.0f, 0.4f)
                .has_value();
        results.rotated_stroke =
            canvas.stroke_rect_rotated({160.0f, 300.0f, 120.0f, 48.0f},
                                       color, 8.0f, 2.0f, -0.4f)
                .has_value();
        results.radii_fill =
            canvas.fill_rect_radii({300.0f, 20.0f, 80.0f, 48.0f}, color,
                                   {4.0f, 12.0f, 20.0f, 8.0f})
                .has_value();
        results.stroke = canvas.stroke_rect(rect, color, 8.0f, 2.0f).has_value();
        results.gradient =
            canvas.fill_rect_gradient({20.0f, 120.0f, 140.0f, 60.0f}, color,
                                      Color{0.1f, 0.2f, 0.4f, 1.0f}, 6.0f)
                .has_value();
        results.hgradient =
            canvas.fill_rect_gradient_horizontal(
                      {180.0f, 120.0f, 140.0f, 60.0f}, color,
                      Color{0.1f, 0.2f, 0.4f, 1.0f}, 6.0f)
                .has_value();
        results.angled_gradient =
            canvas.fill_rect_gradient_angled(
                      {20.0f, 360.0f, 140.0f, 56.0f}, color,
                      Color{0.1f, 0.2f, 0.4f, 1.0f}, 6.0f, 0.5f)
                .has_value();
        results.shimmer =
            canvas.draw_shimmer({200.0f, 200.0f, 140.0f, 48.0f}, color,
                                Color{1.0f, 1.0f, 1.0f, 0.5f}, 8.0f, 1.0f,
                                0.0f, 20.0f, 18.0f)
                .has_value();
        results.wave =
            canvas.draw_wave({20.0f, 420.0f, 240.0f, 32.0f}, 120.0f, 8.0f,
                             24.0f, 0.5f, color, Color{0.1f, 0.2f, 0.4f, 1.0f})
                .has_value();
        results.hairline = canvas.draw_hairline({20.0f, 200.0f, 140.0f, 1.0f}, color).has_value();
        results.arc = canvas.draw_arc({200.0f, 20.0f, 80.0f, 80.0f}, 4.0f, 0.0f, 3.0f, color)
                          .has_value();
        results.shadow = canvas.draw_shadow(rect, Color{0.0f, 0.0f, 0.0f, 0.35f}, 8.0f, 16.0f)
                             .has_value();
        results.shadow_rotated =
            canvas.draw_shadow_rotated({300.0f, 80.0f, 120.0f, 48.0f},
                                       Color{0.0f, 0.0f, 0.0f, 0.35f}, 8.0f,
                                       16.0f, 0.4f)
                .has_value();
        results.shadow_cutout =
            canvas.draw_shadow_cutout({300.0f, 150.0f, 120.0f, 48.0f},
                                      Color{0.0f, 0.0f, 0.0f, 0.35f}, 8.0f,
                                      16.0f)
                .has_value();
        const std::vector<std::uint8_t> pixels{
            255, 0, 0, 255, 0, 255, 0, 255,
            0, 0, 255, 255, 255, 255, 255, 255};
        auto created = canvas.create_texture(2, 2, pixels);
        results.texture_created = created.has_value();
        if (created) {
            results.texture_shadow =
                canvas
                    .draw_texture_shadow(
                        {300.0f, 230.0f, 64.0f, 64.0f}, *created,
                        libliui::core::Shadow{
                            .color = Color{0.0f, 0.0f, 0.0f, 0.5f},
                            .offset_x = 2.0f,
                            .offset_y = 3.0f,
                            .blur = 4.0f})
                    .has_value();
            results.texture_drawn =
                canvas.draw_texture({300.0f, 230.0f, 64.0f, 64.0f},
                                    *created, Color{1.0f, 1.0f, 1.0f, 1.0f},
                                    4.0f, 0.2f)
                    .has_value();
            texture.emplace(std::move(*created));
        }
        results.clip = canvas.push_clip({10.0f, 10.0f, 200.0f, 200.0f}).has_value();
        (void)canvas.fill_rect({0.0f, 0.0f, 300.0f, 300.0f}, color, 0.0f);
        results.clip = results.clip && canvas.pop_clip().has_value();

        const auto bad_stroke = canvas.stroke_rect(rect, color, 0.0f, 0.0f);
        results.bad_stroke =
            !bad_stroke && bad_stroke.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT;
        const auto bad_arc = canvas.draw_arc(rect, 0.0f, 0.0f, 1.0f, color);
        results.bad_arc = !bad_arc && bad_arc.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT;
        const auto bad_clip = canvas.push_clip({0.0f, 0.0f, 0.0f, 10.0f});
        results.bad_clip = !bad_clip && bad_clip.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT;
        const auto double_pop = canvas.pop_clip();
        results.double_pop =
            !double_pop && double_pop.error().code == LIBLIUI_RESULT_INVALID_STATE;

        results.text_oversample =
            canvas.set_text_oversample(2.0f).has_value();
        Path path;
        path.move_to(240.0f, 60.0f).value();
        path.line_to(340.0f, 60.0f).value();
        path.line_to(340.0f, 160.0f).value();
        path.line_to(290.0f, 190.0f).value();
        path.line_to(240.0f, 160.0f).value();
        path.close().value();
        results.path_fill =
            libliui::core::fill_path(canvas, path,
                                     Color{0.15f, 0.65f, 0.45f, 0.9f})
                .has_value();

        auto created_layer = Layer::create(canvas);
        results.layer_create = created_layer.has_value();
        if (created_layer) {
            results.layer_begin =
                created_layer->set_alpha(0.6f).has_value() &&
                libliui::core::begin_layer(canvas, *created_layer).has_value();
            auto created_nested = Layer::create(canvas);
            results.layer_nesting =
                created_nested.has_value() &&
                libliui::core::begin_layer(canvas, *created_nested).has_value();
            if (created_nested) {
                results.layer_nesting =
                    results.layer_nesting &&
                    libliui::core::end_layer(canvas).has_value();
                nested_layer.emplace(std::move(*created_nested));
            }
            Path layer_path;
            layer_path.move_to(180.0f, 180.0f).value();
            layer_path.line_to(280.0f, 180.0f).value();
            layer_path.line_to(280.0f, 260.0f).value();
            layer_path.line_to(180.0f, 260.0f).value();
            layer_path.close().value();
            results.layer_fill =
                libliui::core::fill_path(canvas, layer_path,
                                         Color{0.9f, 0.2f, 0.3f, 1.0f})
                    .has_value();
            results.layer_end =
                libliui::core::end_layer(canvas).has_value();
            results.layer_blend =
                created_layer->set_blend(LayerBlend::source_in).has_value() &&
                created_layer->set_blend(LayerBlend::source_out).has_value() &&
                created_layer->set_blend(LayerBlend::destination_in).has_value() &&
                created_layer->set_blend(LayerBlend::destination_atop).has_value() &&
                created_layer->set_blend(LayerBlend::copy).has_value() &&
                created_layer->set_blend(LayerBlend::normal).has_value();
            layer.emplace(std::move(*created_layer));
        }

        auto created_bounded_layer = Layer::create(canvas);
        if (created_bounded_layer) {
            const bool saved = canvas.save().has_value();
            const bool translated = canvas.translate(40.0f, 40.0f).has_value();
            const bool began =
                libliui::core::begin_layer(canvas, *created_bounded_layer,
                                           Rect{120.0f, 100.0f, 80.0f, 60.0f})
                    .has_value();
            Path bounded_path;
            bounded_path.move_to(130.0f, 110.0f).value();
            bounded_path.line_to(180.0f, 110.0f).value();
            bounded_path.line_to(180.0f, 145.0f).value();
            bounded_path.line_to(130.0f, 145.0f).value();
            bounded_path.close().value();
            const bool filled =
                libliui::core::fill_path(canvas, bounded_path,
                                         Color{0.2f, 0.7f, 0.9f, 0.8f})
                    .has_value();
            Path bounded_mask;
            bounded_mask.move_to(140.0f, 115.0f).value();
            bounded_mask.line_to(175.0f, 115.0f).value();
            bounded_mask.line_to(175.0f, 140.0f).value();
            bounded_mask.line_to(140.0f, 140.0f).value();
            bounded_mask.close().value();
            results.layer_mask =
                created_bounded_layer->set_mask(bounded_mask).has_value();
            const bool ended =
                libliui::core::end_layer(canvas).has_value();
            const bool restored = canvas.restore().has_value();
            results.layer_bounds =
                saved && translated && began && filled && ended && restored;
            bounded_layer.emplace(std::move(*created_bounded_layer));
        }

        results.state_stack = canvas.save().has_value();
        results.state_stack =
            results.state_stack &&
            canvas.translate(30.0f, 20.0f).has_value();
        results.state_stack =
            results.state_stack && canvas.scale(1.25f, 1.25f).has_value();
        results.state_stack =
            results.state_stack && canvas.rotate(0.35f).has_value();
        results.state_stack =
            results.state_stack && canvas.set_alpha(0.75f).has_value();
        if (const auto current_transform = canvas.transform();
            current_transform.has_value()) {
            results.state_stack =
                results.state_stack &&
                std::fabs(current_transform->tx - 30.0f) < 0.001f &&
                std::fabs(current_transform->ty - 20.0f) < 0.001f;
        } else {
            results.state_stack = false;
        }
        Path transformed_path;
        transformed_path.move_to(0.0f, 0.0f).value();
        transformed_path.line_to(60.0f, 0.0f).value();
        transformed_path.line_to(60.0f, 40.0f).value();
        transformed_path.close().value();
        results.state_stack =
            results.state_stack &&
            libliui::core::fill_path(canvas, transformed_path,
                                     Color{0.9f, 0.7f, 0.2f, 0.8f})
                .has_value();
        results.path_stroke =
            libliui::core::stroke_path(canvas, transformed_path,
                                       Color{0.2f, 0.4f, 0.9f, 1.0f}, 3.0f)
                .has_value();
        libliui::core::StrokeStyle style;
        style.width = 4.0f;
        style.cap = libliui::core::StrokeCap::square;
        style.join = libliui::core::StrokeJoin::miter;
        style.miter_limit = 4.0f;
        style.dashes = {6.0f, 4.0f};
        style.dash_offset = 1.0f;
        results.styled_stroke =
            libliui::core::stroke_path_style(
                canvas, transformed_path, Color{0.4f, 0.2f, 0.9f, 0.7f},
                style)
                .has_value();
        const auto gradient_paint = libliui::core::Paint::linear_gradient(
            Color{0.95f, 0.3f, 0.2f, 0.9f},
            Color{0.2f, 0.4f, 0.95f, 0.9f}, 0.0f, 0.0f, 60.0f, 40.0f);
        results.paint_fill =
            libliui::core::fill_path_paint(canvas, transformed_path,
                                           gradient_paint)
                .has_value();
        results.paint_stroke =
            libliui::core::stroke_path_paint(canvas, transformed_path,
                                             gradient_paint, style)
                .has_value();
        const auto radial_paint = libliui::core::Paint::radial_gradient(
            Color{1.0f, 0.9f, 0.2f, 0.95f},
            Color{0.1f, 0.2f, 0.7f, 0.95f}, 30.0f, 20.0f, 45.0f);
        results.radial_paint =
            libliui::core::fill_path_paint(canvas, transformed_path,
                                           radial_paint)
                .has_value();
        const std::array<libliui::core::GradientStop, 3> gradient_stops{{
            {0.0f, Color{0.95f, 0.3f, 0.2f, 0.9f}},
            {0.5f, Color{0.2f, 0.8f, 0.4f, 0.9f}},
            {1.0f, Color{0.2f, 0.4f, 0.95f, 0.9f}},
        }};
        if (auto created = libliui::core::Gradient::create(
                canvas, gradient_stops)) {
            multi_gradient.emplace(std::move(*created));
            const auto multi_paint = libliui::core::Paint::linear_gradient(
                *multi_gradient, 0.0f, 0.0f, 60.0f, 40.0f);
            results.multi_gradient_paint =
                libliui::core::fill_path_paint(canvas, transformed_path,
                                               multi_paint)
                    .has_value();
            const auto conic_paint = libliui::core::Paint::conic_gradient(
                *multi_gradient, 0.0f, 0.0f, 0.0f);
            results.conic_gradient_paint =
                libliui::core::fill_path_paint(canvas, transformed_path,
                                               conic_paint)
                    .has_value();
        }
        if (texture) {
            const auto image_paint = libliui::core::Paint::from_image(
                *texture, {0.0f, 0.0f, 60.0f, 40.0f},
                Color{1.0f, 1.0f, 1.0f, 0.9f});
            results.image_paint =
                libliui::core::fill_path_paint(canvas, transformed_path,
                                               image_paint)
                    .has_value();
        }
        libliui_core_paint legacy_paint{};
        legacy_paint.struct_size =
            static_cast<std::uint32_t>(offsetof(libliui_core_paint, radius));
        legacy_paint.kind = LIBLIUI_CORE_PAINT_SOLID;
        legacy_paint.color = libliui_color{0.3f, 0.6f, 0.9f, 0.8f};
        results.legacy_paint_size =
            libliui_core_canvas_fill_path_paint(
                canvas.native_handle(), transformed_path.native_handle(),
                &legacy_paint) == LIBLIUI_RESULT_OK;
        results.state_stack =
            results.state_stack && canvas.restore().has_value();
        if (const auto restored_transform = canvas.transform();
            restored_transform.has_value()) {
            results.state_stack =
                results.state_stack &&
                std::fabs(restored_transform->tx) < 0.001f &&
                std::fabs(restored_transform->ty) < 0.001f;
        } else {
            results.state_stack = false;
        }
        if (const auto restored_alpha = canvas.alpha();
            restored_alpha.has_value()) {
            results.state_stack =
                results.state_stack &&
                std::fabs(*restored_alpha - 1.0f) < 0.001f;
        } else {
            results.state_stack = false;
        }
        results.state_stack =
            results.state_stack && canvas.save().has_value();
        results.state_stack =
            results.state_stack &&
            canvas.push_clip({20.0f, 20.0f, 40.0f, 40.0f}).has_value();
        results.state_stack =
            results.state_stack && canvas.restore().has_value();
        results.state_stack =
            results.state_stack && !canvas.pop_clip().has_value();
        const auto measured =
            canvas.measure_text("libliui", TextStyle{.size = 16.0f, .color = color});
        results.measure = measured.has_value();
        results.measured = measured.value_or(-1.0f);
        const auto metrics =
            canvas.text_metrics(TextStyle{.size = 16.0f, .color = color});
        results.metrics = metrics.has_value();
        if (metrics) {
            results.ascent = metrics->ascent;
            results.descent = metrics->descent;
            results.line_height = metrics->line_height;
        }
        if (auto outline_text = libliui::core::Text::create(
                "H", TextStyle{.size = 48.0f, .color = color}, 200.0f)) {
            if (auto outline = outline_text->outline(canvas, 20.0f, 20.0f)) {
                if (auto outline_bounds = outline->bounds()) {
                    results.text_outline =
                        outline_bounds->width > 10.0f &&
                        outline_bounds->height > 10.0f;
                }
            }
        }
        TextStyle shadow_style{.size = 16.0f, .color = color};
        shadow_style.shadow = libliui::core::Shadow{
            .color = Color{0.0f, 0.0f, 0.0f, 0.5f},
            .offset_x = 1.0f,
            .offset_y = 2.0f,
            .blur = 3.0f};
        results.text_shadow =
            canvas.draw_text(20.0f, 270.0f, "shadow", shadow_style)
                .has_value();
        TextStyle decorated_style{.size = 16.0f, .color = color};
        decorated_style.strikethrough = true;
        decorated_style.overline = true;
        results.text_decorations =
            canvas.measure_text("decor", decorated_style).has_value() &&
            canvas.draw_text(180.0f, 270.0f, "decor", decorated_style)
                .has_value();
        // The resource is deliberately destroyed inside the frame callback,
        // before the renderer submits the recorded draw. The renderer must
        // defer GPU texture destruction to the frame boundary.
        if (auto temporary_gradient =
                libliui::core::Gradient::create(canvas, gradient_stops)) {
            if (auto temporary_path =
                    Path::create()) {
                (void)temporary_path->rect({300.0f, 240.0f, 60.0f, 30.0f});
                const auto temporary_paint =
                    libliui::core::Paint::linear_gradient(
                        *temporary_gradient, 0.0f, 0.0f, 60.0f, 0.0f);
                results.temporary_gradient_draw =
                    libliui::core::fill_path_paint(
                        canvas, *temporary_path, temporary_paint)
                        .has_value();
            }
        }
    };

    auto window = Window::create(
        *application, Window::Options{.width = 400, .height = 300, .title = "canvas test"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed: %s\n", window.error().message.data());
        return 1;
    }

    results.capture_requested =
        window->capture_next(
            [&](std::uint32_t width, std::uint32_t height,
                std::span<const std::uint8_t> pixels) {
                results.capture_called = true;
                results.capture_width = width;
                results.capture_height = height;
                results.capture_bytes = pixels.size();
                for (const std::uint8_t byte : pixels) {
                    if (byte != 0) {
                        results.capture_nonblack = true;
                        break;
                    }
                }
                results.async_capture_requested =
                    window->capture_next_async(
                        [&](std::uint32_t async_width,
                            std::uint32_t async_height,
                            std::span<const std::uint8_t> async_pixels) {
                            results.async_capture_called = true;
                            for (const std::uint8_t byte : async_pixels) {
                                if (byte != 0) {
                                    results.async_capture_nonblack = true;
                                    break;
                                }
                            }
                            (void)async_width;
                            (void)async_height;
                        })
                        .has_value();
            })
            .has_value();

    libliui_core_application *raw = application->native_handle();
    raw->loop->after(std::chrono::milliseconds(1000), [raw] {
        (void)libliui_core_application_stop(raw);
    });
    const auto run = application->run();
    bounded_layer.reset();
    layer.reset();
    texture.reset();
    multi_gradient.reset();
    if (!run) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }

    int failures = 0;
#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);              \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)
    CHECK(results.frame);
    CHECK(results.stroke);
    CHECK(results.rotated_fill);
    CHECK(results.rotated_stroke);
    CHECK(results.radii_fill);
    CHECK(results.gradient);
    CHECK(results.hgradient);
    CHECK(results.angled_gradient);
    CHECK(results.shimmer);
    CHECK(results.wave);
    CHECK(results.hairline);
    CHECK(results.arc);
    CHECK(results.shadow);
    CHECK(results.shadow_rotated);
    CHECK(results.shadow_cutout);
    CHECK(results.texture_created);
    CHECK(results.texture_drawn);
    CHECK(results.texture_shadow);
    CHECK(results.text_shadow);
    CHECK(results.text_oversample);
    CHECK(results.text_outline);
    CHECK(results.text_decorations);
    CHECK(results.path_fill);
    CHECK(results.path_stroke);
    CHECK(results.styled_stroke);
    CHECK(results.paint_fill);
    CHECK(results.paint_stroke);
    CHECK(results.radial_paint);
    CHECK(results.multi_gradient_paint);
    CHECK(results.conic_gradient_paint);
    CHECK(results.image_paint);
    CHECK(results.temporary_gradient_draw);
    CHECK(results.legacy_paint_size);
    CHECK(results.layer_create);
    CHECK(results.layer_begin);
    CHECK(results.layer_nesting);
    CHECK(results.layer_fill);
    CHECK(results.layer_end);
    CHECK(results.layer_blend);
    CHECK(results.layer_bounds);
    CHECK(results.layer_mask);
    CHECK(results.state_stack);
    CHECK(results.clip);
    CHECK(results.measure);
    CHECK(results.metrics);
    CHECK(results.capture_requested);
    CHECK(results.capture_called);
    CHECK(results.capture_width > 0);
    CHECK(results.capture_height > 0);
    CHECK(results.capture_bytes ==
          static_cast<std::size_t>(results.capture_width) *
              results.capture_height * 4u);
    CHECK(results.capture_nonblack);
    CHECK(results.async_capture_requested);
    CHECK(results.async_capture_called);
    CHECK(results.async_capture_nonblack);
    CHECK(results.bad_stroke);
    CHECK(results.bad_arc);
    CHECK(results.bad_clip);
    CHECK(results.double_pop);
    CHECK(std::isfinite(results.measured) && results.measured > 0.0f);
    CHECK(results.ascent > 0.0f && results.descent >= 0.0f);
    CHECK(std::fabs(results.line_height - (results.ascent + results.descent)) <
          0.001f);
#undef CHECK
    return failures == 0 ? 0 : 1;
}
