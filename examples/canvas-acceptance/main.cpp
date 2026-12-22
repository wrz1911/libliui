// Public-contract acceptance scene. This file intentionally includes only
// public libliui headers: it is the "an agent can build a complex Canvas/UI
// program from the contract" fixture, not an internal test.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "libliui/agency/agency.h"
#include "libliui/agency_host/host.h"
#include "libliui/canvas_agency/projection.h"
#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/image.hpp"
#include "libliui/core/layer.hpp"
#include "libliui/core/material.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/text.hpp"
#include "libliui/core/window.hpp"

#include "../common/agency_frame_snapshot.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/progress.hpp"
#include "libliui/ui/link.hpp"
#include "libliui/ui/chip.hpp"
#include "libliui/ui/badge.hpp"
#include "libliui/ui/avatar.hpp"
#include "libliui/ui/card.hpp"
#include "libliui/ui/checkbox.hpp"
#include "libliui/ui/label.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/ui/toggle.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Color;
using libliui::core::Image;
using libliui::core::ImageFilter;
using libliui::core::Layer;
using libliui::core::LayerBlend;
using libliui::core::Material;
using libliui::core::Paint;
using libliui::core::PaintBlend;
using libliui::core::PaintFilter;
using libliui::core::Path;
using libliui::core::Rect;
using libliui::core::StrokeStyle;
using libliui::core::Text;
using libliui::core::TextStyle;
using libliui::core::Window;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;
using libliui::ui::ThemeKind;

alignas(4) static const unsigned char acceptance_swap_spv[] = {
#embed "acceptance_swap.frag.spv"
};
alignas(4) static const unsigned char acceptance_material_paint_spv[] = {
#embed "acceptance_material_paint.frag.spv"
};
alignas(4) static const unsigned char acceptance_material_sample_spv[] = {
#embed "acceptance_material_sample.frag.spv"
};
alignas(4) static const unsigned char acceptance_material_mirror_spv[] = {
#embed "acceptance_material_mirror.vert.spv"
};

struct Capture {
    bool requested = false;
    std::atomic<bool> called{false};
    bool valid = false;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
};

void fail(const char *message) {
    std::fprintf(stderr, "acceptance: %s\n", message);
}

bool make_path(Path &path, float x, float y, float width, float height) {
    return path.move_to(x, y).has_value() &&
           path.line_to(x + width, y).has_value() &&
           path.line_to(x + width, y + height).has_value() &&
           path.line_to(x, y + height).has_value() &&
           path.close().has_value();
}

bool write_ppm(const std::string &filename, const Capture &capture) {
    std::ofstream stream(filename, std::ios::binary);
    if (!stream) {
        return false;
    }
    stream << "P6\n" << capture.width << " " << capture.height << "\n255\n";
    for (std::size_t i = 0; i + 3 < capture.pixels.size(); i += 4) {
        const char rgb[3] = {
            static_cast<char>(capture.pixels[i + 2]),
            static_cast<char>(capture.pixels[i + 1]),
            static_cast<char>(capture.pixels[i]),
        };
        stream.write(rgb, sizeof(rgb));
    }
    return static_cast<bool>(stream);
}

void set_acceptance_blur_node(libliui_agency_world *world, double value) {
    static const char *const actions[] = {"set_value"};
    libliui_agency_node_desc node{};
    node.struct_size = static_cast<std::uint32_t>(sizeof(node));
    node.id = "acceptance.paint_blur";
    node.role = "slider";
    node.name = "Paint blur";
    node.description = "Gaussian blur radius for the blue Paint sample";
    node.value = "";
    node.bounds[0] = 0.0;
    node.bounds[1] = 0.0;
    node.bounds[2] = 1.0;
    node.bounds[3] = 1.0;
    node.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                 LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
    node.actions = actions;
    node.action_count = 1;
    node.numeric_value = value;
    node.numeric_min = 0.0;
    node.numeric_max = 16.0;
    node.numeric_increment = 1.0;
    (void)libliui_agency_world_set_node(world, &node);
}

struct AcceptanceAgency {
    libliui_agency_host *host = nullptr;
    libliui_canvas_agency *canvas_bridge = nullptr;
    libliui_canvas_agency_object blur_object{};
    Window *window = nullptr;
    Capture *capture = nullptr;
    float *blur_radius = nullptr;
    libliui_example::AgencyFrameSnapshot frame_snapshot;

    ~AcceptanceAgency() {
        frame_snapshot.detach();
        if (canvas_bridge != nullptr) {
            libliui_canvas_agency_destroy(canvas_bridge);
        }
        if (host != nullptr) {
            libliui_agency_host_destroy(host);
        }
    }

    libliui_result update_blur(double value, bool capture) {
        libliui_agency_world *world = libliui_agency_host_world(host);
        if (window == nullptr || blur_radius == nullptr ||
            canvas_bridge == nullptr || world == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        *blur_radius = static_cast<float>(std::clamp(value, 0.0, 16.0));
        set_acceptance_blur_node(world, *blur_radius);
        blur_object.numeric_value = *blur_radius;
        if (libliui_canvas_agency_set_objects(canvas_bridge, &blur_object,
                                              1) != LIBLIUI_RESULT_OK) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (capture) {
            if (!request_capture()) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            (void)window->request_frame();
        }
        return LIBLIUI_RESULT_OK;
    }

    libliui_result apply_blur(double value) {
        return update_blur(value, true);
    }

    bool request_capture() {
        if (window == nullptr || capture == nullptr) {
            return false;
        }
        if (capture->requested) {
            return true;
        }
        auto requested = window->capture_next(
            [this](std::uint32_t width, std::uint32_t height,
                   std::span<const std::uint8_t> pixels) {
                capture->width = width;
                capture->height = height;
                capture->pixels.assign(pixels.begin(), pixels.end());
                capture->valid =
                    width != 0 && height != 0 &&
                    pixels.size() ==
                        static_cast<std::size_t>(width) * height * 4u;
                capture->called.store(true, std::memory_order_release);
            });
        capture->requested = requested.has_value();
        return capture->requested;
    }
};

libliui_result LIBLIUI_CALL acceptance_canvas_object_action(
    void *userdata, const char *node, const char *action,
    const char *args_json) {
    auto *runtime = static_cast<AcceptanceAgency *>(userdata);
    if (runtime == nullptr || node == nullptr || action == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (std::strcmp(node, "acceptance:object:blur") != 0 ||
        std::strcmp(action, "set_value") != 0) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const char *value_key =
        args_json != nullptr ? std::strstr(args_json, "\"value\"") : nullptr;
    const char *colon = value_key != nullptr ? std::strchr(value_key, ':')
                                             : nullptr;
    if (colon == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    char *end = nullptr;
    const double value = std::strtod(colon + 1, &end);
    if (end == colon + 1) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return runtime->apply_blur(value);
}

libliui_result LIBLIUI_CALL acceptance_agency_action(
    void *userdata, const char *node, const char *action,
    const char *args_json) {
    auto *runtime = static_cast<AcceptanceAgency *>(userdata);
    if (runtime == nullptr ||
        libliui_agency_host_world(runtime->host) == nullptr ||
        runtime->window == nullptr || runtime->blur_radius == nullptr ||
        node == nullptr || action == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (runtime->canvas_bridge != nullptr) {
        const libliui_result object_result =
            libliui_canvas_agency_dispatch_action_args(
                runtime->canvas_bridge, node, action, args_json,
                acceptance_canvas_object_action, runtime);
        if (object_result != LIBLIUI_RESULT_UNSUPPORTED) {
            return object_result;
        }
    }
    if (std::strcmp(node, "acceptance.paint_blur") != 0 ||
        std::strcmp(action, "set_value") != 0) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const char *value_key =
        args_json != nullptr ? std::strstr(args_json, "\"value\"") : nullptr;
    const char *colon = value_key != nullptr ? std::strchr(value_key, ':')
                                             : nullptr;
    if (colon == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    char *end = nullptr;
    const double value = std::strtod(colon + 1, &end);
    if (end == colon + 1) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return runtime->apply_blur(value);
}

libliui_result LIBLIUI_CALL acceptance_agency_input(
    void *userdata, const char *event_json) {
    auto *runtime = static_cast<AcceptanceAgency *>(userdata);
    if (runtime == nullptr || event_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (std::strstr(event_json, "\"type\"") == nullptr ||
        std::strstr(event_json, "\"pointer\"") == nullptr ||
        std::strstr(event_json, "\"phase\"") == nullptr ||
        std::strstr(event_json, "\"press\"") == nullptr) {
        return LIBLIUI_RESULT_OK;
    }
    const char *x_key = std::strstr(event_json, "\"x\"");
    const char *y_key = std::strstr(event_json, "\"y\"");
    if (x_key == nullptr || y_key == nullptr) {
        return LIBLIUI_RESULT_OK;
    }
    const char *x_colon = std::strchr(x_key, ':');
    const char *y_colon = std::strchr(y_key, ':');
    if (x_colon == nullptr || y_colon == nullptr) {
        return LIBLIUI_RESULT_OK;
    }
    const double x = std::strtod(x_colon + 1, nullptr);
    const double y = std::strtod(y_colon + 1, nullptr);
    if (x < 720.0 || x > 820.0 || y < 70.0 || y > 100.0) {
        return LIBLIUI_RESULT_OK;
    }
    const double value = std::clamp((x - 720.0) / 100.0 * 16.0, 0.0, 16.0);
    return runtime->update_blur(value, false);
}

struct AcceptancePump {
    std::jthread thread;

    static void LIBLIUI_CALL poll_task(void *userdata) {
        auto *runtime = static_cast<AcceptanceAgency *>(userdata);
        if (runtime == nullptr) {
            return;
        }
        if (runtime->host != nullptr) {
            (void)libliui_agency_host_tick(runtime->host);
        }
    }

    void start(Application &application, AcceptanceAgency *runtime) {
        thread = std::jthread([&application, runtime](std::stop_token token) {
            while (!token.stop_requested()) {
                (void)application.post(&AcceptancePump::poll_task, runtime);
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(16));
            }
        });
    }
};

int run_acceptance(bool require_wayland, const std::string &output,
                   const std::string &agency_socket, bool atspi_requested,
                   unsigned quit_after_ms) {
    auto application = Application::create(Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "acceptance: no Wayland session\n");
            return 1;
        }
        std::printf("SKIP: Canvas acceptance needs a Wayland session\n");
        return 0;
    }
    auto theme = Theme::create(ThemeKind::dark);
    if (!theme) {
        fail("theme creation failed");
        return 1;
    }

    bool draw_ok = true;
    float blur_radius = 6.0f;
    libliui_canvas_agency *frame_canvas_bridge = nullptr;
    std::optional<Image> image;
    std::optional<Image> material_tint;
    std::optional<Material> material;
    std::optional<Material> paint_material;
    std::optional<Material> mirror_material;
    std::optional<Layer> layer;
    std::optional<Layer> blend_layer;
    std::optional<Layer> mirror_layer;
    const std::array<std::uint8_t, 64> image_pixels{
        255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
        255, 255, 255, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 255, 0, 255,
        255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 255, 255, 255, 0, 0, 255,
        0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255, 255, 0, 0, 255};

    std::function<void()> maybe_capture_frame;

    Window::Callbacks callbacks;
    callbacks.frame = [&](Canvas &canvas) {
        if (!draw_ok) {
            return;
        }
        const auto size = canvas.size();
        if (!size) {
            draw_ok = false;
            return;
        }
        libliui::ui::Canvas ui(canvas, *theme);

        auto require = [&](bool value, const char *message) {
            if (!value) {
                fail(message);
                draw_ok = false;
            }
        };

        require(ui.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                        ThemeColor::bg)
                    .has_value(),
                "background fill failed");
        require(libliui::ui::draw_label(
                    ui, {24.0f, 20.0f, 360.0f, 36.0f}, "Contract-only canvas",
                    libliui::ui::TextRole::title, ThemeColor::text)
                    .has_value(),
                "quick label failed");
        require(libliui::ui::draw_button(ui, {24.0f, 66.0f, 140.0f, 40.0f},
                                         "Save")
                    .has_value(),
                "quick primary button failed");
        require(libliui::ui::draw_button(ui, {176.0f, 66.0f, 140.0f, 40.0f},
                                         "Delete",
                                         libliui::ui::ButtonKind::danger)
                    .has_value(),
                "quick danger button failed");
        require(libliui::ui::draw_checkbox(
                    ui, {24.0f, 116.0f, 180.0f, 28.0f}, "Checked", true)
                    .has_value(),
                "quick checkbox failed");
        require(libliui::ui::draw_toggle(
                    ui, {230.0f, 116.0f, 49.0f, 28.0f}, true)
                    .has_value(),
                "quick toggle failed");
        require(libliui::ui::draw_card(
                    ui, {24.0f, 160.0f, 300.0f, 130.0f}, "Contract card",
                    "A public-API acceptance scene", "Footer")
                    .has_value(),
                "quick card failed");

        require(libliui::ui::draw_badge(
                    ui, {24.0f, 448.0f, 80.0f, 20.0f}, "Quick badge",
                    libliui::ui::BadgeTone::accent)
                    .has_value(),
                "quick badge failed");
        require(libliui::ui::draw_avatar(
                    ui, {116.0f, 442.0f, 32.0f, 32.0f}, "QA",
                    libliui::ui::AvatarTone::neutral)
                    .has_value(),
                "quick avatar failed");
        require(libliui::ui::draw_chip(
                    ui, {160.0f, 442.0f, 110.0f, 32.0f}, "Filter", true,
                    libliui::ui::ChipState::focused)
                    .has_value(),
                "quick chip failed");
        require(libliui::ui::draw_link(
                    ui, {292.0f, 446.0f, 90.0f, 24.0f}, "Quick link")
                    .has_value(),
                "quick link failed");
        require(libliui::ui::draw_progress(
                    ui, {400.0f, 452.0f, 160.0f, 6.0f}, 0.5f)
                    .has_value(),
                "quick progress failed");

        Path gradient;
        require(gradient.move_to(380.0f, 80.0f).has_value() &&
                    gradient.cubic_to(460.0f, 50.0f, 560.0f, 50.0f,
                                      650.0f, 100.0f)
                        .has_value() &&
                    gradient.quad_to(700.0f, 155.0f, 650.0f, 210.0f)
                        .has_value() &&
                    gradient.cubic_to(570.0f, 255.0f, 460.0f, 255.0f,
                                      400.0f, 210.0f)
                        .has_value() &&
                    gradient.quad_to(350.0f, 150.0f, 380.0f, 80.0f)
                        .has_value() &&
                    gradient.close().has_value(),
                "gradient path construction failed");
        const Paint gradient_paint = Paint::linear_gradient(
            Color{1.0f, 0.1f, 0.06f, 1.0f},
            Color{0.05f, 0.35f, 1.0f, 1.0f}, 380.0f, 80.0f, 690.0f, 230.0f);
        require(libliui::core::fill_path_paint(canvas, gradient,
                                               gradient_paint)
                    .has_value(),
                "gradient path fill failed");
        require(libliui::core::stroke_path_style(
                    canvas, gradient, Color{0.95f, 0.85f, 0.35f, 1.0f},
                    StrokeStyle{.width = 3.0f})
                    .has_value(),
                "path stroke failed");

        if (!image) {
            auto created = Image::create(canvas, 4, 4, image_pixels, 0,
                                         ImageFilter::linear);
            require(created.has_value(), "image object creation failed");
            if (created) {
                image.emplace(std::move(*created));
            }
        }
        if (image) {
            Path image_path;
            require(make_path(image_path, 400.0f, 300.0f, 180.0f, 110.0f),
                    "image path construction failed");
            const Paint image_paint = Paint::from_image(
                *image, Rect{400.0f, 300.0f, 180.0f, 110.0f});
            require(libliui::core::fill_path_paint(canvas, image_path,
                                                   image_paint)
                        .has_value(),
                    "image paint failed");
        }

        if (!material) {
            auto created = Material::create(
                canvas, std::span<const std::uint8_t>(
                            acceptance_swap_spv, sizeof acceptance_swap_spv));
            require(created.has_value(), "material creation failed");
            if (created) {
                material.emplace(std::move(*created));
            }
        }
        if (!layer) {
            auto created = Layer::create(canvas);
            require(created.has_value(), "layer creation failed");
            if (created) {
                layer.emplace(std::move(*created));
            }
        }
        if (material && layer) {
            require(libliui::core::set_layer_material(*layer, *material)
                        .has_value(),
                    "layer material binding failed");
            require(libliui::core::begin_layer(
                        canvas, *layer, Rect{24.0f, 320.0f, 300.0f, 110.0f})
                        .has_value(),
                    "layer begin failed");
            Path panel;
            require(make_path(panel, 24.0f, 320.0f, 300.0f, 110.0f),
                    "material panel path failed");
            require(libliui::core::fill_path(
                        canvas, panel, Color{0.25f, 0.5f, 0.75f, 1.0f})
                        .has_value(),
                    "material panel fill failed");
            require(libliui::core::end_layer(canvas).has_value(),
                    "layer end failed");
        }

        const std::array<std::uint8_t, 16> material_tint_pixels{
            0, 255, 0, 255, 0, 255, 0, 255,
            0, 255, 0, 255, 0, 255, 0, 255};
        if (!material_tint) {
            auto created = Image::create(canvas, 2, 2,
                                         material_tint_pixels, 0,
                                         ImageFilter::nearest);
            require(created.has_value(),
                    "material tint image creation failed");
            if (created) {
                material_tint.emplace(std::move(*created));
            }
        }
        if (!paint_material) {
            auto created = Material::create(
                canvas,
                std::span<const std::uint8_t>(
                    acceptance_material_paint_spv,
                    sizeof acceptance_material_paint_spv));
            require(created.has_value(),
                    "material paint shader creation failed");
            if (created) {
                paint_material.emplace(std::move(*created));
            }
        }
        if (paint_material && material_tint) {
            require(paint_material->set_texture(0, *material_tint).has_value(),
                    "material paint tint binding failed");
            Path material_paint_path;
            require(make_path(material_paint_path, 720.0f, 260.0f, 140.0f,
                              50.0f),
                    "material paint path failed");
            const Paint material_paint =
                libliui::core::paint_from_material(*paint_material);
            require(libliui::core::fill_path_paint(
                        canvas, material_paint_path, material_paint)
                        .has_value(),
                    "material paint fill failed");
        }

        if (!mirror_material) {
            auto created = Material::create_with_vertex(
                canvas,
                std::span<const std::uint8_t>(
                    acceptance_material_mirror_spv,
                    sizeof acceptance_material_mirror_spv),
                std::span<const std::uint8_t>(
                    acceptance_material_sample_spv,
                    sizeof acceptance_material_sample_spv));
            require(created.has_value(),
                    "custom vertex material creation failed");
            if (created) {
                mirror_material.emplace(std::move(*created));
            }
        }
        if (!mirror_layer) {
            auto created = Layer::create(canvas);
            require(created.has_value(),
                    "custom vertex material layer creation failed");
            if (created) {
                mirror_layer.emplace(std::move(*created));
            }
        }
        if (mirror_material && mirror_layer) {
            const std::array<float, 4> mirror_uniform{1.0f, 0.0f, 0.0f, 0.0f};
            require(mirror_material
                        ->set_uniform_buffer(
                            std::span<const float>(mirror_uniform))
                        .has_value(),
                    "custom vertex material UBO update failed");
            require(libliui::core::set_layer_material(
                        *mirror_layer, *mirror_material)
                        .has_value(),
                    "custom vertex material binding failed");
            require(libliui::core::begin_layer(
                        canvas, *mirror_layer,
                        Rect{720.0f, 330.0f, 140.0f, 70.0f})
                        .has_value(),
                    "custom vertex material layer begin failed");
            Path mirror_left;
            Path mirror_right;
            require(make_path(mirror_left, 720.0f, 330.0f, 70.0f, 70.0f) &&
                        make_path(mirror_right, 790.0f, 330.0f, 70.0f, 70.0f),
                    "custom vertex material source paths failed");
            require(libliui::core::fill_path(
                        canvas, mirror_left, Color{1.0f, 0.0f, 0.0f, 1.0f})
                        .has_value(),
                    "custom vertex material left source failed");
            require(libliui::core::fill_path(
                        canvas, mirror_right, Color{0.0f, 0.0f, 1.0f, 1.0f})
                        .has_value(),
                    "custom vertex material right source failed");
            require(libliui::core::end_layer(canvas).has_value(),
                    "custom vertex material layer end failed");
        }

        if (!canvas.save().has_value()) {
            require(false, "canvas save failed");
        } else {
            require(canvas.translate(610.0f, 350.0f).has_value() &&
                        canvas.rotate(0.35f).has_value(),
                    "canvas transform failed");
            Path star;
            require(star.move_to(-42.0f, -30.0f).has_value() &&
                        star.line_to(42.0f, -30.0f).has_value() &&
                        star.line_to(42.0f, 30.0f).has_value() &&
                        star.line_to(-42.0f, 30.0f).has_value() &&
                        star.close().has_value(),
                    "transform path construction failed");
            require(libliui::core::fill_path(
                        canvas, star, Color{0.9f, 0.2f, 0.55f, 1.0f})
                        .has_value(),
                    "transformed path fill failed");
            require(canvas.restore().has_value(), "canvas restore failed");
        }

        TextStyle text_style;
        text_style.size = 20.0f;
        text_style.color = Color{0.92f, 0.92f, 0.96f, 1.0f};
        auto text = Text::create(
            "Text object: public contract scene", text_style, 620.0f);
        require(text.has_value(), "text object creation failed");
        if (text) {
            require(text->draw(canvas, 400.0f, 480.0f).has_value(),
                    "text object draw failed");
        }

        // New-contract feature strip: Paint blend, Paint blur, Layer blend and
        // path clipping, kept clear of the older scene so pixels are stable.
        Path paint_base;
        Path paint_blue;
        require(make_path(paint_base, 720.0f, 20.0f, 140.0f, 40.0f) &&
                    make_path(paint_blue, 740.0f, 30.0f, 100.0f, 20.0f),
                "paint blend paths failed");
        require(libliui::core::fill_path(
                    canvas, paint_base, Color{1.0f, 0.0f, 0.0f, 1.0f})
                    .has_value(),
                "paint blend base failed");
        Paint additive_paint = Paint::solid(Color{0.0f, 0.0f, 1.0f, 1.0f});
        additive_paint.set_blend(PaintBlend::add);
        require(libliui::core::fill_path_paint(canvas, paint_blue,
                                               additive_paint)
                    .has_value(),
                "additive paint fill failed");

        Path blur_path;
        require(make_path(blur_path, 720.0f, 70.0f, 100.0f, 30.0f),
                "paint blur path failed");
        Paint blur_paint = Paint::solid(Color{0.0f, 0.0f, 1.0f, 1.0f});
        blur_paint.set_filter(PaintFilter::blur);
        blur_paint.filter_radius = blur_radius;
        require(libliui::core::fill_path_paint(canvas, blur_path, blur_paint)
                    .has_value(),
                "paint blur fill failed");

        Path blend_base;
        Path blend_content;
        require(make_path(blend_base, 720.0f, 120.0f, 140.0f, 50.0f) &&
                    make_path(blend_content, 720.0f, 120.0f, 140.0f, 50.0f),
                "layer blend paths failed");
        require(libliui::core::fill_path(
                    canvas, blend_base, Color{0.0f, 0.0f, 1.0f, 1.0f})
                    .has_value(),
                "layer blend base failed");
        if (!blend_layer) {
            auto created = Layer::create(canvas);
            require(created.has_value(), "blend layer creation failed");
            if (created) {
                blend_layer.emplace(std::move(*created));
            }
        }
        if (blend_layer) {
            require(blend_layer->set_blend(LayerBlend::add).has_value(),
                    "blend layer mode failed");
            const auto typed_layer_state = blend_layer->state();
            require(typed_layer_state.has_value() &&
                        typed_layer_state->blend == LayerBlend::add,
                    "typed layer state read failed");
            require(libliui::core::begin_layer(
                        canvas, *blend_layer,
                        Rect{720.0f, 120.0f, 140.0f, 50.0f})
                        .has_value(),
                    "blend layer begin failed");
            require(libliui::core::fill_path(
                        canvas, blend_content, Color{0.0f, 1.0f, 0.0f, 1.0f})
                        .has_value(),
                    "blend layer content failed");
            require(libliui::core::end_layer(canvas).has_value(),
                    "blend layer end failed");
        }

        Path clip_region;
        Path clip_triangle;
        require(make_path(clip_region, 720.0f, 180.0f, 140.0f, 60.0f),
                "clip region failed");
        require(clip_triangle.move_to(720.0f, 240.0f).has_value() &&
                    clip_triangle.line_to(790.0f, 180.0f).has_value() &&
                    clip_triangle.line_to(860.0f, 240.0f).has_value() &&
                    clip_triangle.close().has_value(),
                "clip triangle failed");
        require(libliui::core::fill_path(
                    canvas, clip_region, Color{1.0f, 0.0f, 0.0f, 1.0f})
                    .has_value(),
                "clip base failed");
        require(libliui::core::push_clip_path(canvas, clip_triangle)
                    .has_value(),
                "path clip push failed");
        require(libliui::core::fill_path(
                    canvas, clip_region, Color{0.0f, 1.0f, 0.0f, 1.0f})
                    .has_value(),
                "path clip fill failed");
        require(libliui::core::pop_clip_path(canvas).has_value(),
                "path clip pop failed");
        if (frame_canvas_bridge != nullptr) {
            (void)libliui_canvas_agency_sync(frame_canvas_bridge, canvas.native_handle());
        }
        if (maybe_capture_frame) {
            maybe_capture_frame();
        }
    };

    auto window = Window::create(
        *application,
        Window::Options{.width = 900, .height = 520,
                        .title = "libliui canvas acceptance"},
        std::move(callbacks));
    if (!window) {
        fail("window creation failed");
        return 1;
    }

    Capture capture;
    std::optional<AcceptancePump> agency_pump;
    std::unique_ptr<AcceptanceAgency> agency;
    if (!agency_socket.empty() || atspi_requested) {
        auto runtime = std::make_unique<AcceptanceAgency>();
        runtime->window = &*window;
        runtime->capture = &capture;
        runtime->blur_radius = &blur_radius;

        libliui_agency_grant grant{};
        grant.struct_size = static_cast<std::uint32_t>(sizeof(grant));
        grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
        grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                             LIBLIUI_AGENCY_CAPABILITY_ACT |
                             LIBLIUI_AGENCY_CAPABILITY_INPUT |
                             LIBLIUI_AGENCY_CAPABILITY_RENDER;
        libliui_agency_server_desc server_desc{};
        if (!agency_socket.empty()) {
            server_desc.struct_size =
                static_cast<std::uint32_t>(sizeof(server_desc));
            server_desc.socket_path = agency_socket.c_str();
            server_desc.grant = &grant;
            server_desc.max_clients = 4;
        }
        libliui_agency_host_desc host_desc{};
        host_desc.struct_size =
            static_cast<std::uint32_t>(sizeof(host_desc));
        host_desc.app_name = "libliui canvas acceptance";
        host_desc.app_version = "0.1";
        host_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
        host_desc.server = agency_socket.empty() ? nullptr : &server_desc;
        host_desc.atspi_application_name =
            atspi_requested ? "libliui canvas acceptance" : nullptr;
        if (libliui_agency_host_create(&host_desc, &runtime->host) !=
                LIBLIUI_RESULT_OK ||
            runtime->host == nullptr) {
            fail("acceptance Agency world creation failed");
            return 1;
        }
        libliui_agency_world *world =
            libliui_agency_host_world(runtime->host);
        if (world == nullptr) {
            fail("acceptance Agency world creation failed");
            return 1;
        }
        if (!agency_socket.empty()) {
            (void)runtime->frame_snapshot.attach(world);
            runtime->frame_snapshot.set_refresh([&] {
                if (window) {
                    (void)window->request_frame();
                }
            });
        }
        set_acceptance_blur_node(world, blur_radius);
        libliui_canvas_agency_desc canvas_bridge_desc{};
        canvas_bridge_desc.struct_size =
            static_cast<std::uint32_t>(sizeof(canvas_bridge_desc));
        canvas_bridge_desc.id_prefix = "acceptance";
        if (libliui_canvas_agency_create(
                world, &canvas_bridge_desc, &runtime->canvas_bridge) ==
                LIBLIUI_RESULT_OK &&
            runtime->canvas_bridge != nullptr) {
            static const char *const blur_actions[] = {"set_value"};
            runtime->blur_object.struct_size =
                static_cast<std::uint32_t>(sizeof(runtime->blur_object));
            runtime->blur_object.id = "blur";
            runtime->blur_object.role = "slider";
            runtime->blur_object.name = "Blur sample";
            runtime->blur_object.bounds =
                libliui_rect{720.0f, 70.0f, 100.0f, 30.0f};
            runtime->blur_object.flags =
                LIBLIUI_AGENCY_NODE_HAS_NUMERIC |
                LIBLIUI_AGENCY_NODE_FOCUSABLE;
            runtime->blur_object.actions = blur_actions;
            runtime->blur_object.action_count = 1;
            runtime->blur_object.numeric_value = blur_radius;
            runtime->blur_object.numeric_min = 0.0;
            runtime->blur_object.numeric_max = 16.0;
            runtime->blur_object.numeric_increment = 1.0;
            (void)libliui_canvas_agency_set_objects(
                runtime->canvas_bridge, &runtime->blur_object, 1);
            frame_canvas_bridge = runtime->canvas_bridge;
        }
        (void)libliui_agency_world_set_action_handler(
            world, acceptance_agency_action, runtime.get());
        (void)libliui_agency_world_set_input_handler(
            world, acceptance_agency_input, runtime.get());
        if (atspi_requested &&
            !libliui_agency_host_atspi_available(runtime->host)) {
            std::fprintf(stderr,
                         "atspi unavailable: libliui canvas acceptance\n");
        }
        agency = std::move(runtime);
        agency_pump.emplace();
        agency_pump->start(*application, agency.get());
        maybe_capture_frame = [&] {
            if (agency && agency->frame_snapshot.attached() &&
                agency->frame_snapshot.take_want()) {
                auto requested = window->capture_next(
                    [snapshot = &agency->frame_snapshot](
                        std::uint32_t width, std::uint32_t height,
                        std::span<const std::uint8_t> pixels) {
                        snapshot->set_frame(pixels.data(), width, height);
                    });
                if (!requested) {
                    agency->frame_snapshot.mark();
                }
            }
        };
    } else {
        AcceptanceAgency direct;
        direct.window = &*window;
        direct.capture = &capture;
        if (!direct.request_capture()) {
            fail("frame capture request failed");
            return 1;
        }
    }

    std::jthread watchdog([&](std::stop_token stop) {
        const auto wait =
            quit_after_ms != 0
                ? std::chrono::milliseconds(quit_after_ms)
                : std::chrono::seconds(agency_socket.empty() ? 5 : 10);
        const auto deadline = std::chrono::steady_clock::now() + wait;
        while (!stop.stop_requested() &&
               !capture.called.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!stop.stop_requested()) {
            // Stop on success as well as timeout; the window stays open
            // until the event loop is asked to quit.
            (void)application->stop();
        }
    });

    const auto run = application->run();
    watchdog.request_stop();
    watchdog.join();
    frame_canvas_bridge = nullptr;
    agency_pump.reset();
    agency.reset();
    capture.called.store(true, std::memory_order_release);

    if (!run) {
        fail("application run failed");
        return 1;
    }
    if (!draw_ok) {
        return 1;
    }
    if (!atspi_requested &&
        (!capture.called.load(std::memory_order_acquire) || !capture.valid)) {
        fail("frame capture did not complete");
        return 1;
    }
    if (atspi_requested) {
        if (capture.called.load(std::memory_order_acquire) && capture.valid) {
            std::printf("Canvas AT-SPI action applied and captured\n");
        } else {
            std::printf("Canvas AT-SPI projection probe completed\n");
        }
        return 0;
    }

    std::size_t nonblack = 0;
    std::size_t warm = 0;
    std::size_t cool = 0;
    for (std::size_t i = 0; i + 3 < capture.pixels.size(); i += 4) {
        const int blue = capture.pixels[i];
        const int green = capture.pixels[i + 1];
        const int red = capture.pixels[i + 2];
        if (red + green + blue > 30) {
            ++nonblack;
        }
        if (red > blue + 30 && red > green + 10) {
            ++warm;
        }
        if (blue > red + 30 && blue > green + 10) {
            ++cool;
        }
    }
    if (nonblack < 1000 || warm < 100 || cool < 100) {
        fail("captured scene lacks expected warm/cool content");
        return 1;
    }
    auto pixel_at = [&](float logical_x, float logical_y) {
        const auto x = static_cast<std::uint32_t>(
            logical_x * static_cast<float>(capture.width) / 900.0f);
        const auto y = static_cast<std::uint32_t>(
            logical_y * static_cast<float>(capture.height) / 520.0f);
        const std::size_t index =
            (static_cast<std::size_t>(y) * capture.width + x) * 4u;
        return std::array<int, 4>{
            capture.pixels[index], capture.pixels[index + 1],
            capture.pixels[index + 2], capture.pixels[index + 3]};
    };
    auto near = [](int value, int expected) {
        return value >= expected - 12 && value <= expected + 12;
    };
    const auto additive = pixel_at(790, 40);
    if (!near(additive[0], 255) || !near(additive[1], 0) ||
        !near(additive[2], 255)) {
        fail("Paint additive region did not produce magenta");
        return 1;
    }
    const auto blur_center = pixel_at(770, 85);
    if (!near(blur_center[0], 255) || !near(blur_center[2], 0)) {
        fail("Paint blur region did not keep a blue core");
        return 1;
    }
    const auto layer_add = pixel_at(790, 145);
    if (!near(layer_add[0], 255) || !near(layer_add[1], 255) ||
        !near(layer_add[2], 0)) {
        fail("Layer additive region did not produce cyan");
        return 1;
    }
    const auto clip_inside = pixel_at(790, 220);
    const auto clip_outside = pixel_at(730, 190);
    if (!near(clip_inside[1], 255) || near(clip_inside[2], 255) ||
        !near(clip_outside[2], 255) || near(clip_outside[1], 255)) {
        fail("Path clip region did not clip the green fill");
        return 1;
    }
    const auto material_paint_pixel = pixel_at(790, 285);
    if (!near(material_paint_pixel[1], 255) ||
        near(material_paint_pixel[0], 255) ||
        near(material_paint_pixel[2], 255)) {
        fail("Material Paint region did not sample its tint texture");
        return 1;
    }
    const auto mirror_left = pixel_at(750, 365);
    const auto mirror_right = pixel_at(830, 365);
    if (!near(mirror_left[0], 255) || near(mirror_left[2], 255) ||
        !near(mirror_right[2], 255) || near(mirror_right[0], 255)) {
        fail("custom vertex material did not mirror through its UBO");
        return 1;
    }
    if (!output.empty() && !write_ppm(output, capture)) {
        fail("could not write PPM output");
        return 1;
    }

    std::printf("Canvas public-contract acceptance passed: %ux%u, "
                "nonblack=%zu warm=%zu cool=%zu\n",
                capture.width, capture.height, nonblack, warm, cool);
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    bool atspi_requested = false;
    unsigned quit_after_ms = 0;
    std::string output;
    std::string agency_socket;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        } else if (std::string_view(argv[i]) == "--atspi") {
            atspi_requested = true;
        } else if (std::string_view(argv[i]) == "--quit-after-ms" &&
                   i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
        } else if (std::string_view(argv[i]) == "--output" && i + 1 < argc) {
            output = argv[++i];
        } else if (std::string_view(argv[i]) == "--agency" && i + 1 < argc) {
            agency_socket = argv[++i];
        }
    }
    try {
        return run_acceptance(require_wayland, output, agency_socket,
                              atspi_requested, quit_after_ms);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "acceptance exception: %s\n", error.what());
        return 1;
    }
}
