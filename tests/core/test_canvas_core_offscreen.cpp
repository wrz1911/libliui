#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <harfbuzz/hb-ot.h>

#include "core/loop.hpp"
#include "gfx/context.hpp"
#include "gfx/renderer.hpp"
#include "internal.hpp"
#include "libliui/agency/agency.h"
#include "libliui/core/canvas.h"
#include "libliui/canvas_agency/projection.h"
#include "libliui/core/gradient.h"
#include "libliui/core/image.h"
#include "libliui/core/image.hpp"
#include "libliui/core/layer.h"
#include "libliui/core/material.h"
#include "libliui/core/material.hpp"
#include "libliui/core/path.h"
#include "libliui/core/text.h"
#include "libliui/core/text.hpp"
#include "text/atlas.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"
#include "ui/path_mask.hpp"
#include "wl/display.hpp"

namespace {
    alignas(4) static const unsigned char material_swap_spv[] = {
#embed "material_swap.frag.spv"
    };
    alignas(4) static const unsigned char material_extra_spv[] = {
#embed "material_extra.frag.spv"
    };
    alignas(4) static const unsigned char material_texture_spv[] = {
#embed "material_texture.frag.spv"
    };
    alignas(4) static const unsigned char material_uniform_spv[] = {
#embed "material_uniform.frag.spv"
    };
    alignas(4) static const unsigned char material_mirror_vert_spv[] = {
#embed "material_mirror.vert.spv"
    };
    alignas(4) static const unsigned char material_sample_frag_spv[] = {
#embed "material_sample.frag.spv"
    };
    alignas(4) static const unsigned char material_ubo_spv[] = {
#embed "material_ubo.frag.spv"
    };
    alignas(4) static const unsigned char material_wrap_spv[] = {
#embed "material_wrap.frag.spv"
    };
    alignas(4) static const unsigned char material_lod_spv[] = {
#embed "material_lod.frag.spv"
    };
    alignas(4) static const unsigned char material_vertex_ubo_spv[] = {
#embed "material_vertex_ubo.vert.spv"
    };
    constexpr int kWidth = 128;
    constexpr int kHeight = 128;

    struct Pixel {
        int r = 0;
        int g = 0;
        int b = 0;
        int a = 0;
    };

    int failures = 0;

    void check(bool condition, const char *message) {
        if (!condition) {
            ++failures;
            std::fprintf(stderr, "FAIL: %s\n", message);
        }
    }

    bool near(int actual, int expected, int tolerance = 8) {
        return std::abs(actual - expected) <= tolerance;
    }

    Pixel pixel_at(const libliui::gfx::Readback &readback, int x, int y) {
        if (x < 0 || y < 0 || x >= static_cast<int>(readback.w) ||
            y >= static_cast<int>(readback.h)) {
            return {};
        }
        const auto pixels = readback.pixels();
        const std::size_t offset =
            (static_cast<std::size_t>(y) * readback.w +
             static_cast<std::size_t>(x)) *
            4;
        return Pixel{pixels[offset], pixels[offset + 1], pixels[offset + 2],
                     pixels[offset + 3]};
    }

    libliui_core_path *make_rect(float x, float y, float width, float height) {
        libliui_core_path *path = nullptr;
        if (libliui_core_path_create(&path) != LIBLIUI_RESULT_OK ||
            path == nullptr) {
            return nullptr;
        }
        if (libliui_core_path_move_to(path, x, y) != LIBLIUI_RESULT_OK ||
            libliui_core_path_line_to(path, x + width, y) !=
                LIBLIUI_RESULT_OK ||
            libliui_core_path_line_to(path, x + width, y + height) !=
                LIBLIUI_RESULT_OK ||
            libliui_core_path_line_to(path, x, y + height) !=
                LIBLIUI_RESULT_OK ||
            libliui_core_path_close(path) != LIBLIUI_RESULT_OK) {
            libliui_core_path_destroy(path);
            return nullptr;
        }
        return path;
    }

    libliui_core_paint solid_paint(float r, float g, float b, float a) {
        libliui_core_paint paint{};
        paint.struct_size = sizeof(paint);
        paint.kind = LIBLIUI_CORE_PAINT_SOLID;
        paint.color = libliui_color{r, g, b, a};
        return paint;
    }

    libliui_core_paint linear_paint(float r0, float g0, float b0, float a0,
                                    float r1, float g1, float b1, float a1,
                                    float x0, float y0, float x1, float y1) {
        libliui_core_paint paint{};
        paint.struct_size = sizeof(paint);
        paint.kind = LIBLIUI_CORE_PAINT_LINEAR_GRADIENT;
        paint.color = libliui_color{r0, g0, b0, a0};
        paint.color2 = libliui_color{r1, g1, b1, a1};
        paint.x0 = x0;
        paint.y0 = y0;
        paint.x1 = x1;
        paint.y1 = y1;
        return paint;
    }

    struct CanvasActionRoute {
        int calls = 0;
        std::string node;
        std::string action;
        std::string args;
    };

    libliui_result LIBLIUI_CALL record_canvas_action_simple(
        void *userdata, const char *node, const char *action) {
        auto *route = static_cast<CanvasActionRoute *>(userdata);
        ++route->calls;
        route->node = node != nullptr ? node : "";
        route->action = action != nullptr ? action : "";
        route->args.clear();
        return LIBLIUI_RESULT_OK;
    }

    libliui_result LIBLIUI_CALL record_canvas_action(
        void *userdata, const char *node, const char *action,
        const char *args_json) {
        auto *route = static_cast<CanvasActionRoute *>(userdata);
        ++route->calls;
        route->node = node != nullptr ? node : "";
        route->action = action != nullptr ? action : "";
        route->args = args_json != nullptr ? args_json : "";
        return LIBLIUI_RESULT_OK;
    }

    void count_text_rect(void *userdata, libliui_rect) {
        ++*static_cast<int *>(userdata);
    }

    libliui_core_paint radial_paint(float r0, float g0, float b0, float a0,
                                    float r1, float g1, float b1, float a1,
                                    float cx, float cy, float radius) {
        libliui_core_paint paint{};
        paint.struct_size = sizeof(paint);
        paint.kind = LIBLIUI_CORE_PAINT_RADIAL_GRADIENT;
        paint.color = libliui_color{r0, g0, b0, a0};
        paint.color2 = libliui_color{r1, g1, b1, a1};
        paint.x0 = cx;
        paint.y0 = cy;
        paint.radius = radius;
        return paint;
    }

    libliui_core_gradient *make_rgb_gradient(libliui_core_canvas *canvas) {
        const libliui_core_gradient_stop stops[] = {
            {1.0f, libliui_color{0.0f, 0.0f, 1.0f, 1.0f}},
            {0.0f, libliui_color{1.0f, 0.0f, 0.0f, 1.0f}},
            {0.5f, libliui_color{0.0f, 1.0f, 0.0f, 1.0f}}};
        libliui_core_gradient_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.stops = stops;
        desc.stop_count = 3;
        libliui_core_gradient *gradient = nullptr;
        if (libliui_core_gradient_create(canvas, &desc, &gradient) !=
                LIBLIUI_RESULT_OK ||
            gradient == nullptr) {
            return nullptr;
        }
        return gradient;
    }

    libliui_core_gradient *make_conic_gradient(libliui_core_canvas *canvas) {
        const libliui_core_gradient_stop stops[] = {
            {0.0f, libliui_color{1.0f, 0.0f, 0.0f, 1.0f}},
            {0.25f, libliui_color{0.0f, 1.0f, 0.0f, 1.0f}},
            {0.5f, libliui_color{0.0f, 0.0f, 1.0f, 1.0f}},
            {0.75f, libliui_color{1.0f, 1.0f, 0.0f, 1.0f}},
            {1.0f, libliui_color{1.0f, 0.0f, 0.0f, 1.0f}}};
        libliui_core_gradient_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.stops = stops;
        desc.stop_count = 5;
        libliui_core_gradient *gradient = nullptr;
        if (libliui_core_gradient_create(canvas, &desc, &gradient) !=
                LIBLIUI_RESULT_OK ||
            gradient == nullptr) {
            return nullptr;
        }
        return gradient;
    }
} // namespace

int main() {
    if (std::getenv("WAYLAND_DISPLAY") == nullptr &&
        std::getenv("WAYLAND_SOCKET") == nullptr) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    try {
        libliui::Loop loop;
        libliui::wl::Display display(loop);
        libliui::gfx::Context gpu(display.display);
        libliui::gfx::Renderer renderer(gpu);
        libliui::text::Fonts fonts{libliui::text::FontSpec{}};
        libliui::text::Shaper shaper{fonts};
        libliui::text::Atlas atlas{renderer, fonts};
        libliui::ui::Painter painter{atlas, shaper, fonts};
        libliui::ui::PathMaskCache masks{renderer};

        libliui_core_canvas helper{};
        helper.painter = &painter;
        helper.renderer = &renderer;
        helper.path_masks = &masks;
        helper.width = static_cast<float>(kWidth);
        helper.height = static_cast<float>(kHeight);
        helper.scale = 1.0f;
        helper.active = true;

        const std::uint8_t recovery_pixels[16]{255, 0, 0, 255, 0, 255, 0, 255,
                                               0, 0, 255, 255, 255, 255, 255,
                                               255};
        libliui_core_texture *recovery_texture = nullptr;
        check(libliui_core_canvas_create_texture(
                  &helper, 2, 2, recovery_pixels, 0, &recovery_texture) ==
                      LIBLIUI_RESULT_OK &&
                  recovery_texture != nullptr,
              "recovery fixture texture can be created");
        libliui_core_layer *recovery_layer = nullptr;
        check(libliui_core_layer_create(&helper, &recovery_layer) ==
                      LIBLIUI_RESULT_OK &&
                  recovery_layer != nullptr,
              "recovery fixture layer can be created");
        libliui_core_material *recovery_material = nullptr;
        check(libliui_core_material_create(
                  &helper, material_swap_spv,
                  sizeof(material_swap_spv),
                  &recovery_material) == LIBLIUI_RESULT_OK &&
                  recovery_material != nullptr,
              "recovery fixture material can be created");
        wl_surface *probe_surface =
            wl_compositor_create_surface(display.compositor);
        libliui::gfx::Target *probe_target =
            probe_surface != nullptr
                ? renderer.create_target(display.display, probe_surface)
                : nullptr;
        check(probe_target != nullptr, "recovery target can be created");
        const std::uint64_t initial_generation = renderer.generation();
        renderer.recover_device();
        atlas.reset_after_device_loss();
        masks.reset_after_device_loss();
        check(renderer.generation() == initial_generation + 1,
              "device recovery advances the renderer generation");
        check(gpu.device != VK_NULL_HANDLE,
              "device recovery creates a new logical device");
        check(probe_target != nullptr &&
                  probe_target->surface != VK_NULL_HANDLE &&
                  probe_target->swapchain != VK_NULL_HANDLE,
              "device recovery recreates a live target");
        check(libliui_core_canvas_draw_texture(
                  &helper, recovery_texture,
                  libliui_rect{0.0f, 0.0f, 2.0f, 2.0f},
                  libliui_color{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.0f) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pre-recovery texture is rejected after device recovery");
        if (recovery_layer != nullptr) {
            check(libliui_core_canvas_begin_layer(
                      &helper, recovery_layer) ==
                      LIBLIUI_RESULT_INVALID_STATE,
                  "pre-recovery layer is rejected after device recovery");
        }
        if (recovery_material != nullptr) {
            const float stale_params[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            check(libliui_core_material_set_params(
                      recovery_material, stale_params) ==
                      LIBLIUI_RESULT_INVALID_STATE,
                  "pre-recovery material setter is rejected");
        }
        libliui_core_texture_destroy(recovery_texture);
        libliui_core_layer_destroy(recovery_layer);
        libliui_core_material_destroy(recovery_material);
        if (probe_target != nullptr) {
            renderer.destroy_target(probe_target);
        }
        if (probe_surface != nullptr) {
            wl_surface_destroy(probe_surface);
        }

        libliui_agency_world_desc world_desc{};
        world_desc.struct_size = static_cast<std::uint32_t>(
            sizeof(world_desc));
        world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
        world_desc.app_name = "canvas-agency-test";
        world_desc.app_version = "0.1";
        libliui_agency_world *state_world = nullptr;
        check(libliui_agency_world_create(&world_desc, &state_world) ==
                      LIBLIUI_RESULT_OK &&
                  state_world != nullptr,
              "Canvas Agency test world can be created");
        libliui_canvas_agency_desc state_bridge_desc{};
        state_bridge_desc.struct_size = static_cast<std::uint32_t>(
            sizeof(state_bridge_desc));
        state_bridge_desc.id_prefix = "statetest";
        libliui_canvas_agency *state_bridge = nullptr;
        if (state_world != nullptr) {
            check(libliui_canvas_agency_create(
                      state_world, &state_bridge_desc, &state_bridge) ==
                          LIBLIUI_RESULT_OK &&
                      state_bridge != nullptr,
                  "Canvas Agency bridge can be created");
        }
        if (state_bridge != nullptr) {
            libliui_core_canvas state_canvas = helper;
            check(libliui_canvas_agency_sync(state_bridge, &state_canvas) ==
                      LIBLIUI_RESULT_OK,
                  "Canvas Agency state can be synchronized");
            char *snapshot = nullptr;
            check(libliui_agency_world_snapshot_json(state_world, &snapshot) ==
                      LIBLIUI_RESULT_OK &&
                      snapshot != nullptr,
                  "Canvas Agency world snapshot can be read");
            if (snapshot != nullptr) {
                const std::string text = snapshot;
                check(text.find("\"id\":\"statetest:canvas\"") !=
                          std::string::npos &&
                          text.find("\"id\":\"statetest:canvas:state\"") !=
                              std::string::npos &&
                          text.find("\"id\":\"statetest:canvas:scale\"") !=
                              std::string::npos &&
                          text.find("\"id\":\"statetest:canvas:transform\"") !=
                              std::string::npos &&
                          text.find("[1,0,0,1,0,0]") != std::string::npos,
                      "Canvas Agency projects size, scale, transform and depth nodes");
                libliui_agency_string_free(snapshot);
            }
            check(libliui_core_canvas_translate(&state_canvas, 10.0f, 20.0f) ==
                      LIBLIUI_RESULT_OK &&
                      libliui_canvas_agency_sync(state_bridge, &state_canvas) ==
                          LIBLIUI_RESULT_OK,
                  "Canvas Agency sync follows Canvas state changes");
            snapshot = nullptr;
            check(libliui_agency_world_snapshot_json(state_world, &snapshot) ==
                      LIBLIUI_RESULT_OK &&
                      snapshot != nullptr,
                  "Canvas Agency updated snapshot can be read");
            if (snapshot != nullptr) {
                const std::string text = snapshot;
                check(text.find("[1,0,0,1,10,20]") != std::string::npos,
                      "Canvas Agency transform node follows state changes");
                libliui_agency_string_free(snapshot);
            }
            static const char *const object_actions[] = {"click"};
            libliui_canvas_agency_object object{};
            object.struct_size =
                static_cast<std::uint32_t>(sizeof(object));
            object.id = "box";
            object.role = "button";
            object.name = "Canvas box";
            object.value = "box-value";
            object.bounds = libliui_rect{0.0f, 0.0f, 100.0f, 50.0f};
            object.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                           LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
            object.actions = object_actions;
            object.action_count = 1;
            object.numeric_value = 3.0;
            object.numeric_min = 0.0;
            object.numeric_max = 10.0;
            object.numeric_increment = 1.0;

            libliui_text_style label_style{};
            label_style.struct_size = sizeof(label_style);
            label_style.size = 16.0f;
            label_style.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            libliui_core_text_run label_run{};
            label_run.struct_size = sizeof(label_run);
            label_run.utf8 = "Hello";
            label_run.utf8_length = 5;
            label_run.style = label_style;
            libliui_core_text *label = nullptr;
            check(libliui_core_text_create(&label_run, 1, 120.0f, &label) ==
                          LIBLIUI_RESULT_OK &&
                      label != nullptr,
                  "Canvas Agency label Text can be created");
            libliui_canvas_agency_object text_object{};
            text_object.struct_size =
                static_cast<std::uint32_t>(sizeof(text_object));
            text_object.id = "label";
            text_object.name = "Canvas label";
            text_object.bounds = libliui_rect{10.0f, 60.0f, 0.0f, 0.0f};
            text_object.text = label;
            const libliui_canvas_agency_object objects[] = {object,
                                                            text_object};
            check(libliui_canvas_agency_set_objects(
                      state_bridge, objects, 2) == LIBLIUI_RESULT_OK &&
                      libliui_canvas_agency_sync(state_bridge,
                                                 &state_canvas) ==
                          LIBLIUI_RESULT_OK,
                  "Canvas Agency semantic objects can be declared");
            snapshot = nullptr;
            check(libliui_agency_world_snapshot_json(state_world, &snapshot) ==
                      LIBLIUI_RESULT_OK &&
                      snapshot != nullptr,
                  "Canvas Agency object snapshot can be read");
            if (snapshot != nullptr) {
                const std::string text = snapshot;
                check(text.find("\"id\":\"statetest:object:box\"") !=
                          std::string::npos &&
                          text.find("\"name\":\"Canvas box\"") !=
                              std::string::npos &&
                          text.find("\"role\":\"button\"") !=
                              std::string::npos &&
                          text.find("\"bounds\":[10.0,20.0,100.0,50.0]") !=
                              std::string::npos &&
                          text.find("\"actions\":[\"click\"]") !=
                              std::string::npos,
                      "Canvas Agency object projects transformed bounds and actions");
                libliui_agency_string_free(snapshot);
            }
            check(libliui_canvas_agency_begin_legacy_draw(
                      state_bridge, &state_canvas, "box") ==
                          LIBLIUI_RESULT_OK &&
                      libliui_core_canvas_fill_rect(
                          &state_canvas,
                          libliui_rect{0.0f, 0.0f, 10.0f, 10.0f},
                          libliui_color{0.2f, 0.3f, 0.4f, 1.0f},
                          0.0f) ==
                          LIBLIUI_RESULT_OK &&
                      libliui_canvas_agency_end_legacy_draw(
                          state_bridge, &state_canvas) ==
                          LIBLIUI_RESULT_OK,
                  "Canvas Agency legacy draw scope wraps fill_rect");
            check(libliui_canvas_agency_sync(state_bridge, &state_canvas) ==
                          LIBLIUI_RESULT_OK,
                  "Canvas Agency legacy draw sync succeeds");
            snapshot = nullptr;
            check(libliui_agency_world_snapshot_json(state_world, &snapshot) ==
                      LIBLIUI_RESULT_OK &&
                      snapshot != nullptr,
                  "Canvas Agency legacy draw snapshot can be read");
            if (snapshot != nullptr) {
                const std::string text = snapshot;
                check(text.find("\"id\":\"statetest:object:box:draw\"") !=
                          std::string::npos &&
                          text.find("\"role\":\"draw\"") !=
                              std::string::npos &&
                          text.find("\\\"draws\\\":") != std::string::npos,
                      "Canvas Agency projects the owner-declared legacy draw");
                libliui_agency_string_free(snapshot);
            }
            snapshot = nullptr;
            check(libliui_agency_world_snapshot_json(state_world, &snapshot) ==
                      LIBLIUI_RESULT_OK &&
                      snapshot != nullptr,
                  "Canvas Agency Text snapshot can be read");
            if (snapshot != nullptr) {
                const std::string text = snapshot;
                check(text.find("\"id\":\"statetest:object:label\"") !=
                          std::string::npos &&
                          text.find("\"role\":\"text\"") !=
                              std::string::npos &&
                          text.find("\"value\":\"Hello\"") !=
                              std::string::npos &&
                          text.find("\"bounds\":[20.0,80.0,") !=
                              std::string::npos &&
                          text.find("\"text\":{") !=
                              std::string::npos,
                      "Canvas Agency Text object derives value, role, bounds and text state");
                libliui_agency_string_free(snapshot);
            }
            CanvasActionRoute route;
            check(libliui_canvas_agency_dispatch_action_args(
                      state_bridge, "statetest:object:box", "click",
                      "{\"tag\":7}", record_canvas_action, &route) ==
                          LIBLIUI_RESULT_OK &&
                      route.calls == 1 &&
                      route.node == "statetest:object:box" &&
                      route.action == "click" &&
                      route.args == "{\"tag\":7}",
                  "Canvas Agency object action dispatches to host");
            check(libliui_canvas_agency_dispatch_action(
                      state_bridge, "statetest:object:box", "click",
                      record_canvas_action_simple, &route) ==
                          LIBLIUI_RESULT_OK &&
                      route.calls == 2 &&
                      route.node == "statetest:object:box" &&
                      route.action == "click" &&
                      route.args.empty(),
                  "Canvas Agency basic action dispatches to host");
            check(libliui_canvas_agency_dispatch_action(
                      state_bridge, "statetest:object:box", "toggle",
                      record_canvas_action_simple, &route) ==
                      LIBLIUI_RESULT_UNSUPPORTED &&
                      route.calls == 2,
                  "Canvas Agency rejects undeclared object actions");
            libliui_core_layer *state_layer = nullptr;
            check(libliui_core_layer_create(&state_canvas, &state_layer) ==
                          LIBLIUI_RESULT_OK &&
                      state_layer != nullptr,
                  "Canvas Agency Layer can be created");
            if (state_layer != nullptr) {
                check(libliui_core_layer_set_alpha(state_layer, 0.75f) ==
                              LIBLIUI_RESULT_OK &&
                          libliui_core_layer_set_blur(state_layer, 1.5f) ==
                              LIBLIUI_RESULT_OK &&
                          libliui_core_layer_set_blend(
                              state_layer, LIBLIUI_CORE_LAYER_BLEND_ADD) ==
                              LIBLIUI_RESULT_OK &&
                          libliui_core_canvas_begin_layer(&state_canvas,
                                                           state_layer) ==
                              LIBLIUI_RESULT_OK,
                      "Canvas Agency Layer state can be configured");
                libliui_canvas_agency_object layer_object{};
                layer_object.struct_size = static_cast<std::uint32_t>(
                    sizeof(layer_object));
                layer_object.id = "stage";
                layer_object.name = "Stage";
                layer_object.layer = state_layer;
                check(libliui_canvas_agency_set_objects(
                          state_bridge, &layer_object, 1) ==
                              LIBLIUI_RESULT_OK &&
                          libliui_canvas_agency_sync(state_bridge,
                                                     &state_canvas) ==
                              LIBLIUI_RESULT_OK,
                      "Canvas Agency Layer object can be synchronized");
                snapshot = nullptr;
                check(libliui_agency_world_snapshot_json(state_world,
                                                          &snapshot) ==
                              LIBLIUI_RESULT_OK &&
                          snapshot != nullptr,
                      "Canvas Agency Layer snapshot can be read");
                if (snapshot != nullptr) {
                    const std::string text = snapshot;
                    check(text.find("\"id\":\"statetest:object:stage\"") !=
                              std::string::npos &&
                              text.find("\"role\":\"layer\"") !=
                                  std::string::npos &&
                              text.find("\"name\":\"Stage\"") !=
                                  std::string::npos &&
                              text.find("\"bounds\":[10.0,20.0,128.0,128.0]") !=
                                  std::string::npos,
                          "Canvas Agency Layer projects role, name and transformed bounds");
                    libliui_agency_string_free(snapshot);
                }
                check(libliui_canvas_agency_set_objects(state_bridge, nullptr,
                                                        0) ==
                          LIBLIUI_RESULT_OK,
                      "Canvas Agency Layer object can be cleared");
                check(libliui_core_canvas_end_layer(&state_canvas) ==
                          LIBLIUI_RESULT_OK,
                      "Canvas Agency Layer can end");
                libliui_core_layer_destroy(state_layer);
            }
            libliui_core_path *state_path = nullptr;
            check(libliui_core_path_create(&state_path) == LIBLIUI_RESULT_OK &&
                      state_path != nullptr &&
                      libliui_core_path_move_to(state_path, 0.0f, 0.0f) ==
                          LIBLIUI_RESULT_OK &&
                      libliui_core_path_line_to(state_path, 10.0f, 20.0f) ==
                          LIBLIUI_RESULT_OK,
                  "Canvas Agency Path can be created");
            if (state_path != nullptr) {
                libliui_canvas_agency_object path_object{};
                path_object.struct_size = static_cast<std::uint32_t>(
                    sizeof(path_object));
                path_object.id = "shape";
                path_object.name = "State path";
                path_object.path = state_path;
                check(libliui_canvas_agency_set_objects(
                          state_bridge, &path_object, 1) ==
                              LIBLIUI_RESULT_OK &&
                          libliui_canvas_agency_sync(state_bridge,
                                                     &state_canvas) ==
                              LIBLIUI_RESULT_OK,
                      "Canvas Agency Path object can be synchronized");
                snapshot = nullptr;
                check(libliui_agency_world_snapshot_json(state_world,
                                                          &snapshot) ==
                              LIBLIUI_RESULT_OK &&
                          snapshot != nullptr,
                      "Canvas Agency Path snapshot can be read");
                if (snapshot != nullptr) {
                    const std::string text = snapshot;
                    check(text.find("\"id\":\"statetest:object:shape\"") !=
                              std::string::npos &&
                              text.find("\"role\":\"path\"") !=
                                  std::string::npos &&
                              text.find("\"name\":\"State path\"") !=
                                  std::string::npos &&
                              text.find("\"bounds\":[10.0,20.0,10.0,20.0]") !=
                                  std::string::npos,
                          "Canvas Agency Path projects role, name and transformed bounds");
                    libliui_agency_string_free(snapshot);
                }
                check(libliui_canvas_agency_set_objects(state_bridge, nullptr,
                                                        0) ==
                          LIBLIUI_RESULT_OK,
                      "Canvas Agency Path object can be cleared");
                libliui_core_path_destroy(state_path);
            }
            std::array<std::uint8_t, 4u * 8u * 4u> state_image_pixels{};
            libliui_core_image *state_image = nullptr;
            check(libliui_core_image_create(
                      &state_canvas, 4, 8, state_image_pixels.data(), 0,
                      LIBLIUI_CORE_IMAGE_FILTER_NEAREST, &state_image) ==
                          LIBLIUI_RESULT_OK &&
                      state_image != nullptr,
                  "Canvas Agency Image can be created");
            if (state_image != nullptr) {
                libliui_canvas_agency_object image_object{};
                image_object.struct_size = static_cast<std::uint32_t>(
                    sizeof(image_object));
                image_object.id = "bitmap";
                image_object.name = "State bitmap";
                image_object.image = state_image;
                check(libliui_canvas_agency_set_objects(
                          state_bridge, &image_object, 1) ==
                              LIBLIUI_RESULT_OK &&
                          libliui_canvas_agency_sync(state_bridge,
                                                     &state_canvas) ==
                              LIBLIUI_RESULT_OK,
                      "Canvas Agency Image object can be synchronized");
                snapshot = nullptr;
                check(libliui_agency_world_snapshot_json(state_world,
                                                          &snapshot) ==
                              LIBLIUI_RESULT_OK &&
                          snapshot != nullptr,
                      "Canvas Agency Image snapshot can be read");
                if (snapshot != nullptr) {
                    const std::string text = snapshot;
                    check(text.find("\"id\":\"statetest:object:bitmap\"") !=
                              std::string::npos &&
                              text.find("\"role\":\"image\"") !=
                                  std::string::npos &&
                              text.find("\"bounds\":[10.0,20.0,4.0,8.0]") !=
                                  std::string::npos &&
                              text.find("\"value\":\"{\\\"width\\\":4,"
                                        "\\\"height\\\":8}\"") !=
                                  std::string::npos,
                          "Canvas Agency Image projects role, intrinsic bounds and dimensions");
                    libliui_agency_string_free(snapshot);
                }
                check(libliui_canvas_agency_set_objects(state_bridge, nullptr,
                                                        0) ==
                          LIBLIUI_RESULT_OK,
                      "Canvas Agency Image object can be cleared");
                libliui_core_image_destroy(state_image);
            }
            check(libliui_canvas_agency_set_objects(state_bridge, nullptr, 0) ==
                      LIBLIUI_RESULT_OK &&
                      libliui_canvas_agency_sync(state_bridge,
                                                 &state_canvas) ==
                          LIBLIUI_RESULT_OK,
                  "Canvas Agency object set can be cleared");
            snapshot = nullptr;
            check(libliui_agency_world_snapshot_json(state_world, &snapshot) ==
                      LIBLIUI_RESULT_OK &&
                      snapshot != nullptr,
                  "Canvas Agency cleared-object snapshot can be read");
            if (snapshot != nullptr) {
                check(std::strstr(snapshot, "statetest:object:") == nullptr,
                      "Canvas Agency removes cleared object nodes");
                libliui_agency_string_free(snapshot);
            }
            if (label != nullptr) {
                libliui_core_text_destroy(label);
            }
            libliui_canvas_agency_destroy(state_bridge);
            snapshot = nullptr;
            check(libliui_agency_world_snapshot_json(state_world, &snapshot) ==
                      LIBLIUI_RESULT_OK &&
                      snapshot != nullptr,
                  "Canvas Agency world snapshot after destroy can be read");
            if (snapshot != nullptr) {
                check(std::strstr(snapshot, "statetest:") == nullptr,
                      "Canvas Agency destroy removes its nodes");
                libliui_agency_string_free(snapshot);
            }
        }
        if (state_world != nullptr) {
            libliui_agency_world_destroy(state_world);
        }

        auto render = [&](auto &&draw) {
            return painter.render_offscreen(
                renderer, kWidth, kHeight, 1.0f,
                [&](libliui::ui::Painter &p) {
                    libliui_core_canvas canvas{};
                    canvas.painter = &p;
                    canvas.renderer = &renderer;
                    canvas.path_masks = &masks;
                    canvas.width = static_cast<float>(kWidth);
                    canvas.height = static_cast<float>(kHeight);
                    canvas.scale = 1.0f;
                    canvas.active = true;
                    draw(canvas);
                });
        };

        {
            libliui_text_style cell_style{};
            cell_style.struct_size = sizeof(cell_style);
            cell_style.size = 24.0f;
            cell_style.color = libliui_color{1.0f, 0.0f, 0.0f, 1.0f};
            float cell_width = 0.0f;
            check(libliui_core_canvas_measure_text(
                      &helper, "0", 1, &cell_style, &cell_width) ==
                          LIBLIUI_RESULT_OK &&
                      cell_width > 0.0f,
                  "cell text measures the representative advance");
            const float cell_height = 32.0f;
            const float grid_x = 8.0f;
            const float grid_y = 8.0f;
            libliui_core_text_cell cells[4]{};
            cells[0].struct_size = sizeof(cells[0]);
            cells[0].utf8 = "0";
            cells[0].utf8_length = 1;
            cells[0].column = 1;
            cells[0].row = 1;
            cells[0].span = 1;
            cells[0].style = cell_style;
            libliui_text_style underline_style{};
            underline_style.struct_size = sizeof(underline_style);
            underline_style.size = 20.0f;
            underline_style.color =
                libliui_color{0.0f, 1.0f, 0.0f, 1.0f};
            underline_style.flags = LIBLIUI_TEXT_STYLE_UNDERLINE;
            cells[1].struct_size = sizeof(cells[1]);
            cells[1].utf8 = nullptr;
            cells[1].utf8_length = 0;
            cells[1].column = 2;
            cells[1].row = 2;
            cells[1].span = 2;
            cells[1].style = underline_style;
            const char box_line[] = "\xE2\x94\x80"; // ─
            libliui_text_style box_style{};
            box_style.struct_size = sizeof(box_style);
            box_style.size = 24.0f;
            box_style.color = libliui_color{0.0f, 0.0f, 1.0f, 1.0f};
            cells[2].struct_size = sizeof(cells[2]);
            cells[2].utf8 = box_line;
            cells[2].utf8_length = 3;
            cells[2].column = 0;
            cells[2].row = 0;
            cells[2].span = 1;
            cells[2].style = box_style;
            const char full_block[] = "\xE2\x96\x88"; // █
            libliui_text_style block_style{};
            block_style.struct_size = sizeof(block_style);
            block_style.size = 24.0f;
            block_style.color =
                libliui_color{1.0f, 1.0f, 0.0f, 1.0f};
            cells[3].struct_size = sizeof(cells[3]);
            cells[3].utf8 = full_block;
            cells[3].utf8_length = 3;
            cells[3].column = 3;
            cells[3].row = 0;
            cells[3].span = 1;
            cells[3].style = block_style;
            const auto cell_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f,
                                           static_cast<float>(kWidth),
                                           static_cast<float>(kHeight)},
                              libliui_color{0.0f, 0.0f, 0.0f, 1.0f},
                              0.0f) == LIBLIUI_RESULT_OK,
                          "cell text background clears");
                    check(libliui_core_canvas_draw_text_cells(
                              &canvas, grid_x, grid_y, cell_width,
                              cell_height, cells, 4) == LIBLIUI_RESULT_OK,
                          "fixed-grid text cells draw");
                });
            int red_count = 0;
            int red_min_x = kWidth;
            int red_max_x = -1;
            int red_min_y = kHeight;
            int red_max_y = -1;
            int green_count = 0;
            int green_min_x = kWidth;
            int green_max_x = -1;
            int green_min_y = kHeight;
            int green_max_y = -1;
            int blue_count = 0;
            int blue_min_x = kWidth;
            int blue_max_x = -1;
            int blue_min_y = kHeight;
            int blue_max_y = -1;
            int yellow_count = 0;
            int yellow_min_x = kWidth;
            int yellow_max_x = -1;
            int yellow_min_y = kHeight;
            int yellow_max_y = -1;
            for (int py = 0; py < static_cast<int>(cell_image.h); ++py) {
                for (int px = 0; px < static_cast<int>(cell_image.w); ++px) {
                    const Pixel pixel = pixel_at(cell_image, px, py);
                    if (pixel.r > 120 && pixel.r > pixel.g + 60 &&
                        pixel.r > pixel.b + 60) {
                        ++red_count;
                        red_min_x = std::min(red_min_x, px);
                        red_max_x = std::max(red_max_x, px);
                        red_min_y = std::min(red_min_y, py);
                        red_max_y = std::max(red_max_y, py);
                    }
                    if (pixel.g > 120 && pixel.g > pixel.r + 60 &&
                        pixel.g > pixel.b + 60) {
                        ++green_count;
                        green_min_x = std::min(green_min_x, px);
                        green_max_x = std::max(green_max_x, px);
                        green_min_y = std::min(green_min_y, py);
                        green_max_y = std::max(green_max_y, py);
                    }
                    if (pixel.b > 120 && pixel.b > pixel.r + 60 &&
                        pixel.b > pixel.g + 60) {
                        ++blue_count;
                        blue_min_x = std::min(blue_min_x, px);
                        blue_max_x = std::max(blue_max_x, px);
                        blue_min_y = std::min(blue_min_y, py);
                        blue_max_y = std::max(blue_max_y, py);
                    }
                    if (pixel.r > 200 && pixel.g > 200 &&
                        pixel.b < 60) {
                        ++yellow_count;
                        yellow_min_x = std::min(yellow_min_x, px);
                        yellow_max_x = std::max(yellow_max_x, px);
                        yellow_min_y = std::min(yellow_min_y, py);
                        yellow_max_y = std::max(yellow_max_y, py);
                    }
                }
            }
            const float glyph_left = grid_x + cell_width;
            const float glyph_top = grid_y + cell_height;
            const float glyph_right = glyph_left + cell_width;
            const float glyph_bottom = glyph_top + cell_height;
            check(red_count > 16, "cell glyph renders pixels");
            check(red_max_x >= 0 &&
                      red_min_x >= static_cast<int>(glyph_left) - 2 &&
                      red_max_x <= static_cast<int>(glyph_right) + 2 &&
                      red_min_y >= static_cast<int>(glyph_top) - 2 &&
                      red_max_y <= static_cast<int>(glyph_bottom) + 2,
                  "cell glyph stays inside its cell box");
            const float underline_left = grid_x + 2.0f * cell_width;
            const float underline_right =
                underline_left + 2.0f * cell_width;
            const float underline_top = grid_y + 2.0f * cell_height;
            const float underline_bottom = underline_top + cell_height;
            check(green_count > 16, "cell decoration renders pixels");
            check(green_max_x >= 0 &&
                      green_min_x <=
                          static_cast<int>(underline_left) + 4 &&
                      green_max_x >=
                          static_cast<int>(underline_right) - 5 &&
                      green_min_y >=
                          static_cast<int>(underline_top) - 2 &&
                      green_max_y <=
                          static_cast<int>(underline_bottom) + 2,
                  "cell decoration spans the cell span inside its row");
            const float line_left = grid_x;
            const float line_right = grid_x + cell_width;
            const float line_top = grid_y;
            const float line_bottom = grid_y + cell_height;
            check(blue_count > 12, "procedural box line renders pixels");
            check(blue_max_x >= 0 &&
                      blue_min_x <= static_cast<int>(line_left) + 4 &&
                      blue_max_x >= static_cast<int>(line_right) - 5 &&
                      blue_min_y >= static_cast<int>(line_top) &&
                      blue_max_y <= static_cast<int>(line_bottom),
                  "procedural box line spans the cell box");
            const float block_left = grid_x + 3.0f * cell_width;
            const float block_right = block_left + cell_width;
            const float block_top = grid_y;
            const float block_bottom = grid_y + cell_height;
            check(yellow_count > 160, "procedural block fills pixels");
            check(yellow_max_x >= 0 &&
                      yellow_min_x >=
                          static_cast<int>(block_left) - 2 &&
                      yellow_max_x <=
                          static_cast<int>(block_right) + 2 &&
                      yellow_min_y >=
                          static_cast<int>(block_top) - 2 &&
                      yellow_max_y <=
                          static_cast<int>(block_bottom) + 2,
                  "procedural block stays inside its cell box");
        }

        {
            // Underline styles on blank fixed-grid cells: only decoration
            // pixels are drawn, so each pattern can be measured directly.
            libliui_text_style decoration_style{};
            decoration_style.struct_size = sizeof(decoration_style);
            decoration_style.size = 16.0f;
            decoration_style.color =
                libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            decoration_style.flags = LIBLIUI_TEXT_STYLE_UNDERLINE;
            decoration_style.decoration_thickness = 2.0f;
            struct DecorationStats {
                int pixels = 0;
                int min_x = kWidth;
                int max_x = -1;
                int min_y = kHeight;
                int max_y = -1;
                int column_runs = 0;
                int max_column_run = 0;
                int row_runs = 0;
            };
            auto decoration_stats =
                [&](const libliui::gfx::Readback &image) {
                    DecorationStats stats;
                    std::vector<bool> columns(kWidth, false);
                    std::vector<bool> rows(kHeight, false);
                    for (int py = 0; py < kHeight; ++py) {
                        for (int px = 0; px < kWidth; ++px) {
                            const Pixel pixel = pixel_at(image, px, py);
                            if (pixel.r > 80 && pixel.g > 80 &&
                                pixel.b > 80) {
                                ++stats.pixels;
                                stats.min_x = std::min(stats.min_x, px);
                                stats.max_x = std::max(stats.max_x, px);
                                stats.min_y = std::min(stats.min_y, py);
                                stats.max_y = std::max(stats.max_y, py);
                                columns[px] = true;
                                rows[py] = true;
                            }
                        }
                    }
                    auto runs = [](const std::vector<bool> &line) {
                        int count = 0;
                        int longest = 0;
                        int run = 0;
                        for (bool filled : line) {
                            if (filled) {
                                ++run;
                                longest = std::max(longest, run);
                            } else if (run > 0) {
                                ++count;
                                run = 0;
                            }
                        }
                        if (run > 0) {
                            ++count;
                        }
                        return std::pair<int, int>{count, longest};
                    };
                    const auto [col_runs, max_col] = runs(columns);
                    stats.column_runs = col_runs;
                    stats.max_column_run = max_col;
                    stats.row_runs = runs(rows).first;
                    return stats;
                };
            auto render_underline_style = [&](std::uint32_t style) {
                libliui_core_text_cell cell{};
                cell.struct_size = sizeof(cell);
                cell.utf8 = nullptr;
                cell.utf8_length = 0;
                cell.column = 0;
                cell.row = 0;
                cell.span = 12;
                cell.style = decoration_style;
                cell.style.underline_style = style;
                return render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f,
                                           static_cast<float>(kWidth),
                                           static_cast<float>(kHeight)},
                              libliui_color{0.0f, 0.0f, 0.0f, 1.0f},
                              0.0f) == LIBLIUI_RESULT_OK,
                          "decoration style background clears");
                    check(libliui_core_canvas_draw_text_cells(
                              &canvas, 8.0f, 8.0f, 8.0f, 32.0f, &cell,
                              1) == LIBLIUI_RESULT_OK,
                          "decoration style cell draws");
                });
            };
            const DecorationStats single = decoration_stats(
                render_underline_style(LIBLIUI_TEXT_UNDERLINE_SINGLE));
            const DecorationStats double_line = decoration_stats(
                render_underline_style(LIBLIUI_TEXT_UNDERLINE_DOUBLE));
            const DecorationStats curly = decoration_stats(
                render_underline_style(LIBLIUI_TEXT_UNDERLINE_CURLY));
            const DecorationStats dotted = decoration_stats(
                render_underline_style(LIBLIUI_TEXT_UNDERLINE_DOTTED));
            const DecorationStats dashed = decoration_stats(
                render_underline_style(LIBLIUI_TEXT_UNDERLINE_DASHED));
            for (const auto &stats :
                 {single, double_line, curly, dotted, dashed}) {
                check(stats.pixels > 40 && stats.min_x <= 9 &&
                          stats.max_x >= 95,
                      "underline style spans the fixed-grid cell span");
            }
            check(single.row_runs == 1 &&
                      single.max_y - single.min_y <= 3,
                  "single underline is one thin band");
            check(double_line.row_runs >= 2 &&
                      double_line.max_y - double_line.min_y >
                          single.max_y - single.min_y + 1,
                  "double underline draws two separated bands");
            check(curly.column_runs == 1 &&
                      curly.max_y - curly.min_y >=
                          single.max_y - single.min_y + 2,
                  "curly underline is continuous and varies vertically");
            check(dotted.column_runs >= 8 &&
                      dotted.max_column_run <= 4,
                  "dotted underline draws repeated short dots");
            check(dashed.column_runs >= 3 &&
                      dashed.column_runs < dotted.column_runs &&
                      dashed.max_column_run > dotted.max_column_run + 1,
                  "dashed underline draws longer dashes with gaps");
        }

        {
            // Synthetic bold/italic: override the face to a known regular
            // face, then request the feature so no real face is selected.
            const std::uint16_t latin_regular = fonts.face_for(U'A', 0);
            const std::uint16_t latin_italic =
                fonts.face_for(U'A', libliui::text::italic);
            check(latin_regular != libliui::text::no_face &&
                      latin_italic != libliui::text::no_face,
                  "synthetic fixture faces resolve");
            check(fonts.synthetic_style(latin_regular,
                                        libliui::text::italic) ==
                      libliui::text::synthetic_italic,
                  "a regular face asks for synthetic italic");
            check(fonts.synthetic_style(latin_italic,
                                        libliui::text::italic) ==
                      libliui::text::synthetic_none,
                  "the real italic face needs no synthetic slant");
            libliui::ui::TextStyle base_style{};
            base_style.size = 40.0f;
            base_style.color =
                libliui::ui::Color{1.0f, 1.0f, 1.0f, 1.0f};
            base_style.face = latin_regular;
            libliui::ui::TextStyle bold_style = base_style;
            bold_style.features = libliui::text::semibold;
            libliui::ui::TextStyle italic_style = base_style;
            italic_style.features = libliui::text::italic;
            struct GlyphStats {
                int pixels = 0;
                double centroid_x = 0.0;
                int max_x = -1;
            };
            auto glyph_stats = [&](const libliui::gfx::Readback &image) {
                GlyphStats stats;
                long long sum_x = 0;
                for (int py = 0; py < kHeight; ++py) {
                    for (int px = 0; px < kWidth; ++px) {
                        const Pixel pixel = pixel_at(image, px, py);
                        if (pixel.r > 80 && pixel.g > 80 &&
                            pixel.b > 80) {
                            ++stats.pixels;
                            stats.max_x = std::max(stats.max_x, px);
                            sum_x += px;
                        }
                    }
                }
                if (stats.pixels > 0) {
                    stats.centroid_x =
                        static_cast<double>(sum_x) / stats.pixels;
                }
                return stats;
            };
            auto render_glyph_style =
                [&](const libliui::ui::TextStyle &style) {
                    return render([&](libliui_core_canvas &canvas) {
                        check(libliui_core_canvas_fill_rect(
                                  &canvas,
                                  libliui_rect{0.0f, 0.0f,
                                               static_cast<float>(kWidth),
                                               static_cast<float>(kHeight)},
                                  libliui_color{0.0f, 0.0f, 0.0f, 1.0f},
                                  0.0f) == LIBLIUI_RESULT_OK,
                              "synthetic text background clears");
                        check(canvas.painter->text(12.0f, 96.0f, "A",
                                                   style) > 0.0f,
                              "synthetic glyph draws");
                    });
                };
            const GlyphStats plain =
                glyph_stats(render_glyph_style(base_style));
            const GlyphStats bold =
                glyph_stats(render_glyph_style(bold_style));
            const GlyphStats italic =
                glyph_stats(render_glyph_style(italic_style));
            check(plain.pixels > 40, "regular glyph renders ink");
            check(bold.pixels >= plain.pixels + plain.pixels / 10,
                  "synthetic bold increases the ink coverage");
            check(bold.max_x >= plain.max_x,
                  "synthetic bold does not shrink the glyph bounds");
            check(italic.pixels > 40 &&
                      italic.centroid_x > plain.centroid_x + 1.0,
                  "synthetic italic shears the glyph to the right");
        }

        libliui_core_path *rect = make_rect(16.0f, 16.0f, 96.0f, 96.0f);
        check(rect != nullptr, "path creation succeeds");

        libliui_core_path *clip_triangle = nullptr;
        check(libliui_core_path_create(&clip_triangle) == LIBLIUI_RESULT_OK &&
                  clip_triangle != nullptr &&
                  libliui_core_path_move_to(clip_triangle, 20.0f, 20.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(clip_triangle, 100.0f, 20.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(clip_triangle, 60.0f, 100.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_close(clip_triangle) == LIBLIUI_RESULT_OK,
              "clip triangle path can be constructed");
        const auto clip_image = render([&](libliui_core_canvas &canvas) {
            check(libliui_core_canvas_fill_rect(
                      &canvas, libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                      libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                      LIBLIUI_RESULT_OK,
                  "clip background fill succeeds");
            check(libliui_core_canvas_push_clip_path(&canvas, clip_triangle) ==
                      LIBLIUI_RESULT_OK,
                  "path clip can be pushed");
            libliui_core_path *inner_clip = make_rect(40.0f, 20.0f, 40.0f, 60.0f);
            check(inner_clip != nullptr &&
                      libliui_core_canvas_push_clip_path(&canvas, inner_clip) ==
                          LIBLIUI_RESULT_OK,
                  "nested path clip can be pushed");
            check(libliui_core_canvas_fill_rect(
                      &canvas, libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                      libliui_color{0.0f, 0.0f, 1.0f, 1.0f}, 0.0f) ==
                      LIBLIUI_RESULT_OK,
                  "clipped legacy fill succeeds");
            check(libliui_core_canvas_pop_clip_path(&canvas) ==
                      LIBLIUI_RESULT_OK,
                  "inner path clip can be popped");
            check(libliui_core_canvas_pop_clip_path(&canvas) ==
                      LIBLIUI_RESULT_OK,
                  "outer path clip can be popped");
            if (inner_clip != nullptr) {
                libliui_core_path_destroy(inner_clip);
            }
        });
        const auto legacy_clip_image =
            render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_save(&canvas) == LIBLIUI_RESULT_OK,
                      "legacy clip save succeeds");
                check(libliui_core_canvas_translate(&canvas, 64.0f, 64.0f) ==
                              LIBLIUI_RESULT_OK &&
                          libliui_core_canvas_rotate(
                              &canvas, 0.78539816339f) == LIBLIUI_RESULT_OK,
                      "legacy clip transform succeeds");
                check(libliui_core_canvas_push_clip(
                          &canvas,
                          libliui_rect{-20.0f, -20.0f, 40.0f, 40.0f}) ==
                          LIBLIUI_RESULT_OK,
                      "legacy transformed clip pushes");
                check(libliui_core_canvas_fill_rect(
                          &canvas,
                          libliui_rect{-100.0f, -100.0f, 200.0f, 200.0f},
                          libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                          LIBLIUI_RESULT_OK,
                      "legacy clip fill succeeds");
                check(libliui_core_canvas_pop_clip(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "legacy transformed clip pops");
                check(libliui_core_canvas_restore(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "legacy clip restore succeeds");
            });
        const auto legacy_clip_center = pixel_at(legacy_clip_image, 64, 64);
        const auto legacy_clip_tip = pixel_at(legacy_clip_image, 64, 89);
        const auto legacy_clip_outside =
            pixel_at(legacy_clip_image, 89, 89);
        check(near(legacy_clip_center.r, 255) &&
                  near(legacy_clip_tip.r, 255) &&
                  legacy_clip_tip.a >= 250 &&
                  legacy_clip_outside.r < 40 &&
                  legacy_clip_outside.a < 40,
              "legacy push_clip follows Canvas state transform");

        const auto legacy_transform_image =
            render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_save(&canvas) == LIBLIUI_RESULT_OK,
                      "legacy transform save succeeds");
                check(libliui_core_canvas_translate(&canvas, 64.0f, 64.0f) ==
                          LIBLIUI_RESULT_OK,
                      "legacy transform translate succeeds");
                check(libliui_core_canvas_rotate(&canvas, 0.78539816339f) ==
                          LIBLIUI_RESULT_OK,
                      "legacy transform rotate succeeds");
                check(libliui_core_canvas_fill_rect(
                          &canvas,
                          libliui_rect{-20.0f, -20.0f, 40.0f, 40.0f},
                          libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                          LIBLIUI_RESULT_OK,
                      "legacy transformed fill succeeds");
                check(libliui_core_canvas_restore(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "legacy transform restore succeeds");
            });
        const auto legacy_center = pixel_at(legacy_transform_image, 64, 64);
        const auto legacy_tip = pixel_at(legacy_transform_image, 64, 89);
        const auto legacy_outside =
            pixel_at(legacy_transform_image, 89, 89);
        check(near(legacy_center.r, 255) && near(legacy_center.g, 0) &&
                  near(legacy_tip.r, 255) && legacy_tip.a >= 250 &&
                  legacy_outside.r < 40 &&
                  legacy_outside.a < 40,
              "legacy fill_rect follows Canvas state transform");

        const auto clip_inside = pixel_at(clip_image, 60, 50);
        const auto clip_outer_only = pixel_at(clip_image, 25, 30);
        const auto clip_outside = pixel_at(clip_image, 110, 110);
        check(near(clip_inside.b, 255) && near(clip_inside.r, 0) &&
                  clip_inside.a >= 250,
              "nested path clips intersect inside both paths");
        check(near(clip_outer_only.r, 255) && near(clip_outer_only.b, 0) &&
                  clip_outer_only.a >= 250,
              "nested path clip keeps outer-only pixels");
        check(near(clip_outside.r, 255) && near(clip_outside.b, 0) &&
                  clip_outside.a >= 250,
              "path clip removes drawing outside the path");
        libliui_core_layer *clip_outer = nullptr;
        check(libliui_core_layer_create(&helper, &clip_outer) ==
                      LIBLIUI_RESULT_OK &&
                  clip_outer != nullptr,
              "path clip outer layer can be created");
        if (clip_outer != nullptr) {
            const auto clipped_layer_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_begin_layer(&canvas, clip_outer) ==
                              LIBLIUI_RESULT_OK,
                          "path clip outer layer can begin");
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                              libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                              LIBLIUI_RESULT_OK,
                          "path clip outer background succeeds");
                    check(libliui_core_canvas_push_clip_path(
                              &canvas, clip_triangle) == LIBLIUI_RESULT_OK,
                          "path clip can be pushed inside a layer");
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                              libliui_color{0.0f, 0.0f, 1.0f, 1.0f}, 0.0f) ==
                              LIBLIUI_RESULT_OK,
                          "path clip inside a layer fills");
                    check(libliui_core_canvas_pop_clip_path(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "path clip inside a layer pops");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "path clip outer layer can end");
                });
            const auto clipped_layer_inside =
                pixel_at(clipped_layer_image, 60, 40);
            const auto clipped_layer_outside =
                pixel_at(clipped_layer_image, 110, 110);
            check(near(clipped_layer_inside.b, 255) &&
                      near(clipped_layer_inside.r, 0) &&
                      clipped_layer_inside.a >= 250 &&
                      near(clipped_layer_outside.r, 255) &&
                      near(clipped_layer_outside.b, 0) &&
                      clipped_layer_outside.a >= 250,
                  "path clip inside a layer keeps its shape and background");
            libliui_core_layer_destroy(clip_outer);
        }
        libliui_core_path_destroy(clip_triangle);

        const auto additive_paint = [&] {
            auto paint = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
            paint.flags = LIBLIUI_CORE_PAINT_BLEND_ADD;
            return paint;
        }();
        const auto additive_paint_image =
            render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_fill_rect(
                          &canvas,
                          libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                          libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                          LIBLIUI_RESULT_OK,
                      "paint blend background succeeds");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &additive_paint) ==
                          LIBLIUI_RESULT_OK,
                      "paint blend fill succeeds");
            });
        const auto additive_paint_pixel =
            pixel_at(additive_paint_image, 64, 64);
        check(near(additive_paint_pixel.r, 255) &&
                  near(additive_paint_pixel.g, 0) &&
                  near(additive_paint_pixel.b, 255) &&
                  additive_paint_pixel.a >= 250,
              "paint blend additive composites with destination");

        const auto composite_paint = [&](std::uint32_t mode) {
            auto paint = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
            paint.flags =
                (mode & 3u) |
                ((mode & 4u) ? LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH : 0u) |
                ((mode & 8u) ? LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2 : 0u);
            return paint;
        };
        const auto composite_paint_image = [&](std::uint32_t mode,
                                               bool red_background) {
            const auto paint = composite_paint(mode);
            return render([&](libliui_core_canvas &canvas) {
                if (red_background) {
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                              libliui_color{1.0f, 0.0f, 0.0f, 1.0f},
                              0.0f) == LIBLIUI_RESULT_OK,
                          "composite paint background succeeds");
                }
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                      "composite paint fill succeeds");
            });
        };
        const auto destination_over_pixel = pixel_at(
            composite_paint_image(
                LIBLIUI_CORE_PAINT_BLEND_DESTINATION_OVER, true),
            64, 64);
        check(destination_over_pixel.a >= 250 &&
                  near(destination_over_pixel.r, 255) &&
                  destination_over_pixel.g < 20 &&
                  destination_over_pixel.b < 20,
              "destination-over paints behind the destination");
        const auto destination_out_pixel = pixel_at(
            composite_paint_image(
                LIBLIUI_CORE_PAINT_BLEND_DESTINATION_OUT, true),
            64, 64);
        check(destination_out_pixel.a < 20 &&
                  destination_out_pixel.r < 20 &&
                  destination_out_pixel.g < 20 &&
                  destination_out_pixel.b < 20,
              "destination-out clears destination alpha");
        const auto source_atop_pixel = pixel_at(
            composite_paint_image(LIBLIUI_CORE_PAINT_BLEND_SOURCE_ATOP,
                                  false),
            64, 64);
        check(source_atop_pixel.a < 20,
              "source-atop paints only where destination exists");
        const auto source_atop_over_pixel = pixel_at(
            composite_paint_image(LIBLIUI_CORE_PAINT_BLEND_SOURCE_ATOP,
                                  true),
            64, 64);
        check(source_atop_over_pixel.a >= 250 &&
                  near(source_atop_over_pixel.b, 255) &&
                  source_atop_over_pixel.r < 20,
              "source-atop paints source over opaque destination");
        const auto xor_pixel = pixel_at(
            composite_paint_image(LIBLIUI_CORE_PAINT_BLEND_XOR, false),
            64, 64);
        check(xor_pixel.a >= 250 && near(xor_pixel.b, 255) &&
                  xor_pixel.r < 20,
              "xor paints source outside destination");
        const auto xor_over_pixel = pixel_at(
            composite_paint_image(LIBLIUI_CORE_PAINT_BLEND_XOR, true),
            64, 64);
        check(xor_over_pixel.a < 20,
              "xor clears overlapping opaque source and destination");

        const auto check_paint_blend =
            [&](std::uint32_t mode, libliui_color background,
                int expected_r, int expected_g, int expected_b,
                int expected_a, const char *description) {
                const auto paint = composite_paint(mode);
                const auto image = render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                              background, 0.0f) == LIBLIUI_RESULT_OK,
                          "full-canvas Paint blend background succeeds");
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &paint) ==
                              LIBLIUI_RESULT_OK,
                          "full-canvas Paint blend fill succeeds");
                });
                const auto center = pixel_at(image, 64, 64);
                const auto corner = pixel_at(image, 4, 4);
                check(near(center.r, expected_r) &&
                          near(center.g, expected_g) &&
                          near(center.b, expected_b) &&
                          near(center.a, expected_a) &&
                          corner.a < 20,
                      description);
            };
        const libliui_color paint_blend_background{1.0f, 0.0f, 0.0f,
                                                   0.75f};
        check_paint_blend(LIBLIUI_CORE_PAINT_BLEND_SOURCE_IN,
                          paint_blend_background, 0, 0, 191, 191,
                          "Paint source-in clears outside and scales by destination alpha");
        check_paint_blend(LIBLIUI_CORE_PAINT_BLEND_SOURCE_OUT,
                          paint_blend_background, 0, 0, 64, 64,
                          "Paint source-out keeps source outside destination alpha");
        check_paint_blend(LIBLIUI_CORE_PAINT_BLEND_DESTINATION_IN,
                          paint_blend_background, 191, 0, 0, 191,
                          "Paint destination-in keeps destination under source alpha");
        check_paint_blend(LIBLIUI_CORE_PAINT_BLEND_DESTINATION_ATOP,
                          paint_blend_background, 225, 0, 137, 255,
                          "Paint destination-atop combines source and destination");
        check_paint_blend(LIBLIUI_CORE_PAINT_BLEND_COPY,
                          paint_blend_background, 0, 0, 255, 255,
                          "Paint copy replaces the full canvas region");
        auto invalid_composite_paint = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
        invalid_composite_paint.flags =
            1u | LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH |
            LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2;
        check(libliui_core_canvas_fill_path_paint(
                  &helper, rect, &invalid_composite_paint) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "Paint rejects unknown blend values above copy");

        const auto blur_paint = [&] {
            auto paint = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
            paint.flags =
                static_cast<std::uint32_t>(
                    LIBLIUI_CORE_PAINT_FILTER_BLUR) << 2;
            paint.filter_radius = 6.0f;
            return paint;
        }();
        const auto blur_paint_image = render([&](libliui_core_canvas &canvas) {
            check(libliui_core_canvas_fill_rect(
                      &canvas, libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                      libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                      LIBLIUI_RESULT_OK,
                  "paint filter background succeeds");
            check(libliui_core_canvas_fill_path_paint(
                      &canvas, rect, &blur_paint) == LIBLIUI_RESULT_OK,
                  "paint blur filter fill succeeds");
        });
        const auto blur_center = pixel_at(blur_paint_image, 64, 64);
        const auto blur_edge = pixel_at(blur_paint_image, 12, 64);
        check(near(blur_center.b, 255) && blur_center.r < 20 &&
                  blur_edge.b > 10,
              "paint blur filter spreads the painted result");
        const auto color_matrix_paint = [&] {
            auto paint = solid_paint(1.0f, 1.0f, 1.0f, 1.0f);
            paint.flags =
                static_cast<std::uint32_t>(
                    LIBLIUI_CORE_PAINT_FILTER_COLOR_MATRIX) << 2;
            const float matrix[20] = {
                0.5f, 0.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.5f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.5f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
            for (std::size_t i = 0; i < 20; ++i) {
                paint.color_matrix[i] = matrix[i];
            }
            return paint;
        }();
        const auto color_matrix_image =
            render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &color_matrix_paint) ==
                          LIBLIUI_RESULT_OK,
                      "paint color-matrix filter fill succeeds");
            });
        const auto color_matrix_pixel =
            pixel_at(color_matrix_image, 64, 64);
        check(near(color_matrix_pixel.r, 188, 2) &&
                  near(color_matrix_pixel.g, 188, 2) &&
                  near(color_matrix_pixel.b, 188, 2) &&
                  color_matrix_pixel.a >= 250,
              "paint color-matrix filter scales working-space color");

        const auto shadow_paint = [&] {
            auto paint = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
            paint.flags =
                static_cast<std::uint32_t>(
                    LIBLIUI_CORE_PAINT_FILTER_SHADOW) << 2;
            paint.shadow.struct_size = sizeof(paint.shadow);
            paint.shadow.color = libliui_color{1.0f, 0.0f, 0.0f, 1.0f};
            paint.shadow.offset_x = 8.0f;
            paint.shadow.offset_y = 0.0f;
            paint.shadow.blur = 2.0f;
            return paint;
        }();
        const auto shadow_image = render([&](libliui_core_canvas &canvas) {
            check(libliui_core_canvas_fill_path_paint(
                      &canvas, rect, &shadow_paint) ==
                      LIBLIUI_RESULT_OK,
                  "paint shadow filter fill succeeds");
        });
        const auto shadow_center = pixel_at(shadow_image, 64, 64);
        const auto shadow_right = pixel_at(shadow_image, 116, 64);
        check(near(shadow_center.b, 255) && shadow_center.r < 20 &&
                  shadow_right.r > 120 && shadow_right.b < 180,
              "paint shadow draws a colored offset copy behind the content");

        const auto glow_paint = [&] {
            auto paint = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
            paint.flags =
                static_cast<std::uint32_t>(
                    LIBLIUI_CORE_PAINT_FILTER_GLOW) << 2;
            paint.shadow.struct_size = sizeof(paint.shadow);
            paint.shadow.color = libliui_color{1.0f, 0.0f, 0.0f, 1.0f};
            paint.shadow.offset_x = 8.0f;
            paint.shadow.offset_y = 0.0f;
            paint.shadow.blur = 6.0f;
            return paint;
        }();
        const auto glow_image = render([&](libliui_core_canvas &canvas) {
            check(libliui_core_canvas_fill_path_paint(
                      &canvas, rect, &glow_paint) ==
                      LIBLIUI_RESULT_OK,
                  "paint glow filter fill succeeds");
        });
        const auto glow_center = pixel_at(glow_image, 64, 64);
        const auto glow_edge = pixel_at(glow_image, 12, 64);
        check(near(glow_center.b, 255) && glow_center.r < 20 &&
                  glow_edge.r > 20,
              "paint glow blends a blurred colored halo behind the content");

        libliui_core_stroke_style blur_style{};
        blur_style.struct_size = sizeof(blur_style);
        blur_style.width = 8.0f;
        blur_style.cap = LIBLIUI_CORE_STROKE_CAP_ROUND;
        blur_style.join = LIBLIUI_CORE_STROKE_JOIN_ROUND;
        blur_style.miter_limit = 4.0f;
        const auto blur_stroke_image =
            render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_fill_rect(
                          &canvas,
                          libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                          libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                          LIBLIUI_RESULT_OK,
                      "paint filter stroke background succeeds");
                check(libliui_core_canvas_stroke_path_paint(
                          &canvas, rect, &blur_paint, &blur_style) ==
                          LIBLIUI_RESULT_OK,
                      "paint blur filter stroke succeeds");
            });
        const auto blur_stroke_edge = pixel_at(blur_stroke_image, 16, 64);
        const auto blur_stroke_inside = pixel_at(blur_stroke_image, 64, 64);
        check(blur_stroke_edge.b > 10 && blur_stroke_inside.b < 20 &&
                  near(blur_stroke_inside.r, 255),
              "paint blur filter spreads the stroked result");

        const auto solid = solid_paint(0.25f, 0.5f, 0.75f, 1.0f);
        const auto solid_image = render([&](libliui_core_canvas &canvas) {
            check(libliui_core_canvas_fill_path_paint(&canvas, rect, &solid) ==
                      LIBLIUI_RESULT_OK,
                  "solid paint fill succeeds");
        });
        const auto solid_pixel = pixel_at(solid_image, 64, 64);
        check(near(solid_pixel.r, 64) && near(solid_pixel.g, 128) &&
                  near(solid_pixel.b, 191) && solid_pixel.a >= 250,
              "solid paint produces the expected RGB");

        libliui_core_path *triangle = nullptr;
        check(libliui_core_path_create(&triangle) == LIBLIUI_RESULT_OK &&
                  triangle != nullptr &&
                  libliui_core_path_move_to(triangle, 20.0f, 20.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(triangle, 100.0f, 20.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(triangle, 60.0f, 100.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_close(triangle) == LIBLIUI_RESULT_OK,
              "triangle path can be constructed");
        const auto triangle_image = render([&](libliui_core_canvas &canvas) {
            check(libliui_core_canvas_fill_path_paint(&canvas, triangle, &solid) ==
                      LIBLIUI_RESULT_OK,
                  "triangle fill succeeds");
        });
        const auto triangle_inside = pixel_at(triangle_image, 60, 40);
        const auto triangle_outside = pixel_at(triangle_image, 80, 90);
        check(triangle_inside.a >= 250,
              "triangle mask fills the interior");
        check(triangle_outside.r == 0 && triangle_outside.g == 0 &&
                  triangle_outside.b == 0 && triangle_outside.a == 0,
              "triangle mask does not tint its bounding box");
        libliui_core_path_destroy(triangle);

        libliui_core_path *holed = nullptr;
        check(libliui_core_path_create(&holed) == LIBLIUI_RESULT_OK &&
                  holed != nullptr &&
                  libliui_core_path_move_to(holed, 20.0f, 20.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(holed, 100.0f, 20.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(holed, 100.0f, 100.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(holed, 20.0f, 100.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_close(holed) == LIBLIUI_RESULT_OK &&
                  libliui_core_path_move_to(holed, 40.0f, 40.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(holed, 40.0f, 80.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(holed, 80.0f, 80.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(holed, 80.0f, 40.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_close(holed) == LIBLIUI_RESULT_OK,
              "two opposite-winding contours can be constructed");
        if (holed != nullptr) {
            const auto holed_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, holed, &solid) == LIBLIUI_RESULT_OK,
                      "two-contour stencil fill succeeds");
            });
            const auto hole = pixel_at(holed_image, 60, 60);
            const auto ring = pixel_at(holed_image, 30, 60);
            check(ring.a >= 250 && hole.a == 0,
                  "GPU stencil nonzero fill keeps an opposite-winding hole");
            check(libliui_core_path_set_fill_rule(
                      holed, LIBLIUI_CORE_PATH_FILL_EVEN_ODD) ==
                      LIBLIUI_RESULT_OK,
                  "holed path can switch to even-odd");
            const auto evenodd_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, holed, &solid) == LIBLIUI_RESULT_OK,
                          "even-odd stencil fill succeeds");
                });
            const auto evenodd_hole = pixel_at(evenodd_image, 60, 60);
            const auto evenodd_ring = pixel_at(evenodd_image, 30, 60);
            check(evenodd_ring.a >= 250 && evenodd_hole.a == 0,
                  "GPU stencil even-odd fill keeps the hole");
            libliui_core_path_destroy(holed);
        }

        libliui_core_path *dashed_line = nullptr;
        check(libliui_core_path_create(&dashed_line) == LIBLIUI_RESULT_OK &&
                  dashed_line != nullptr &&
                  libliui_core_path_move_to(dashed_line, 16.0f, 64.0f) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_core_path_line_to(dashed_line, 112.0f, 64.0f) ==
                      LIBLIUI_RESULT_OK,
              "dashed line path can be constructed");
        if (dashed_line != nullptr) {
            const float dash_values[] = {16.0f, 16.0f};
            libliui_core_stroke_style dash_style{};
            dash_style.struct_size = sizeof(dash_style);
            dash_style.width = 6.0f;
            dash_style.cap = LIBLIUI_CORE_STROKE_CAP_BUTT;
            dash_style.join = LIBLIUI_CORE_STROKE_JOIN_BEVEL;
            dash_style.miter_limit = 4.0f;
            dash_style.dashes = dash_values;
            dash_style.dash_count = 2;
            dash_style.dash_offset = 0.0f;
            const auto dashed_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_stroke_path_style(
                          &canvas, dashed_line,
                          libliui_color{1.0f, 1.0f, 1.0f, 1.0f},
                          &dash_style) == LIBLIUI_RESULT_OK,
                      "dashed stroke succeeds");
                libliui_core_stroke_style invalid = dash_style;
                invalid.dash_count = 1;
                invalid.dashes = nullptr;
                check(libliui_core_canvas_stroke_path_style(
                          &canvas, dashed_line,
                          libliui_color{1.0f, 1.0f, 1.0f, 1.0f},
                          &invalid) == LIBLIUI_RESULT_INVALID_ARGUMENT,
                      "dashed stroke rejects a missing dash array");
            });
            check(pixel_at(dashed_image, 24, 64).a >= 250 &&
                      pixel_at(dashed_image, 40, 64).a == 0 &&
                      pixel_at(dashed_image, 56, 64).a >= 250,
                  "public dashed stroke alternates painted segments and gaps");
            libliui_core_stroke_style legacy_style = dash_style;
            legacy_style.struct_size =
                sizeof(std::uint32_t) + sizeof(float) +
                sizeof(std::uint32_t) + sizeof(std::uint32_t) +
                sizeof(float);
            const auto legacy_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_stroke_path_style(
                          &canvas, dashed_line,
                          libliui_color{1.0f, 1.0f, 1.0f, 1.0f},
                          &legacy_style) == LIBLIUI_RESULT_OK,
                      "legacy stroke style size remains valid");
            });
            check(pixel_at(legacy_image, 40, 64).a >= 250,
                  "legacy stroke style keeps the solid-stroke behavior");
            libliui_core_path_destroy(dashed_line);
        }

        const auto linear = linear_paint(1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                                         1.0f, 1.0f, 16.0f, 64.0f, 112.0f,
                                         64.0f);
        const auto linear_image = render([&](libliui_core_canvas &canvas) {
            check(libliui_core_canvas_fill_path_paint(&canvas, rect, &linear) ==
                      LIBLIUI_RESULT_OK,
                  "linear paint fill succeeds");
        });
        const auto left = pixel_at(linear_image, 32, 64);
        const auto right = pixel_at(linear_image, 96, 64);
        check(left.r > left.b + 40 && right.b > right.r + 40,
              "linear gradient runs from red to blue");
        check(left.a >= 250 && right.a >= 250,
              "linear gradient fill is opaque");

        const auto radial = radial_paint(1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                                         1.0f, 1.0f, 64.0f, 64.0f, 24.0f);
        const auto radial_image = render([&](libliui_core_canvas &canvas) {
            check(libliui_core_canvas_fill_path_paint(&canvas, rect, &radial) ==
                      LIBLIUI_RESULT_OK,
                  "radial paint fill succeeds");
        });
        const auto radial_center = pixel_at(radial_image, 64, 64);
        const auto radial_edge = pixel_at(radial_image, 64, 92);
        check(radial_center.r > 220 && radial_center.g > 220 &&
                  radial_center.b < 80,
              "radial center is yellow");
        check(radial_edge.b > radial_edge.r + 40,
              "radial edge is blue");

        libliui_core_gradient *linear_stops = nullptr;
        const auto multi_linear_image =
            render([&](libliui_core_canvas &canvas) {
                linear_stops = make_rgb_gradient(&canvas);
                check(linear_stops != nullptr,
                      "multi-stop gradient can be created");
                if (linear_stops == nullptr) {
                    return;
                }
                libliui_core_paint paint{};
                paint.struct_size = sizeof(paint);
                paint.kind = LIBLIUI_CORE_PAINT_LINEAR_GRADIENT;
                paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.color2 = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.x0 = 16.0f;
                paint.y0 = 64.0f;
                paint.x1 = 112.0f;
                paint.y1 = 64.0f;
                paint.gradient_object = linear_stops;
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                      "multi-stop linear gradient fill succeeds");
            });
        if (linear_stops != nullptr) {
            const auto gradient_left = pixel_at(multi_linear_image, 24, 64);
            const auto gradient_mid = pixel_at(multi_linear_image, 64, 64);
            const auto gradient_right = pixel_at(multi_linear_image, 104, 64);
            check(gradient_left.r > 180 && gradient_left.b < 20 &&
                      gradient_mid.g > 220 && gradient_mid.r < 20 &&
                      gradient_mid.b < 60 && gradient_right.b > 220 &&
                      gradient_right.r < 20,
                  "multi-stop linear gradient follows its stop offsets");
            const auto alpha_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_set_alpha(&canvas, 0.5f) ==
                          LIBLIUI_RESULT_OK,
                      "canvas alpha can be set for a gradient");
                libliui_core_paint paint{};
                paint.struct_size = sizeof(paint);
                paint.kind = LIBLIUI_CORE_PAINT_LINEAR_GRADIENT;
                paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.color2 = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.x0 = 16.0f;
                paint.y0 = 64.0f;
                paint.x1 = 112.0f;
                paint.y1 = 64.0f;
                paint.gradient_object = linear_stops;
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                      "gradient fill with canvas alpha succeeds");
            });
            check(near(pixel_at(alpha_image, 64, 64).a, 128, 8),
                  "gradient respects canvas global alpha");
            libliui_core_gradient_destroy(linear_stops);
        }

        const auto transient_gradient_image =
            render([&](libliui_core_canvas &canvas) {
                libliui_core_gradient *transient =
                    make_rgb_gradient(&canvas);
                check(transient != nullptr,
                      "transient gradient can be created");
                if (transient == nullptr) {
                    return;
                }
                libliui_core_paint paint{};
                paint.struct_size = sizeof(paint);
                paint.kind = LIBLIUI_CORE_PAINT_LINEAR_GRADIENT;
                paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.color2 = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.x0 = 16.0f;
                paint.y0 = 64.0f;
                paint.x1 = 112.0f;
                paint.y1 = 64.0f;
                paint.gradient_object = transient;
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                      "transient gradient fill succeeds");
                // Destroyed before render_offscreen submits the recorded draw.
                libliui_core_gradient_destroy(transient);
            });
        check(pixel_at(transient_gradient_image, 24, 64).r > 180 &&
                  pixel_at(transient_gradient_image, 64, 64).g > 220 &&
                  pixel_at(transient_gradient_image, 104, 64).b > 220,
              "transient gradient survives until the frame boundary");

        libliui_core_gradient *radial_stops = nullptr;
        const auto multi_radial_image =
            render([&](libliui_core_canvas &canvas) {
                radial_stops = make_rgb_gradient(&canvas);
                check(radial_stops != nullptr,
                      "multi-stop radial gradient can be created");
                if (radial_stops == nullptr) {
                    return;
                }
                libliui_core_paint paint{};
                paint.struct_size = sizeof(paint);
                paint.kind = LIBLIUI_CORE_PAINT_RADIAL_GRADIENT;
                paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.color2 = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.x0 = 64.0f;
                paint.y0 = 64.0f;
                paint.radius = 48.0f;
                paint.gradient_object = radial_stops;
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                      "multi-stop radial gradient fill succeeds");
            });
        if (radial_stops != nullptr) {
            const auto gradient_center =
                pixel_at(multi_radial_image, 64, 64);
            const auto gradient_mid =
                pixel_at(multi_radial_image, 88, 64);
            const auto gradient_outer =
                pixel_at(multi_radial_image, 108, 64);
            check(gradient_center.r > 220 && gradient_center.g < 80 &&
                      gradient_mid.g > 220 && gradient_mid.r < 20 &&
                      gradient_mid.b < 80 && gradient_outer.b > 220 &&
                      gradient_outer.r < 20,
                  "multi-stop radial gradient follows its stop offsets");
            libliui_core_gradient_destroy(radial_stops);
        }

        libliui_core_gradient *conic_stops = nullptr;
        const auto conic_image = render([&](libliui_core_canvas &canvas) {
            conic_stops = make_conic_gradient(&canvas);
            check(conic_stops != nullptr,
                  "multi-stop conic gradient can be created");
            if (conic_stops == nullptr) {
                return;
            }
            libliui_core_paint paint{};
            paint.struct_size = sizeof(paint);
            paint.kind = LIBLIUI_CORE_PAINT_CONIC_GRADIENT;
            paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            paint.color2 = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            paint.x0 = 64.0f;
            paint.y0 = 64.0f;
            paint.start_angle = 0.0f;
            paint.gradient_object = conic_stops;
            check(libliui_core_canvas_fill_path_paint(
                      &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                  "multi-stop conic gradient fill succeeds");
        });
        if (conic_stops != nullptr) {
            const auto conic_right = pixel_at(conic_image, 88, 64);
            const auto conic_bottom = pixel_at(conic_image, 64, 88);
            const auto conic_left = pixel_at(conic_image, 40, 64);
            const auto conic_top = pixel_at(conic_image, 64, 40);
            check(conic_right.r > 220 && conic_right.g < 80 &&
                      conic_right.b < 80,
                  "conic 0 radians points to +x");
            check(conic_bottom.g > 200 && conic_bottom.r < 100 &&
                      conic_bottom.b < 100,
                  "conic pi/2 points to +y");
            check(conic_left.b > 200 && conic_left.r < 80 &&
                      conic_left.g < 120,
                  "conic pi points to -x");
            check(conic_top.r > 200 && conic_top.g > 200 &&
                      conic_top.b < 80,
                  "conic 3pi/2 points to -y");
            libliui_core_gradient_destroy(conic_stops);
        }

        {
            const auto two_color_conic = render(
                [&](libliui_core_canvas &canvas) {
                    libliui_core_paint paint{};
                    paint.struct_size = sizeof(paint);
                    paint.kind = LIBLIUI_CORE_PAINT_CONIC_GRADIENT;
                    paint.color = libliui_color{1.0f, 0.0f, 0.0f, 1.0f};
                    paint.color2 = libliui_color{0.0f, 0.0f, 1.0f, 1.0f};
                    paint.x0 = 64.0f;
                    paint.y0 = 64.0f;
                    paint.start_angle = 1.57079632679f;
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                          "two-color conic gradient fill succeeds");
                });
            const auto conic_down = pixel_at(two_color_conic, 60, 88);
            const auto conic_right = pixel_at(two_color_conic, 88, 64);
            check(conic_down.r > 200 && conic_down.b < 80,
                  "conic start_angle rotates the gradient");
            check(conic_right.b > 200 && conic_right.r < 160,
                  "two-color conic gradient interpolates between colors");
        }

        {
            libliui_core_gradient *srgb_stops = make_rgb_gradient(&helper);
            check(srgb_stops != nullptr,
                  "gradient for non-working path can be created");
            if (srgb_stops != nullptr) {
                std::vector<libliui::gfx::Prim> prims;
                painter.capture(prims, 1.0f,
                                [&](libliui::ui::Painter &p) {
                    libliui_core_canvas canvas{};
                    canvas.painter = &p;
                    canvas.renderer = &renderer;
                    canvas.path_masks = &masks;
                    canvas.width = static_cast<float>(kWidth);
                    canvas.height = static_cast<float>(kHeight);
                    canvas.scale = 1.0f;
                    canvas.active = true;
                    libliui_core_paint paint{};
                    paint.struct_size = sizeof(paint);
                    paint.kind = LIBLIUI_CORE_PAINT_LINEAR_GRADIENT;
                    paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                    paint.color2 = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                    paint.x0 = 16.0f;
                    paint.y0 = 64.0f;
                    paint.x1 = 112.0f;
                    paint.y1 = 64.0f;
                    paint.gradient_object = srgb_stops;
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                          "sRGB-path gradient fill succeeds");
                });
                const auto pixels = renderer.render_offscreen_color(
                    kWidth, kHeight, prims,
                    libliui::gfx::OutputColorSpace::srgb, false);
                const std::size_t index =
                    (static_cast<std::size_t>(64) * kWidth + 64) * 4u;
                check(pixels.size() > index + 2 &&
                          pixels[index + 1] > 0.8f &&
                          pixels[index] < 0.1f &&
                          pixels[index + 2] < 0.2f,
                      "multi-stop gradient LUT supports the non-working path");
                libliui_core_gradient_destroy(srgb_stops);
            }
        }

        {
            const libliui_core_gradient_stop one_stop[] = {
                {0.0f, libliui_color{1.0f, 0.0f, 0.0f, 1.0f}}};
            libliui_core_gradient_desc invalid{};
            invalid.struct_size = sizeof(invalid);
            invalid.stops = one_stop;
            invalid.stop_count = 1;
            libliui_core_gradient *gradient = nullptr;
            check(libliui_core_gradient_create(&helper, &invalid,
                                               &gradient) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT &&
                      gradient == nullptr,
                  "multi-stop gradient requires at least two stops");
        }

        {
            const libliui_core_gradient_stop outside[] = {
                {-0.1f, libliui_color{1.0f, 0.0f, 0.0f, 1.0f}},
                {1.1f, libliui_color{0.0f, 0.0f, 1.0f, 1.0f}}};
            libliui_core_gradient_desc invalid{};
            invalid.struct_size = sizeof(invalid);
            invalid.stops = outside;
            invalid.stop_count = 2;
            libliui_core_gradient *gradient = nullptr;
            check(libliui_core_gradient_create(&helper, &invalid,
                                               &gradient) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT &&
                      gradient == nullptr,
                  "multi-stop gradient offsets must be in [0, 1]");
        }

        libliui_core_texture *image_texture = nullptr;
        const std::vector<std::uint8_t> image_pixels{
            255, 0, 0, 255, 255, 0, 0, 255,
            255, 0, 0, 255, 255, 0, 0, 255};
        const libliui_result texture_result =
            libliui_core_canvas_create_texture(&helper, 2, 2,
                                                image_pixels.data(), 0,
                                                &image_texture);
        check(texture_result == LIBLIUI_RESULT_OK && image_texture != nullptr,
              "image texture can be created");
        if (image_texture != nullptr) {
            libliui_core_paint image_paint{};
            image_paint.struct_size =
                offsetof(libliui_core_paint, image_object);
            image_paint.kind = LIBLIUI_CORE_PAINT_IMAGE;
            image_paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            image_paint.image = image_texture;
            image_paint.x0 = 16.0f;
            image_paint.y0 = 16.0f;
            image_paint.x1 = 112.0f;
            image_paint.y1 = 112.0f;
            const auto image_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &image_paint) ==
                              LIBLIUI_RESULT_OK,
                          "image paint fill succeeds");
                });
            const auto image_pixel = pixel_at(image_image, 64, 64);
            check(image_pixel.r >= 240 && image_pixel.g < 20 &&
                      image_pixel.b < 20 && image_pixel.a >= 240,
                  "image paint samples the red texture");
            const auto legacy_texture_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_save(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "legacy texture save succeeds");
                    check(libliui_core_canvas_translate(&canvas, 64.0f,
                                                        64.0f) ==
                              LIBLIUI_RESULT_OK &&
                              libliui_core_canvas_scale(&canvas, 2.0f,
                                                        2.0f) ==
                                  LIBLIUI_RESULT_OK,
                          "legacy texture transform succeeds");
                    check(libliui_core_canvas_draw_texture(
                              &canvas, image_texture,
                              libliui_rect{0.0f, 0.0f, 8.0f, 8.0f},
                              libliui_color{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                              0.0f) == LIBLIUI_RESULT_OK,
                          "legacy transformed texture draw succeeds");
                    check(libliui_core_canvas_restore(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "legacy texture restore succeeds");
                });
            const auto legacy_texture_inside =
                pixel_at(legacy_texture_image, 70, 70);
            const auto legacy_texture_outside =
                pixel_at(legacy_texture_image, 60, 60);
            check(near(legacy_texture_inside.r, 255) &&
                      legacy_texture_inside.a >= 250 &&
                      legacy_texture_outside.r < 40,
                  "legacy draw_texture follows Canvas state transform");
            libliui_core_texture_destroy(image_texture);
        }

        const auto transient_image_image =
            render([&](libliui_core_canvas &canvas) {
                libliui_core_image *image = nullptr;
                check(libliui_core_image_create(
                          &canvas, 2, 2, image_pixels.data(), 0,
                          LIBLIUI_CORE_IMAGE_FILTER_NEAREST, &image) ==
                              LIBLIUI_RESULT_OK &&
                          image != nullptr,
                      "transient Image can be created");
                if (image == nullptr) {
                    return;
                }
                libliui_core_paint paint{};
                paint.struct_size = sizeof(paint);
                paint.kind = LIBLIUI_CORE_PAINT_IMAGE;
                paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                paint.image_object = image;
                paint.x0 = 16.0f;
                paint.y0 = 16.0f;
                paint.x1 = 112.0f;
                paint.y1 = 112.0f;
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                      "transient Image fill succeeds");
                // Destroyed before render_offscreen submits the recorded draw.
                libliui_core_image_destroy(image);
            });
        const auto transient_image_pixel =
            pixel_at(transient_image_image, 64, 64);
        check(transient_image_pixel.r >= 240 &&
                  transient_image_pixel.g < 20 &&
                  transient_image_pixel.b < 20 &&
                  transient_image_pixel.a >= 240,
              "transient Image survives until the frame boundary");

        const auto transient_texture_image =
            render([&](libliui_core_canvas &canvas) {
                libliui_core_texture *texture = nullptr;
                check(libliui_core_canvas_create_texture(
                          &canvas, 2, 2, image_pixels.data(), 0,
                          &texture) == LIBLIUI_RESULT_OK &&
                          texture != nullptr,
                      "transient legacy Texture can be created");
                if (texture == nullptr) {
                    return;
                }
                check(libliui_core_canvas_draw_texture(
                          &canvas, texture,
                          libliui_rect{16.0f, 16.0f, 96.0f, 96.0f},
                          libliui_color{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                          0.0f) == LIBLIUI_RESULT_OK,
                      "transient legacy Texture draw succeeds");
                // Destroyed before render_offscreen submits the recorded draw.
                libliui_core_texture_destroy(texture);
            });
        const auto transient_texture_pixel =
            pixel_at(transient_texture_image, 64, 64);
        check(transient_texture_pixel.r >= 240 &&
                  transient_texture_pixel.g < 20 &&
                  transient_texture_pixel.b < 20 &&
                  transient_texture_pixel.a >= 240,
              "transient legacy Texture survives until the frame boundary");

        libliui_core_image *new_image = nullptr;
        check(libliui_core_image_create(&helper, 2, 2, image_pixels.data(), 0,
                                        LIBLIUI_CORE_IMAGE_FILTER_LINEAR,
                                        &new_image) == LIBLIUI_RESULT_OK &&
                  new_image != nullptr,
              "Image object can be created with a sampling filter");
        if (new_image != nullptr) {
            std::uint32_t image_width = 0;
            std::uint32_t image_height = 0;
            check(libliui_core_image_get_size(new_image, &image_width,
                                              &image_height) ==
                          LIBLIUI_RESULT_OK &&
                      image_width == 2 && image_height == 2,
                  "Image object reports its dimensions");
            libliui_core_paint object_paint{};
            object_paint.struct_size = sizeof(object_paint);
            object_paint.kind = LIBLIUI_CORE_PAINT_IMAGE;
            object_paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            object_paint.image_object = new_image;
            object_paint.x0 = 16.0f;
            object_paint.y0 = 16.0f;
            object_paint.x1 = 112.0f;
            object_paint.y1 = 112.0f;
            const auto object_image_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &object_paint) ==
                              LIBLIUI_RESULT_OK,
                          "new Image paint succeeds");
                });
            const auto object_pixel = pixel_at(object_image_image, 64, 64);
            check(object_pixel.r >= 240 && object_pixel.g < 20 &&
                      object_pixel.b < 20 && object_pixel.a >= 240,
                  "new Image samples the red texture");
            libliui_core_paint legacy_image_paint{};
            legacy_image_paint.struct_size = static_cast<std::uint32_t>(
                offsetof(libliui_core_paint, gradient_object));
            legacy_image_paint.kind = LIBLIUI_CORE_PAINT_IMAGE;
            legacy_image_paint.color =
                libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            legacy_image_paint.image_object = new_image;
            legacy_image_paint.x0 = 16.0f;
            legacy_image_paint.y0 = 16.0f;
            legacy_image_paint.x1 = 112.0f;
            legacy_image_paint.y1 = 112.0f;
            const auto legacy_image_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &legacy_image_paint) ==
                              LIBLIUI_RESULT_OK,
                          "pre-gradient Image paint size remains valid");
                });
            (void)legacy_image_image;
            libliui_core_image_destroy(new_image);
        }

        {
            const std::vector<std::uint8_t> pattern_pixels{
                255, 0, 0, 255,   0, 255, 0, 255,
                0, 0, 255, 255,   255, 255, 255, 255};
            libliui_core_image *pattern_image = nullptr;
            check(libliui_core_image_create(
                      &helper, 2, 2, pattern_pixels.data(), 0,
                      LIBLIUI_CORE_IMAGE_FILTER_NEAREST,
                      &pattern_image) == LIBLIUI_RESULT_OK &&
                      pattern_image != nullptr,
                  "pattern Image can be created");
            if (pattern_image != nullptr) {
                libliui_core_paint pattern_paint{};
                pattern_paint.struct_size = sizeof(pattern_paint);
                pattern_paint.kind = LIBLIUI_CORE_PAINT_IMAGE;
                pattern_paint.color =
                    libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
                pattern_paint.image_object = pattern_image;
                pattern_paint.flags |= LIBLIUI_CORE_PAINT_FLAG_PATTERN;
                pattern_paint.pattern_matrix[0] = 1.0f;
                pattern_paint.pattern_matrix[1] = 0.0f;
                pattern_paint.pattern_matrix[2] = 0.0f;
                pattern_paint.pattern_matrix[3] = 1.0f;
                pattern_paint.pattern_matrix[4] = 0.0f;
                pattern_paint.pattern_matrix[5] = 0.0f;
                pattern_paint.pattern_repeat =
                    LIBLIUI_CORE_PATTERN_REPEAT;
                libliui_core_path *pattern_rect =
                    make_rect(0.0f, 0.0f, 64.0f, 64.0f);
                if (pattern_rect != nullptr) {
                    const auto pattern_image_rendered =
                        render([&](libliui_core_canvas &canvas) {
                            check(libliui_core_canvas_fill_path_paint(
                                      &canvas, pattern_rect,
                                      &pattern_paint) ==
                                      LIBLIUI_RESULT_OK,
                                  "pattern fill succeeds");
                        });
                    const auto red = pixel_at(pattern_image_rendered, 0, 0);
                    const auto green = pixel_at(pattern_image_rendered, 1, 0);
                    const auto blue = pixel_at(pattern_image_rendered, 0, 1);
                    const auto white = pixel_at(pattern_image_rendered, 1, 1);
                    const auto repeated =
                        pixel_at(pattern_image_rendered, 2, 0);
                    check(red.r >= 240 && red.g < 20 &&
                              green.g >= 240 && green.r < 20 &&
                              blue.b >= 240 && blue.r < 20 &&
                              white.r >= 240 && white.g >= 240 &&
                              white.b >= 240 && repeated.r >= 240,
                          "pattern repeats image pixels from the Canvas origin");

                    const auto transformed_pattern =
                        render([&](libliui_core_canvas &canvas) {
                            check(libliui_core_canvas_save(&canvas) ==
                                      LIBLIUI_RESULT_OK,
                                  "pattern transform save succeeds");
                            check(libliui_core_canvas_translate(
                                      &canvas, 5.0f, 5.0f) ==
                                      LIBLIUI_RESULT_OK,
                                  "pattern transform translate succeeds");
                            check(libliui_core_canvas_fill_path_paint(
                                      &canvas, pattern_rect,
                                      &pattern_paint) ==
                                      LIBLIUI_RESULT_OK,
                                  "pattern fill under transform succeeds");
                        });
                    const auto origin_red =
                        pixel_at(transformed_pattern, 10, 10);
                    const auto next_green =
                        pixel_at(transformed_pattern, 11, 10);
                    check(origin_red.r >= 240 && origin_red.g < 20 &&
                              next_green.g >= 240 &&
                              next_green.r < 20,
                          "pattern origin ignores the current transform");

                    libliui_core_paint shifted = pattern_paint;
                    shifted.pattern_matrix[4] = 1.0f;
                    const auto shifted_pattern =
                        render([&](libliui_core_canvas &canvas) {
                            check(libliui_core_canvas_fill_path_paint(
                                      &canvas, pattern_rect,
                                      &shifted) == LIBLIUI_RESULT_OK,
                                  "pattern independent translation succeeds");
                        });
                    const auto shifted_origin =
                        pixel_at(shifted_pattern, 1, 0);
                    const auto shifted_green =
                        pixel_at(shifted_pattern, 2, 0);
                    check(shifted_origin.r >= 240 &&
                              shifted_origin.g < 20 &&
                              shifted_green.g >= 240 &&
                              shifted_green.r < 20,
                          "pattern matrix translation is independent");
                    libliui_core_path_destroy(pattern_rect);
                }
                libliui_core_image_destroy(pattern_image);
            }
        }

        libliui_core_layer *layer = nullptr;
        const libliui_result layer_result =
            libliui_core_layer_create(&helper, &layer);
        check(layer_result == LIBLIUI_RESULT_OK && layer != nullptr,
              "layer can be created");
        if (layer != nullptr) {
            check(libliui_core_layer_set_alpha(layer, 0.5f) == LIBLIUI_RESULT_OK,
                  "layer alpha can be set");
            libliui_core_path *mask = make_rect(32.0f, 32.0f, 64.0f, 64.0f);
            check(mask != nullptr, "layer mask path can be created");
            if (mask != nullptr) {
                check(libliui_core_layer_set_mask(layer, mask) ==
                          LIBLIUI_RESULT_OK,
                      "layer mask can be set");
            }
            const auto layer_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, layer) ==
                          LIBLIUI_RESULT_OK,
                      "layer can begin");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "layer content can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "layer can end");
            });
            const auto inside_mask = pixel_at(layer_image, 64, 64);
            const auto outside_mask = pixel_at(layer_image, 20, 20);
            check(near(inside_mask.r, 32) && near(inside_mask.g, 64) &&
                      near(inside_mask.b, 96) && inside_mask.a > 115 &&
                      inside_mask.a < 140,
                  "layer alpha and mask keep the tinted content inside the mask");
            check(outside_mask.a == 0,
                  "layer mask removes content outside the mask");
            if (mask != nullptr) {
                libliui_core_path_destroy(mask);
            }
            libliui_core_layer_destroy(layer);
        }

        const auto color_space_baseline =
            render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "layer color-space baseline can be drawn");
            });
        const auto color_space_expected = pixel_at(color_space_baseline, 64, 64);
        const std::array<std::uint32_t, 5> layer_color_spaces = {
            LIBLIUI_CORE_COLOR_SPACE_SRGB,
            LIBLIUI_CORE_COLOR_SPACE_SCRGB_LINEAR,
            LIBLIUI_CORE_COLOR_SPACE_BT2100_PQ,
            LIBLIUI_CORE_COLOR_SPACE_DISPLAY_P3,
            LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020};
        for (const std::uint32_t space : layer_color_spaces) {
            libliui_core_layer *color_layer = nullptr;
            check(libliui_core_layer_create(&helper, &color_layer) ==
                          LIBLIUI_RESULT_OK &&
                      color_layer != nullptr,
                  "layer color-space layer can be created");
            if (color_layer == nullptr) {
                continue;
            }
            check(libliui_core_layer_set_color_space(
                      color_layer,
                      static_cast<libliui_core_color_space>(space)) ==
                      LIBLIUI_RESULT_OK,
                  "layer color space can be set");
            libliui_core_layer_state color_state{};
            color_state.struct_size = sizeof(color_state);
            check(libliui_core_layer_get_state(color_layer, &color_state) ==
                          LIBLIUI_RESULT_OK &&
                      color_state.color_space == space,
                  "layer state reports the color space");
            const auto color_layer_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_begin_layer(&canvas,
                                                          color_layer) ==
                              LIBLIUI_RESULT_OK,
                          "layer color-space layer can begin");
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                          "layer color-space content can be drawn");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "layer color-space layer can end");
                });
            const auto color_pixel = pixel_at(color_layer_image, 64, 64);
            check(near(color_pixel.r, color_space_expected.r, 3) &&
                      near(color_pixel.g, color_space_expected.g, 3) &&
                      near(color_pixel.b, color_space_expected.b, 3) &&
                      near(color_pixel.a, color_space_expected.a, 3),
                  "layer color space round-trips to the working canvas");
            libliui_core_layer_destroy(color_layer);
        }

        libliui_core_layer *srgb_blur_layer = nullptr;
        check(libliui_core_layer_create(&helper, &srgb_blur_layer) ==
                      LIBLIUI_RESULT_OK &&
                  srgb_blur_layer != nullptr,
              "sRGB blur layer can be created");
        if (srgb_blur_layer != nullptr) {
            check(libliui_core_layer_set_color_space(
                      srgb_blur_layer, LIBLIUI_CORE_COLOR_SPACE_SRGB) ==
                          LIBLIUI_RESULT_OK &&
                      libliui_core_layer_set_blur(srgb_blur_layer, 2.0f) ==
                          LIBLIUI_RESULT_OK,
                  "sRGB blur layer can be configured");
            const auto srgb_blur_image =
                render([&](libliui_core_canvas &canvas) {
                    (void)libliui_core_canvas_begin_layer(&canvas,
                                                          srgb_blur_layer);
                    (void)libliui_core_canvas_fill_path_paint(
                        &canvas, rect, &solid);
                    (void)libliui_core_canvas_end_layer(&canvas);
                });
            const auto srgb_blur_pixel = pixel_at(srgb_blur_image, 64, 64);
            check(near(srgb_blur_pixel.r, color_space_expected.r, 4) &&
                      near(srgb_blur_pixel.g, color_space_expected.g, 4) &&
                      near(srgb_blur_pixel.b, color_space_expected.b, 4),
                  "sRGB layer blur decodes to working space before filtering");
            libliui_core_layer_destroy(srgb_blur_layer);
        }

        libliui_core_layer *nested_outer = nullptr;
        libliui_core_layer *nested_inner = nullptr;
        check(libliui_core_layer_create(&helper, &nested_outer) ==
                      LIBLIUI_RESULT_OK &&
                  nested_outer != nullptr &&
                  libliui_core_layer_create(&helper, &nested_inner) ==
                      LIBLIUI_RESULT_OK &&
                  nested_inner != nullptr,
              "nested layers can be created");
        if (nested_outer != nullptr && nested_inner != nullptr) {
            check(libliui_core_layer_set_alpha(nested_outer, 0.5f) ==
                      LIBLIUI_RESULT_OK,
                  "nested outer layer alpha can be set");
            const auto nested_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, nested_outer) ==
                          LIBLIUI_RESULT_OK,
                      "nested outer layer can begin");
                check(libliui_core_canvas_begin_layer(&canvas, nested_inner) ==
                          LIBLIUI_RESULT_OK,
                      "nested inner layer can begin");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "nested inner layer content can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "nested inner layer can end");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "nested outer layer can end");
            });
            const auto nested_pixel = pixel_at(nested_image, 64, 64);
            check(near(nested_pixel.r, 32) && near(nested_pixel.g, 64) &&
                      near(nested_pixel.b, 96) && nested_pixel.a > 115 &&
                      nested_pixel.a < 140,
                  "nested layers composite through the outer alpha and mask");
        }
        if (nested_inner != nullptr) {
            libliui_core_layer_destroy(nested_inner);
        }
        if (nested_outer != nullptr) {
            libliui_core_layer_destroy(nested_outer);
        }

        libliui_core_layer *add_layer = nullptr;
        libliui_core_layer *multiply_layer = nullptr;
        libliui_core_layer *screen_layer = nullptr;
        check(libliui_core_layer_create(&helper, &add_layer) ==
                      LIBLIUI_RESULT_OK &&
                  add_layer != nullptr &&
                  libliui_core_layer_create(&helper, &multiply_layer) ==
                      LIBLIUI_RESULT_OK &&
                  multiply_layer != nullptr &&
                  libliui_core_layer_create(&helper, &screen_layer) ==
                      LIBLIUI_RESULT_OK &&
                  screen_layer != nullptr,
              "blend layers can be created");
        if (add_layer != nullptr) {
            check(libliui_core_layer_set_blend(
                      add_layer, LIBLIUI_CORE_LAYER_BLEND_ADD) ==
                      LIBLIUI_RESULT_OK,
                  "additive layer blend can be set");
            const auto add_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_fill_rect(
                          &canvas,
                          libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                          libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                          LIBLIUI_RESULT_OK,
                      "additive layer background can be drawn");
                check(libliui_core_canvas_begin_layer(&canvas, add_layer) ==
                          LIBLIUI_RESULT_OK,
                      "additive layer can begin");
                const auto additive_blue = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &additive_blue) == LIBLIUI_RESULT_OK,
                      "additive layer content can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "additive layer can end");
            });
            const auto add_pixel = pixel_at(add_image, 64, 64);
            check(near(add_pixel.r, 255) && near(add_pixel.g, 0) &&
                      near(add_pixel.b, 255) && add_pixel.a >= 250,
                  "additive layer blend sums source and destination");
            libliui_core_layer_destroy(add_layer);
        }
        if (multiply_layer != nullptr) {
            check(libliui_core_layer_set_blend(
                      multiply_layer,
                      LIBLIUI_CORE_LAYER_BLEND_MULTIPLY) ==
                      LIBLIUI_RESULT_OK,
                  "multiply layer blend can be set");
            const auto multiply_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                              libliui_color{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f) ==
                              LIBLIUI_RESULT_OK,
                          "multiply layer background can be drawn");
                    check(libliui_core_canvas_begin_layer(
                              &canvas, multiply_layer) == LIBLIUI_RESULT_OK,
                          "multiply layer can begin");
                    const auto gray = solid_paint(0.5f, 0.5f, 0.5f, 1.0f);
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &gray) == LIBLIUI_RESULT_OK,
                          "multiply layer content can be drawn");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "multiply layer can end");
                });
            const auto multiply_pixel =
                pixel_at(multiply_image, 64, 64);
            check(near(multiply_pixel.r, 128) &&
                      near(multiply_pixel.g, 128) &&
                      near(multiply_pixel.b, 128) &&
                      multiply_pixel.a >= 250,
                  "multiply layer blend multiplies source and destination");
            libliui_core_layer_destroy(multiply_layer);
        }

        if (screen_layer != nullptr) {
            check(libliui_core_layer_set_blend(
                      screen_layer, LIBLIUI_CORE_LAYER_BLEND_SCREEN) ==
                      LIBLIUI_RESULT_OK,
                  "screen layer blend can be set");
            const auto screen_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                              libliui_color{0.5f, 0.5f, 0.0f, 1.0f}, 0.0f) ==
                              LIBLIUI_RESULT_OK,
                          "screen layer background can be drawn");
                    check(libliui_core_canvas_begin_layer(&canvas, screen_layer) ==
                              LIBLIUI_RESULT_OK,
                          "screen layer can begin");
                    const auto screen_source =
                        solid_paint(0.5f, 0.0f, 0.5f, 1.0f);
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &screen_source) ==
                              LIBLIUI_RESULT_OK,
                          "screen layer content can be drawn");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "screen layer can end");
                });
            const auto screen_pixel = pixel_at(screen_image, 64, 64);
            check(near(screen_pixel.r, 166) && near(screen_pixel.g, 127) &&
                      near(screen_pixel.b, 126) &&
                      screen_pixel.a >= 250,
                  "screen layer blend screens source and destination");
            libliui_core_layer_destroy(screen_layer);
        }

        libliui_core_layer *destination_over_layer = nullptr;
        check(libliui_core_layer_create(&helper, &destination_over_layer) ==
                      LIBLIUI_RESULT_OK &&
                  destination_over_layer != nullptr,
              "destination-over layer can be created");
        if (destination_over_layer != nullptr) {
            check(libliui_core_layer_set_blend(
                      destination_over_layer,
                      LIBLIUI_CORE_LAYER_BLEND_DESTINATION_OVER) ==
                      LIBLIUI_RESULT_OK,
                  "destination-over layer blend can be set");
            const auto destination_over_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                              libliui_color{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f) ==
                              LIBLIUI_RESULT_OK,
                          "destination-over layer background can be drawn");
                    check(libliui_core_canvas_begin_layer(
                              &canvas, destination_over_layer) ==
                              LIBLIUI_RESULT_OK,
                          "destination-over layer can begin");
                    const auto blue = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &blue) == LIBLIUI_RESULT_OK,
                          "destination-over layer content can be drawn");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "destination-over layer can end");
                });
            const auto destination_over_pixel =
                pixel_at(destination_over_image, 64, 64);
            check(near(destination_over_pixel.r, 255) &&
                      destination_over_pixel.g < 20 &&
                      destination_over_pixel.b < 20 &&
                      destination_over_pixel.a >= 250,
                  "destination-over layer paints behind destination");
            libliui_core_layer_destroy(destination_over_layer);
        }

        const auto check_layer_blend =
            [&](libliui_core_layer_blend mode, libliui_color background,
                libliui_color source, int expected_r, int expected_g,
                int expected_b, int expected_a, const char *description) {
                libliui_core_layer *layer = nullptr;
                check(libliui_core_layer_create(&helper, &layer) ==
                              LIBLIUI_RESULT_OK &&
                          layer != nullptr,
                      "full-canvas Porter-Duff layer can be created");
                if (layer == nullptr) {
                    return;
                }
                check(libliui_core_layer_set_blend(
                          layer,
                          static_cast<libliui_core_layer_blend>(13)) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT,
                      "unknown Layer blend mode is rejected");
                check(libliui_core_layer_set_blend(layer, mode) ==
                          LIBLIUI_RESULT_OK,
                      "full-canvas Porter-Duff layer blend can be set");
                const auto image = render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f, 128.0f, 128.0f},
                              background, 0.0f) == LIBLIUI_RESULT_OK,
                          "Porter-Duff layer background can be drawn");
                    check(libliui_core_canvas_begin_layer(
                              &canvas, layer) == LIBLIUI_RESULT_OK,
                          "Porter-Duff layer can begin");
                    const auto paint = solid_paint(
                        source.r, source.g, source.b, source.a);
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &paint) == LIBLIUI_RESULT_OK,
                          "Porter-Duff layer source can be drawn");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "Porter-Duff layer can end");
                });
                const auto center = pixel_at(image, 64, 64);
                const auto corner = pixel_at(image, 4, 4);
                check(near(center.r, expected_r) &&
                          near(center.g, expected_g) &&
                          near(center.b, expected_b) &&
                          near(center.a, expected_a) &&
                          corner.a < 20,
                      description);
                libliui_core_layer_destroy(layer);
            };
        const libliui_color blend_background{1.0f, 0.0f, 0.0f, 0.75f};
        const libliui_color blend_source{0.0f, 0.0f, 1.0f, 1.0f};

        check_layer_blend(
            LIBLIUI_CORE_LAYER_BLEND_SOURCE_IN, blend_background,
            blend_source, 0, 0, 191, 191,
            "source-in layer multiplies source by destination alpha and clears outside");
        check_layer_blend(
            LIBLIUI_CORE_LAYER_BLEND_SOURCE_OUT, blend_background,
            blend_source, 0, 0, 64, 64,
            "source-out layer keeps source where destination is transparent and clears outside");
        check_layer_blend(
            LIBLIUI_CORE_LAYER_BLEND_DESTINATION_IN, blend_background,
            blend_source, 191, 0, 0, 191,
            "destination-in layer keeps destination under source alpha and clears outside");
        check_layer_blend(
            LIBLIUI_CORE_LAYER_BLEND_DESTINATION_ATOP, blend_background,
            blend_source, 225, 0, 137, 255,
            "destination-atop layer keeps destination under source and clears outside");
        check_layer_blend(
            LIBLIUI_CORE_LAYER_BLEND_COPY, blend_background,
            blend_source, 0, 0, 255, 255,
            "copy layer replaces the full composite region");

        libliui_core_path *blur_rect = make_rect(48.0f, 48.0f, 32.0f, 32.0f);
        libliui_core_layer *blur_layer = nullptr;
        check(libliui_core_layer_create(&helper, &blur_layer) ==
                      LIBLIUI_RESULT_OK &&
                  blur_layer != nullptr,
              "blur layer can be created");
        if (blur_layer != nullptr) {
            check(libliui_core_layer_set_blur(blur_layer, 3.0f) ==
                      LIBLIUI_RESULT_OK,
                  "layer blur radius can be set");
            const auto blur_paint = solid_paint(1.0f, 0.0f, 0.0f, 1.0f);
            const auto blur_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, blur_layer) ==
                          LIBLIUI_RESULT_OK,
                      "blur layer can begin");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, blur_rect, &blur_paint) ==
                          LIBLIUI_RESULT_OK,
                      "blur layer content can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "blur layer can end");
            });
            const auto blur_center = pixel_at(blur_image, 64, 64);
            const auto blur_spill = pixel_at(blur_image, 46, 64);
            check(blur_center.r >= 240 && blur_center.a >= 240,
                  "blur keeps the content center opaque");
            check(blur_spill.a > 0,
                  "blur spreads content beyond the original path");
            libliui_core_layer_destroy(blur_layer);
        }
        libliui_core_path_destroy(blur_rect);

        // Material shaders now operate in the linear working space on the
        // default SDR path; the expected bytes below are sRGB encodings of
        // those working-linear shader outputs.
        libliui_core_material *swap_material = nullptr;
        check(libliui_core_material_create(&helper, material_swap_spv,
                                           sizeof(material_swap_spv),
                                           &swap_material) ==
                      LIBLIUI_RESULT_OK &&
                  swap_material != nullptr,
              "custom material can be created from SPIR-V");
        {
            libliui_core_material *invalid_material = nullptr;
            const std::uint8_t invalid_spirv[4] = {0xef, 0xbe, 0xad, 0xde};
            check(libliui_core_material_create(
                      &helper, invalid_spirv, sizeof(invalid_spirv),
                      &invalid_material) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT &&
                      invalid_material == nullptr,
                  "invalid SPIR-V material is rejected");
            check(libliui_core_material_create_with_vertex(
                      &helper, nullptr, 0, material_swap_spv,
                      sizeof(material_swap_spv), &invalid_material) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT &&
                      invalid_material == nullptr,
                  "null custom vertex SPIR-V is rejected");
        }
        const std::size_t material_pipelines_before_duplicate =
            renderer.material_pipeline_count();
        libliui_core_material *swap_material_duplicate = nullptr;
        check(libliui_core_material_create(&helper, material_swap_spv,
                                           sizeof(material_swap_spv),
                                           &swap_material_duplicate) ==
                      LIBLIUI_RESULT_OK &&
                  swap_material_duplicate != nullptr,
              "duplicate material creation succeeds");
        check(renderer.material_pipeline_count() ==
                  material_pipelines_before_duplicate,
              "duplicate material shaders reuse the cached pipeline");
        if (swap_material_duplicate != nullptr) {
            libliui_core_material_destroy(swap_material_duplicate);
        }

        libliui_core_layer *material_layer = nullptr;
        check(libliui_core_layer_create(&helper, &material_layer) ==
                      LIBLIUI_RESULT_OK &&
                  material_layer != nullptr,
              "material layer can be created");
        if (swap_material != nullptr && material_layer != nullptr) {
            check(libliui_core_layer_set_material(material_layer,
                                                  swap_material) ==
                      LIBLIUI_RESULT_OK,
                  "material can be attached to a layer");
            const auto material_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, material_layer) ==
                          LIBLIUI_RESULT_OK,
                      "material layer can begin");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "material layer content can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "material layer can end");
            });
            const auto material_pixel = pixel_at(material_image, 64, 64);
            check(near(material_pixel.r, 215) &&
                      near(material_pixel.g, 115) &&
                      near(material_pixel.b, 93) && material_pixel.a >= 240,
                  "custom material swaps red and blue in the composited layer");
            const float half_red[4] = {0.5f, 1.0f, 1.0f, 1.0f};
            check(libliui_core_material_set_params(swap_material, half_red) ==
                      LIBLIUI_RESULT_OK,
                  "material parameters can be updated");
            const auto material_image2 = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, material_layer) ==
                          LIBLIUI_RESULT_OK,
                      "material layer can begin again");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "material layer content can be drawn again");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "material layer can end again");
            });
            const auto material_pixel2 = pixel_at(material_image2, 64, 64);
            check(near(material_pixel2.r, 143) &&
                      near(material_pixel2.g, 124) &&
                      near(material_pixel2.b, 95) && material_pixel2.a >= 240,
                  "material params scale the filtered color");
        }
        if (material_layer != nullptr) {
            libliui_core_layer_destroy(material_layer);
        }
        libliui_core_material *transient_material = nullptr;
        libliui_core_layer *transient_layer = nullptr;
        check(libliui_core_material_create(&helper, material_extra_spv,
                                           sizeof(material_extra_spv),
                                           &transient_material) ==
                      LIBLIUI_RESULT_OK &&
                  transient_material != nullptr,
              "transient material can be created");
        const float transient_extra[3] = {0.25f, 0.5f, 0.75f};
        check(libliui_core_material_set_extra_params(transient_material,
                                                      transient_extra) ==
                      LIBLIUI_RESULT_OK,
              "transient material extra params can be set");
        check(libliui_core_layer_create(&helper, &transient_layer) ==
                      LIBLIUI_RESULT_OK &&
                  transient_layer != nullptr,
              "transient material layer can be created");
        if (transient_material != nullptr && transient_layer != nullptr) {
            check(libliui_core_layer_set_material(transient_layer,
                                                  transient_material) ==
                      LIBLIUI_RESULT_OK,
                  "transient material can be attached");
            const auto transient_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_begin_layer(
                              &canvas, transient_layer) ==
                              LIBLIUI_RESULT_OK,
                          "transient material layer can begin");
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                          "transient material content can be drawn");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "transient material layer can end");
                    libliui_core_material_destroy(transient_material);
                    transient_material = nullptr;
                    libliui_core_layer_destroy(transient_layer);
                    transient_layer = nullptr;
                });
            const auto transient_pixel =
                pixel_at(transient_image, 64, 64);
            check(near(transient_pixel.r, 73) &&
                      near(transient_pixel.g, 192) &&
                      near(transient_pixel.b, 229) &&
                      transient_pixel.a >= 240,
                  "transient material handle survives until submit");
        }
        if (transient_layer != nullptr) {
            libliui_core_layer_destroy(transient_layer);
        }
        if (transient_material != nullptr) {
            libliui_core_material_destroy(transient_material);
        }
        libliui_core_layer *nested_material_outer = nullptr;
        libliui_core_layer *nested_material_inner = nullptr;
        check(libliui_core_layer_create(&helper, &nested_material_outer) ==
                      LIBLIUI_RESULT_OK &&
                  nested_material_outer != nullptr &&
                  libliui_core_layer_create(&helper, &nested_material_inner) ==
                      LIBLIUI_RESULT_OK &&
                  nested_material_inner != nullptr,
              "nested material layers can be created");
        if (swap_material != nullptr && nested_material_outer != nullptr &&
            nested_material_inner != nullptr) {
            const float full_params[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            check(libliui_core_material_set_params(swap_material,
                                                    full_params) ==
                      LIBLIUI_RESULT_OK,
                  "nested inner material params reset");
            check(libliui_core_layer_set_material(nested_material_inner,
                                                  swap_material) ==
                      LIBLIUI_RESULT_OK,
                  "nested inner material can be attached");
            const auto nested_material_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_begin_layer(
                              &canvas, nested_material_outer) ==
                              LIBLIUI_RESULT_OK,
                          "nested material outer can begin");
                    check(libliui_core_canvas_begin_layer(
                              &canvas, nested_material_inner) ==
                              LIBLIUI_RESULT_OK,
                          "nested material inner can begin");
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                          "nested material inner content can be drawn");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "nested material inner can end");
                    check(libliui_core_canvas_end_layer(&canvas) ==
                              LIBLIUI_RESULT_OK,
                          "nested material outer can end");
                });
            const auto nested_material_pixel =
                pixel_at(nested_material_image, 64, 64);
            check(near(nested_material_pixel.r, 215) &&
                      near(nested_material_pixel.g, 115) &&
                      near(nested_material_pixel.b, 93) &&
                      nested_material_pixel.a >= 240,
                  "nested inner material filter runs before outer composite");
        }
        if (nested_material_inner != nullptr) {
            libliui_core_layer_destroy(nested_material_inner);
        }
        if (nested_material_outer != nullptr) {
            libliui_core_layer_destroy(nested_material_outer);
        }
        {
            libliui_core_layer *srgb_layer = nullptr;
            check(libliui_core_layer_create(&helper, &srgb_layer) ==
                          LIBLIUI_RESULT_OK &&
                      srgb_layer != nullptr,
                  "non-linear material rejection layer can be created");
            if (srgb_layer != nullptr && swap_material != nullptr) {
                check(libliui_core_layer_set_color_space(
                          srgb_layer, LIBLIUI_CORE_COLOR_SPACE_SRGB) ==
                          LIBLIUI_RESULT_OK &&
                      libliui_core_layer_set_material(srgb_layer,
                                                      swap_material) ==
                          LIBLIUI_RESULT_UNSUPPORTED,
                      "Material rejects non-linear layer color spaces");
                check(libliui_core_layer_set_color_space(
                          srgb_layer,
                          LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020) ==
                              LIBLIUI_RESULT_OK &&
                      libliui_core_layer_set_material(srgb_layer,
                                                      swap_material) ==
                          LIBLIUI_RESULT_OK &&
                      libliui_core_layer_set_color_space(
                          srgb_layer, LIBLIUI_CORE_COLOR_SPACE_SRGB) ==
                          LIBLIUI_RESULT_UNSUPPORTED,
                      "linear Material layer still rejects later non-linear color space");
            }
            if (srgb_layer != nullptr) {
                libliui_core_layer_destroy(srgb_layer);
            }
        }
        if (swap_material != nullptr) {
            libliui_core_material_destroy(swap_material);
        }

        libliui_core_material *mirror_material = nullptr;
        check(libliui_core_material_create_with_vertex(
                      &helper, material_mirror_vert_spv,
                      sizeof(material_mirror_vert_spv),
                      material_sample_frag_spv,
                      sizeof(material_sample_frag_spv),
                      &mirror_material) == LIBLIUI_RESULT_OK &&
                  mirror_material != nullptr,
              "custom vertex material can be created");
        libliui_core_layer *mirror_layer = nullptr;
        check(libliui_core_layer_create(&helper, &mirror_layer) ==
                      LIBLIUI_RESULT_OK &&
                  mirror_layer != nullptr,
              "custom vertex material layer can be created");
        if (mirror_material != nullptr && mirror_layer != nullptr) {
            check(libliui_core_layer_set_material(mirror_layer,
                                                  mirror_material) ==
                      LIBLIUI_RESULT_OK,
                  "custom vertex material can be attached");
            libliui_core_path *left_half = make_rect(0.0f, 0.0f, 64.0f, 128.0f);
            libliui_core_path *right_half =
                make_rect(64.0f, 0.0f, 64.0f, 128.0f);
            const auto red = solid_paint(1.0f, 0.0f, 0.0f, 1.0f);
            const auto blue = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
            const auto mirror_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, mirror_layer) ==
                          LIBLIUI_RESULT_OK,
                      "custom vertex material layer can begin");
                check(left_half != nullptr && right_half != nullptr &&
                          libliui_core_canvas_fill_path_paint(
                              &canvas, left_half, &red) == LIBLIUI_RESULT_OK &&
                          libliui_core_canvas_fill_path_paint(
                              &canvas, right_half, &blue) == LIBLIUI_RESULT_OK,
                      "custom vertex source halves can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "custom vertex material layer can end");
            });
            const auto mirror_left = pixel_at(mirror_image, 32, 64);
            const auto mirror_right = pixel_at(mirror_image, 96, 64);
            check(near(mirror_left.b, 255) &&
                      near(mirror_left.r, 0) &&
                      mirror_left.a >= 240,
                  "custom vertex uv mirrors the left sample from the right");
            check(near(mirror_right.r, 255) &&
                      near(mirror_right.b, 0) &&
                      mirror_right.a >= 240,
                  "custom vertex uv mirrors the right sample from the left");
            libliui_core_path_destroy(left_half);
            libliui_core_path_destroy(right_half);
        }
        if (mirror_layer != nullptr) {
            libliui_core_layer_destroy(mirror_layer);
        }
        if (mirror_material != nullptr) {
            libliui_core_material_destroy(mirror_material);
        }

        libliui_core_material *vertex_ubo_material = nullptr;
        libliui_core_layer *vertex_ubo_layer = nullptr;
        check(libliui_core_material_create_with_vertex(
                  &helper, material_vertex_ubo_spv,
                  sizeof(material_vertex_ubo_spv), material_sample_frag_spv,
                  sizeof(material_sample_frag_spv), &vertex_ubo_material) ==
                      LIBLIUI_RESULT_OK &&
                  vertex_ubo_material != nullptr &&
                  libliui_core_layer_create(&helper, &vertex_ubo_layer) ==
                      LIBLIUI_RESULT_OK &&
                  vertex_ubo_layer != nullptr,
              "custom vertex material with UBO can be created");
        if (vertex_ubo_material != nullptr && vertex_ubo_layer != nullptr) {
            libliui_core_path *left_half = make_rect(0.0f, 0.0f, 64.0f, 128.0f);
            libliui_core_path *right_half =
                make_rect(64.0f, 0.0f, 64.0f, 128.0f);
            const auto red = solid_paint(1.0f, 0.0f, 0.0f, 1.0f);
            const auto blue = solid_paint(0.0f, 0.0f, 1.0f, 1.0f);
            check(left_half != nullptr && right_half != nullptr,
                  "custom vertex UBO source paths can be created");
            if (left_half != nullptr && right_half != nullptr) {
                check(libliui_core_material_set_uniform_buffer(
                          vertex_ubo_material, nullptr, 1) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT,
                      "uniform buffer rejects a null pointer with count");
                float oversized[65]{};
                check(libliui_core_material_set_uniform_buffer(
                          vertex_ubo_material, oversized, 65) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT,
                      "uniform buffer rejects more than 64 floats");
                const float finite_check[4] = {
                    1.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f,
                    1.0f};
                check(libliui_core_material_set_uniform_buffer(
                          vertex_ubo_material, finite_check, 4) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT,
                      "uniform buffer rejects non-finite values");
                check(libliui_core_material_set_uniform_buffer(
                          vertex_ubo_material, nullptr, 0) ==
                          LIBLIUI_RESULT_OK,
                      "uniform buffer can be cleared with a zero-length prefix");
                const float mirror_ubo[4] = {1.0f, 0.0f, 0.0f, 1.0f};
                check(libliui_core_material_set_uniform_buffer(
                          vertex_ubo_material, mirror_ubo, 4) ==
                          LIBLIUI_RESULT_OK &&
                      libliui_core_layer_set_material(
                          vertex_ubo_layer, vertex_ubo_material) ==
                          LIBLIUI_RESULT_OK,
                      "custom vertex UBO can be set and attached");
                const auto mirrored_vertex_image =
                    render([&](libliui_core_canvas &canvas) {
                        (void)libliui_core_canvas_begin_layer(
                            &canvas, vertex_ubo_layer);
                        (void)libliui_core_canvas_fill_path_paint(
                            &canvas, left_half, &red);
                        (void)libliui_core_canvas_fill_path_paint(
                            &canvas, right_half, &blue);
                        (void)libliui_core_canvas_end_layer(&canvas);
                    });
                const auto mirrored_left =
                    pixel_at(mirrored_vertex_image, 32, 64);
                const auto mirrored_right =
                    pixel_at(mirrored_vertex_image, 96, 64);
                check(near(mirrored_left.b, 255) &&
                          near(mirrored_left.r, 0) &&
                          near(mirrored_right.r, 255) &&
                          near(mirrored_right.b, 0),
                      "custom vertex reads the per-material UBO");
                const float normal_ubo[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                check(libliui_core_material_set_uniform_buffer(
                          vertex_ubo_material, normal_ubo, 4) ==
                          LIBLIUI_RESULT_OK,
                      "custom vertex UBO can change the geometry decision");
                const auto normal_vertex_image =
                    render([&](libliui_core_canvas &canvas) {
                        (void)libliui_core_canvas_begin_layer(
                            &canvas, vertex_ubo_layer);
                        (void)libliui_core_canvas_fill_path_paint(
                            &canvas, left_half, &red);
                        (void)libliui_core_canvas_fill_path_paint(
                            &canvas, right_half, &blue);
                        (void)libliui_core_canvas_end_layer(&canvas);
                    });
                const auto normal_left =
                    pixel_at(normal_vertex_image, 32, 64);
                const auto normal_right =
                    pixel_at(normal_vertex_image, 96, 64);
                check(near(normal_left.r, 255) &&
                          near(normal_left.b, 0) &&
                          near(normal_right.b, 255) &&
                          near(normal_right.r, 0),
                      "custom vertex UBO updates take effect on the next pass");
            }
            libliui_core_path_destroy(left_half);
            libliui_core_path_destroy(right_half);
            libliui_core_layer_destroy(vertex_ubo_layer);
            libliui_core_material_destroy(vertex_ubo_material);
        }

        libliui_core_material *ubo_material = nullptr;
        check(libliui_core_material_create(&helper, material_ubo_spv,
                                           sizeof(material_ubo_spv),
                                           &ubo_material) ==
                      LIBLIUI_RESULT_OK &&
                  ubo_material != nullptr,
              "material with a uniform buffer can be created");
        libliui_core_layer *ubo_layer = nullptr;
        check(libliui_core_layer_create(&helper, &ubo_layer) ==
                      LIBLIUI_RESULT_OK &&
                  ubo_layer != nullptr,
              "material UBO layer can be created");
        if (ubo_material != nullptr && ubo_layer != nullptr) {
            const float ubo_color[4] = {0.25f, 0.5f, 0.75f, 1.0f};
            check(libliui_core_material_set_uniform_buffer(
                      ubo_material, ubo_color, 4) == LIBLIUI_RESULT_OK,
                  "material uniform buffer can be uploaded");
            check(libliui_core_layer_set_material(ubo_layer, ubo_material) ==
                      LIBLIUI_RESULT_OK,
                  "material UBO can be attached to a layer");
            const auto ubo_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, ubo_layer) ==
                          LIBLIUI_RESULT_OK,
                      "material UBO layer can begin");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "material UBO source can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "material UBO layer can end");
            });
            const auto ubo_pixel = pixel_at(ubo_image, 64, 64);
            check(near(ubo_pixel.r, 73) && near(ubo_pixel.g, 192) &&
                      near(ubo_pixel.b, 229) && ubo_pixel.a >= 240,
                  "material UBO colors the filtered output");

            libliui_core_material *ubo_material2 = nullptr;
            libliui_core_layer *ubo_layer2 = nullptr;
            check(libliui_core_material_create(&helper, material_ubo_spv,
                                               sizeof(material_ubo_spv),
                                               &ubo_material2) ==
                          LIBLIUI_RESULT_OK &&
                      ubo_material2 != nullptr &&
                      libliui_core_layer_create(&helper, &ubo_layer2) ==
                          LIBLIUI_RESULT_OK &&
                      ubo_layer2 != nullptr,
                  "second material UBO and layer can be created");
            if (ubo_material2 != nullptr && ubo_layer2 != nullptr) {
                const float second_color[4] = {0.0f, 1.0f, 0.0f, 1.0f};
                check(libliui_core_material_set_uniform_buffer(
                          ubo_material2, second_color, 4) ==
                          LIBLIUI_RESULT_OK,
                      "second material uniform buffer can be uploaded");
                check(libliui_core_layer_set_material(ubo_layer2,
                                                      ubo_material2) ==
                          LIBLIUI_RESULT_OK,
                      "second material UBO can be attached");
                const auto ubo_image2 =
                    render([&](libliui_core_canvas &canvas) {
                        check(libliui_core_canvas_begin_layer(
                                  &canvas, ubo_layer2) == LIBLIUI_RESULT_OK,
                              "second material UBO layer can begin");
                        check(libliui_core_canvas_fill_path_paint(
                                  &canvas, rect, &solid) ==
                                  LIBLIUI_RESULT_OK,
                              "second material UBO source can be drawn");
                        check(libliui_core_canvas_end_layer(&canvas) ==
                                  LIBLIUI_RESULT_OK,
                              "second material UBO layer can end");
                    });
                const auto ubo_pixel2 = pixel_at(ubo_image2, 64, 64);
                check(near(ubo_pixel2.r, 0) && near(ubo_pixel2.g, 255) &&
                          near(ubo_pixel2.b, 0) && ubo_pixel2.a >= 240,
                      "second material UBO uses its own dynamic offset");
            }
            if (ubo_layer2 != nullptr) {
                libliui_core_layer_destroy(ubo_layer2);
            }
            if (ubo_material2 != nullptr) {
                libliui_core_material_destroy(ubo_material2);
            }
        }
        if (ubo_layer != nullptr) {
            libliui_core_layer_destroy(ubo_layer);
        }
        if (ubo_material != nullptr) {
            libliui_core_material_destroy(ubo_material);
        }

        libliui_core_material *extra_material = nullptr;
        check(libliui_core_material_create(&helper, material_extra_spv,
                                           sizeof(material_extra_spv),
                                           &extra_material) ==
                      LIBLIUI_RESULT_OK &&
                  extra_material != nullptr,
              "material with extra push-constant fields can be created");
        libliui_core_layer *extra_layer = nullptr;
        check(libliui_core_layer_create(&helper, &extra_layer) ==
                      LIBLIUI_RESULT_OK &&
                  extra_layer != nullptr,
              "extra-parameter material layer can be created");
        if (extra_material != nullptr && extra_layer != nullptr) {
            const float extra_params[3] = {0.25f, 0.5f, 0.75f};
            check(libliui_core_material_set_extra_params(extra_material,
                                                          extra_params) ==
                      LIBLIUI_RESULT_OK,
                  "material extra parameters can be updated");
            check(libliui_core_layer_set_material(extra_layer,
                                                  extra_material) ==
                      LIBLIUI_RESULT_OK,
                  "extra material can be attached to a layer");
            const auto extra_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, extra_layer) ==
                          LIBLIUI_RESULT_OK,
                      "extra material layer can begin");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "extra material layer content can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "extra material layer can end");
            });
            const auto extra_pixel = pixel_at(extra_image, 64, 64);
            check(near(extra_pixel.r, 73) && near(extra_pixel.g, 192) &&
                      near(extra_pixel.b, 229) && extra_pixel.a >= 240,
                  "material extra push-constant parameters reach the shader");
        }
        if (extra_layer != nullptr) {
            libliui_core_layer_destroy(extra_layer);
        }
        if (extra_material != nullptr) {
            libliui_core_paint material_paint{};
            material_paint.struct_size = sizeof(material_paint);
            material_paint.kind = LIBLIUI_CORE_PAINT_MATERIAL;
            material_paint.material_object = extra_material;
            const auto material_paint_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &material_paint) == LIBLIUI_RESULT_OK,
                      "material fill paint runs through a temporary layer");
            });
            const auto material_paint_pixel =
                pixel_at(material_paint_image, 64, 64);
            check(near(material_paint_pixel.r, 73) &&
                      near(material_paint_pixel.g, 192) &&
                      near(material_paint_pixel.b, 229) &&
                      material_paint_pixel.a >= 240,
                  "material paint colors the path through its shader");

            libliui_core_stroke_style style{};
            style.struct_size = sizeof(style);
            style.width = 8.0f;
            style.cap = LIBLIUI_CORE_STROKE_CAP_ROUND;
            style.join = LIBLIUI_CORE_STROKE_JOIN_ROUND;
            style.miter_limit = 4.0f;
            const auto material_stroke_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_stroke_path_paint(
                              &canvas, rect, &material_paint, &style) ==
                              LIBLIUI_RESULT_OK,
                          "material stroke paint runs through an outline layer");
                });
            const auto material_stroke_pixel =
                pixel_at(material_stroke_image, 18, 64);
            check(near(material_stroke_pixel.r, 73) &&
                      near(material_stroke_pixel.g, 192) &&
                      near(material_stroke_pixel.b, 229) &&
                      material_stroke_pixel.a >= 240,
                  "material stroke paint colors the stroke band");

            libliui_core_layer *material_paint_outer = nullptr;
            check(libliui_core_layer_create(&helper, &material_paint_outer) ==
                          LIBLIUI_RESULT_OK &&
                      material_paint_outer != nullptr,
                  "material paint outer layer can be created");
            if (material_paint_outer != nullptr) {
                const auto material_paint_layer_image =
                    render([&](libliui_core_canvas &canvas) {
                        check(libliui_core_canvas_begin_layer(
                                  &canvas, material_paint_outer) ==
                                  LIBLIUI_RESULT_OK,
                              "material paint outer layer can begin");
                        check(libliui_core_canvas_fill_path_paint(
                                  &canvas, rect, &material_paint) ==
                                  LIBLIUI_RESULT_OK,
                              "material paint runs inside a layer");
                        check(libliui_core_canvas_end_layer(&canvas) ==
                                  LIBLIUI_RESULT_OK,
                              "material paint outer layer can end");
                    });
                const auto material_paint_layer_pixel =
                    pixel_at(material_paint_layer_image, 64, 64);
                check(near(material_paint_layer_pixel.r, 73) &&
                          near(material_paint_layer_pixel.g, 192) &&
                          near(material_paint_layer_pixel.b, 229) &&
                          material_paint_layer_pixel.a >= 240,
                      "material paint inside a layer composites correctly");
                libliui_core_layer_destroy(material_paint_outer);
            }
            libliui_core_material_destroy(extra_material);
        }

        libliui_core_image *material_texture_image = nullptr;
        const std::uint8_t texture_pixels[16] = {
            255, 0, 0, 255, 255, 0, 0, 255,
            255, 0, 0, 255, 255, 0, 0, 255};
        check(libliui_core_image_create(&helper, 2, 2, texture_pixels, 0,
                                        LIBLIUI_CORE_IMAGE_FILTER_NEAREST,
                                        &material_texture_image) ==
                      LIBLIUI_RESULT_OK &&
                  material_texture_image != nullptr,
              "extra material texture image can be created");
        libliui_core_material *texture_material = nullptr;
        check(libliui_core_material_create(&helper, material_texture_spv,
                                           sizeof(material_texture_spv),
                                           &texture_material) ==
                      LIBLIUI_RESULT_OK &&
                  texture_material != nullptr,
              "material with extra texture slots can be created");
        libliui_core_layer *texture_layer = nullptr;
        check(libliui_core_layer_create(&helper, &texture_layer) ==
                      LIBLIUI_RESULT_OK &&
                  texture_layer != nullptr,
              "extra texture material layer can be created");
        if (texture_material != nullptr && texture_layer != nullptr &&
            material_texture_image != nullptr) {
            check(libliui_core_material_set_texture(
                      texture_material, 0, material_texture_image) ==
                      LIBLIUI_RESULT_OK,
                  "material texture slot accepts an Image");
            check(libliui_core_material_set_texture(
                      texture_material, 4, material_texture_image) ==
                      LIBLIUI_RESULT_INVALID_ARGUMENT,
                  "material texture slots reject out-of-range slots");
            check(libliui_core_layer_set_material(texture_layer,
                                                  texture_material) ==
                      LIBLIUI_RESULT_OK,
                  "texture material can be attached to a layer");
            const auto texture_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, texture_layer) ==
                          LIBLIUI_RESULT_OK,
                      "texture material layer can begin");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "texture material layer content can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "texture material layer can end");
            });
            const auto texture_pixel = pixel_at(texture_image, 64, 64);
            check(near(texture_pixel.r, 255) && near(texture_pixel.g, 0) &&
                      near(texture_pixel.b, 0) && texture_pixel.a >= 240,
                  "material extra texture slot samples the bound Image");
        }
        if (texture_layer != nullptr) {
            libliui_core_layer_destroy(texture_layer);
        }
        if (texture_material != nullptr) {
            libliui_core_material_destroy(texture_material);
        }
        if (material_texture_image != nullptr) {
            libliui_core_image_destroy(material_texture_image);
        }

        const auto create_image_ex =
            [&](const std::uint8_t *pixels, std::uint32_t width,
                std::uint32_t height, std::uint32_t filter,
                std::uint32_t wrap, std::uint32_t mipmap) {
                libliui_core_image_desc desc{};
                desc.struct_size = sizeof(desc);
                desc.width = width;
                desc.height = height;
                desc.color_space = LIBLIUI_CORE_COLOR_SPACE_SRGB;
                desc.pixel_format = LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM;
                desc.filter = filter;
                desc.pixels = pixels;
                desc.wrap = wrap;
                desc.mipmap = mipmap;
                libliui_core_image *image = nullptr;
                const libliui_result result =
                    libliui_core_image_create_ex(&helper, &desc, &image);
                check(result == LIBLIUI_RESULT_OK && image != nullptr,
                      "Image descriptor with wrap/mipmap can be created");
                return image;
            };
        const auto render_material_image =
            [&](libliui_core_image *image, const unsigned char *shader,
                std::size_t shader_size) {
                libliui_core_material *material = nullptr;
                libliui_core_layer *layer = nullptr;
                bool ok = libliui_core_material_create(
                              &helper, shader, shader_size, &material) ==
                              LIBLIUI_RESULT_OK &&
                          material != nullptr &&
                          libliui_core_layer_create(&helper, &layer) ==
                              LIBLIUI_RESULT_OK &&
                          layer != nullptr &&
                          libliui_core_material_set_texture(
                              material, 0, image) == LIBLIUI_RESULT_OK &&
                          libliui_core_layer_set_material(layer, material) ==
                              LIBLIUI_RESULT_OK;
                libliui::gfx::Readback image_result;
                if (ok) {
                    image_result = render([&](libliui_core_canvas &canvas) {
                        (void)libliui_core_canvas_begin_layer(&canvas, layer);
                        (void)libliui_core_canvas_fill_path_paint(
                            &canvas, rect, &solid);
                        (void)libliui_core_canvas_end_layer(&canvas);
                    });
                }
                libliui_core_layer_destroy(layer);
                libliui_core_material_destroy(material);
                return image_result;
            };

        const std::uint8_t wrap_pixels[16] = {
            255, 0, 0, 255, 0, 255, 0, 255,
            0, 0, 255, 255, 255, 255, 255, 255};
        libliui_core_image *wrap_clamp = create_image_ex(
            wrap_pixels, 2, 2, LIBLIUI_CORE_IMAGE_FILTER_NEAREST,
            LIBLIUI_CORE_IMAGE_WRAP_CLAMP_TO_EDGE, 0);
        libliui_core_image *wrap_repeat = create_image_ex(
            wrap_pixels, 2, 2, LIBLIUI_CORE_IMAGE_FILTER_NEAREST,
            LIBLIUI_CORE_IMAGE_WRAP_REPEAT, 0);
        if (wrap_clamp != nullptr && wrap_repeat != nullptr) {
            const auto clamp_image = render_material_image(
                wrap_clamp, material_wrap_spv,
                sizeof(material_wrap_spv));
            const auto repeat_image = render_material_image(
                wrap_repeat, material_wrap_spv,
                sizeof(material_wrap_spv));
            const auto clamp_edge = pixel_at(clamp_image, 80, 16);
            const auto repeat_edge = pixel_at(repeat_image, 80, 16);
            check(near(clamp_edge.g, 255) && clamp_edge.r < 20 &&
                      near(repeat_edge.r, 255) &&
                      repeat_edge.g < 20,
                  "Image wrap repeat differs from clamp-to-edge");
            const auto clamp_corner = pixel_at(clamp_image, 80, 80);
            const auto repeat_corner = pixel_at(repeat_image, 80, 80);
            check(near(clamp_corner.r, 255) &&
                      near(clamp_corner.g, 255) &&
                      near(clamp_corner.b, 255) &&
                      near(repeat_corner.r, 255) &&
                      repeat_corner.g < 20,
                  "Image wrap modes resolve both UV axes");

            libliui_core_paint image_paint{};
            image_paint.struct_size = sizeof(image_paint);
            image_paint.kind = LIBLIUI_CORE_PAINT_IMAGE;
            image_paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            image_paint.image_object = wrap_repeat;
            image_paint.x0 = 0.0f;
            image_paint.y0 = 0.0f;
            image_paint.x1 = 2.0f;
            image_paint.y1 = 2.0f;
            const auto clipped_pattern =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &image_paint) ==
                              LIBLIUI_RESULT_OK,
                          "clipped Image Paint fill succeeds");
                });
            check(pixel_at(clipped_pattern, 20, 64).a < 20,
                  "Image Paint clips outside its rect by default");

            libliui_core_paint tiled_image = image_paint;
            tiled_image.flags |= LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE;
            const auto tiled_pattern =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &tiled_image) ==
                              LIBLIUI_RESULT_OK,
                          "tiled Image Paint fill succeeds");
                });
            const auto tile_red = pixel_at(tiled_pattern, 20, 64);
            const auto tile_green = pixel_at(tiled_pattern, 21, 64);
            const auto tile_blue = pixel_at(tiled_pattern, 20, 65);
            const auto tile_white = pixel_at(tiled_pattern, 21, 65);
            check(tile_red.a >= 250 && near(tile_red.r, 255) &&
                      tile_red.g < 20 && tile_red.b < 20 &&
                      tile_green.a >= 250 && near(tile_green.g, 255) &&
                      tile_green.r < 20 && tile_green.b < 20 &&
                      tile_blue.a >= 250 && near(tile_blue.b, 255) &&
                      tile_blue.r < 20 && tile_blue.g < 20 &&
                      tile_white.a >= 250 && near(tile_white.r, 255) &&
                      near(tile_white.g, 255) && near(tile_white.b, 255),
                  "tiled Image Paint repeats using Image wrap mode");

            libliui_core_paint tile_x_image = image_paint;
            tile_x_image.flags |= LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X;
            tile_x_image.y0 = 0.0f;
            tile_x_image.y1 = 20.0f;
            const auto tile_x_pattern =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &tile_x_image) ==
                              LIBLIUI_RESULT_OK,
                          "x-only tiled Image Paint fill succeeds");
                });
            check(pixel_at(tile_x_pattern, 18, 18).a >= 250,
                  "x-only tiling repeats horizontally beyond the image rect");
            check(pixel_at(tile_x_pattern, 18, 64).a < 20,
                  "x-only tiling clips the non-tiled vertical axis");

            libliui_core_paint tile_y_image = image_paint;
            tile_y_image.flags |= LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_Y;
            tile_y_image.x0 = 0.0f;
            tile_y_image.x1 = 20.0f;
            const auto tile_y_pattern =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &tile_y_image) ==
                              LIBLIUI_RESULT_OK,
                          "y-only tiled Image Paint fill succeeds");
                });
            check(pixel_at(tile_y_pattern, 18, 18).a >= 250,
                  "y-only tiling repeats vertically beyond the image rect");
            check(pixel_at(tile_y_pattern, 64, 18).a < 20,
                  "y-only tiling clips the non-tiled horizontal axis");
        }
        if (wrap_clamp != nullptr) {
            libliui_core_image_destroy(wrap_clamp);
        }
        if (wrap_repeat != nullptr) {
            libliui_core_image_destroy(wrap_repeat);
        }

        std::uint8_t mipmap_pixels[64]{};
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 4; ++x) {
                const int offset = (y * 4 + x) * 4;
                if ((x + y) % 2 == 0) {
                    mipmap_pixels[offset] = 255;
                    mipmap_pixels[offset + 3] = 255;
                } else {
                    mipmap_pixels[offset + 2] = 255;
                    mipmap_pixels[offset + 3] = 255;
                }
            }
        }
        libliui_core_image *mipmap_image = create_image_ex(
            mipmap_pixels, 4, 4, LIBLIUI_CORE_IMAGE_FILTER_NEAREST,
            LIBLIUI_CORE_IMAGE_WRAP_CLAMP_TO_EDGE, 1);
        if (mipmap_image != nullptr) {
            const auto mipmap_result = render_material_image(
                mipmap_image, material_lod_spv, sizeof(material_lod_spv));
            const auto mipmap_pixel = pixel_at(mipmap_result, 16, 16);
            check(mipmap_pixel.r > 150 && mipmap_pixel.b > 150 &&
                      mipmap_pixel.g < 40,
                  "Image mipmap level 1 averages the checkerboard");
            libliui_core_image_destroy(mipmap_image);
        }

        libliui_core_material *uniform_material = nullptr;
        check(libliui_core_material_create(&helper, material_uniform_spv,
                                           sizeof(material_uniform_spv),
                                           &uniform_material) ==
                      LIBLIUI_RESULT_OK &&
                  uniform_material != nullptr,
              "material with uniform slots can be created");
        libliui_core_layer *uniform_layer = nullptr;
        check(libliui_core_layer_create(&helper, &uniform_layer) ==
                      LIBLIUI_RESULT_OK &&
                  uniform_layer != nullptr,
              "uniform material layer can be created");
        if (uniform_material != nullptr && uniform_layer != nullptr) {
            const float uniform_values[4] = {0.25f, 0.5f, 0.75f, 1.0f};
            check(libliui_core_material_set_uniform(
                      uniform_material, 0, uniform_values) ==
                      LIBLIUI_RESULT_OK,
                  "material uniform slot can be updated");
            check(libliui_core_material_set_uniform(
                      uniform_material, 4, uniform_values) ==
                      LIBLIUI_RESULT_INVALID_ARGUMENT,
                  "material uniform slots reject out-of-range slots");
            check(libliui_core_layer_set_material(uniform_layer,
                                                  uniform_material) ==
                      LIBLIUI_RESULT_OK,
                  "uniform material can be attached to a layer");
            const auto uniform_image = render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_begin_layer(&canvas, uniform_layer) ==
                          LIBLIUI_RESULT_OK,
                      "uniform material layer can begin");
                check(libliui_core_canvas_fill_path_paint(
                          &canvas, rect, &solid) == LIBLIUI_RESULT_OK,
                      "uniform material layer content can be drawn");
                check(libliui_core_canvas_end_layer(&canvas) ==
                          LIBLIUI_RESULT_OK,
                      "uniform material layer can end");
            });
            const auto uniform_pixel = pixel_at(uniform_image, 64, 64);
            check(near(uniform_pixel.r, 73) && near(uniform_pixel.g, 192) &&
                      near(uniform_pixel.b, 229) && uniform_pixel.a >= 240,
                  "material uniform slot reaches the shader");
        }
        if (uniform_layer != nullptr) {
            libliui_core_layer_destroy(uniform_layer);
        }
        if (uniform_material != nullptr) {
            libliui_core_material_destroy(uniform_material);
        }

        libliui_core_text_run text_run{};
        text_run.struct_size = sizeof(text_run);
        text_run.utf8 = "H";
        text_run.utf8_length = 1;
        text_run.style.struct_size = sizeof(text_run.style);
        text_run.style.size = 20.0f;
        text_run.style.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
        text_run.tag = 42;
        libliui_core_text *text_object = nullptr;
        check(libliui_core_text_create(&text_run, 1, 200.0f, &text_object) ==
                      LIBLIUI_RESULT_OK &&
                  text_object != nullptr,
              "text object can be created without a canvas");
        if (text_object != nullptr) {
            float max_width = 0.0f;
            check(libliui_core_text_get_max_width(text_object, &max_width) ==
                          LIBLIUI_RESULT_OK &&
                      near(static_cast<int>(max_width), 200),
                  "text object preserves max_width");
            const auto text_image = render([&](libliui_core_canvas &canvas) {
                libliui_core_text_layout measured{};
                measured.struct_size = sizeof(measured);
                check(libliui_core_text_measure(text_object, &canvas, &measured) ==
                              LIBLIUI_RESULT_OK &&
                          measured.width > 0.0f && measured.height > 0.0f &&
                          measured.line_count > 0,
                      "text object measures through the canvas");
                libliui_core_text_layout drawn{};
                drawn.struct_size = sizeof(drawn);
                check(libliui_core_text_draw(text_object, &canvas, 40.0f,
                                              40.0f, &drawn) ==
                              LIBLIUI_RESULT_OK &&
                          drawn.width > 0.0f,
                      "text object draws through the canvas");
                bool hit = false;
                std::uint32_t tag = 0;
                check(libliui_core_text_hit_test(text_object, &canvas, 1.0f,
                                                  drawn.height * 0.5f, &hit,
                                                  &tag) == LIBLIUI_RESULT_OK,
                      "text object hit-test runs");
                bool position_hit = false;
                std::uint32_t offset = 1;
                check(libliui_core_text_position(text_object, &canvas, 1.0f,
                                                 drawn.height * 0.5f,
                                                 &position_hit, &offset) ==
                              LIBLIUI_RESULT_OK &&
                          offset <= 1,
                      "text object position runs");
                int rect_count = 0;
                check(libliui_core_text_selection(text_object, &canvas, 0, 1,
                                                  count_text_rect,
                                                  &rect_count) ==
                              LIBLIUI_RESULT_OK &&
                          rect_count > 0,
                      "text object emits selection rectangles");
            });
            (void)text_image;
            libliui_core_text_destroy(text_object);
        }

        {
            libliui_text_style decorated{};
            decorated.struct_size = sizeof(decorated);
            decorated.flags =
                LIBLIUI_TEXT_STYLE_UNDERLINE |
                LIBLIUI_TEXT_STYLE_STRIKETHROUGH |
                LIBLIUI_TEXT_STYLE_OVERLINE;
            decorated.size = 48.0f;
            decorated.color = libliui_color{1.0f, 0.0f, 0.0f, 1.0f};
            libliui_core_text_metrics decorated_metrics{};
            decorated_metrics.struct_size = sizeof(decorated_metrics);
            check(libliui_core_canvas_text_metrics(
                      &helper, &decorated, &decorated_metrics) ==
                          LIBLIUI_RESULT_OK &&
                      decorated_metrics.ascent > 0.0f,
                  "decorated text metrics are available");
            const std::uint16_t decoration_face_index =
                fonts.face_for(U'H', 0, false);
            libliui::text::Face &decoration_face =
                fonts.face(decoration_face_index);
            const float decoration_font_scale =
                decorated.size /
                (decoration_face.upem > 0.0f ? decoration_face.upem
                                             : 1000.0f);
            float underline_offset =
                decorated_metrics.descent * 0.45f;
            float strikethrough_offset =
                -decorated.size * (6.0f / 21.0f);
            float overline_offset = -decorated_metrics.ascent;
            if (decoration_face.ft != nullptr &&
                decoration_face.ft->underline_thickness > 0) {
                underline_offset =
                    -static_cast<float>(
                        decoration_face.ft->underline_position) *
                    decoration_font_scale;
            }
            if (decoration_face.ft != nullptr &&
                decoration_face.ft->ascender > 0) {
                overline_offset =
                    -static_cast<float>(decoration_face.ft->ascender) *
                    decoration_font_scale;
            }
            if (decoration_face.hb != nullptr) {
                hb_position_t strike_offset = 0;
                hb_position_t strike_size = 0;
                if (hb_ot_metrics_get_position(
                        decoration_face.hb,
                        HB_OT_METRICS_TAG_STRIKEOUT_OFFSET,
                        &strike_offset) &&
                    hb_ot_metrics_get_position(
                        decoration_face.hb,
                        HB_OT_METRICS_TAG_STRIKEOUT_SIZE, &strike_size) &&
                    strike_size > 0) {
                    strikethrough_offset =
                        -static_cast<float>(strike_offset) *
                        decoration_font_scale;
                }
            }
            float decorated_width = 0.0f;
            check(libliui_core_canvas_measure_text(
                      &helper, " ", 1, &decorated, &decorated_width) ==
                          LIBLIUI_RESULT_OK &&
                      decorated_width > 0.0f,
                  "decorated whitespace has an advance");
            const auto decorated_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_draw_text(
                              &canvas, 20.0f, 80.0f, " ", 1, &decorated) ==
                              LIBLIUI_RESULT_OK,
                          "decorated legacy text draw succeeds");
                });
            auto has_decoration_pixel = [&](float expected_y) {
                const int x =
                    20 + static_cast<int>(decorated_width * 0.5f);
                const int center = static_cast<int>(std::lround(expected_y));
                for (int y = center - 2; y <= center + 2; ++y) {
                    const auto pixel = pixel_at(decorated_image, x, y);
                    if (pixel.a >= 40 && pixel.r > pixel.g + 40 &&
                        pixel.r > pixel.b + 40) {
                        return true;
                    }
                }
                return false;
            };
            check(has_decoration_pixel(80.0f + underline_offset),
                  "underline decoration uses font metrics when available");
            check(has_decoration_pixel(80.0f + strikethrough_offset),
                  "strikethrough decoration uses font metrics when available");
            check(has_decoration_pixel(80.0f + overline_offset),
                  "overline decoration uses font metrics when available");

            libliui_core_text_run decorated_run{};
            decorated_run.struct_size = sizeof(decorated_run);
            decorated_run.utf8 = " ";
            decorated_run.utf8_length = 1;
            decorated_run.style = decorated;
            decorated_run.tag = 9;
            libliui_core_text *decorated_text_object = nullptr;
            check(libliui_core_text_create(
                      &decorated_run, 1, 200.0f,
                      &decorated_text_object) == LIBLIUI_RESULT_OK &&
                      decorated_text_object != nullptr,
                  "decorated text object can be created");
            if (decorated_text_object != nullptr) {
                libliui_core_text_layout decorated_text_layout{};
                decorated_text_layout.struct_size =
                    sizeof(decorated_text_layout);
                check(libliui_core_text_measure(
                          decorated_text_object, &helper,
                          &decorated_text_layout) == LIBLIUI_RESULT_OK &&
                          decorated_text_layout.width > 0.0f,
                      "decorated text object measures");
                const auto decorated_text_image =
                    render([&](libliui_core_canvas &canvas) {
                        libliui_core_text_layout drawn{};
                        drawn.struct_size = sizeof(drawn);
                        check(libliui_core_text_draw(
                                  decorated_text_object, &canvas, 20.0f,
                                  20.0f, &drawn) == LIBLIUI_RESULT_OK,
                              "decorated text object draw succeeds");
                    });
                auto has_text_decoration_pixel = [&](float expected_y) {
                    const int x =
                        20 + static_cast<int>(
                                 decorated_text_layout.width * 0.5f);
                    const int center =
                        static_cast<int>(std::lround(expected_y));
                    for (int y = center - 2; y <= center + 2; ++y) {
                        const auto pixel =
                            pixel_at(decorated_text_image, x, y);
                        if (pixel.a >= 40 && pixel.r > pixel.g + 40 &&
                            pixel.r > pixel.b + 40) {
                            return true;
                        }
                    }
                    return false;
                };
                const float baseline = 20.0f + decorated_metrics.ascent;
                check(has_text_decoration_pixel(
                          baseline + underline_offset) &&
                          has_text_decoration_pixel(
                              baseline + strikethrough_offset) &&
                          has_text_decoration_pixel(
                              baseline + overline_offset),
                      "text object decorations follow per-font metrics");
                libliui_core_text_destroy(decorated_text_object);
            }

            libliui_text_style colored_decorated = decorated;
            colored_decorated.color =
                libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            colored_decorated.decoration_color =
                libliui_color{0.0f, 1.0f, 0.0f, 1.0f};
            colored_decorated.decoration_thickness = 6.0f;
            const auto colored_image =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_draw_text(
                              &canvas, 20.0f, 80.0f, " ", 1,
                              &colored_decorated) ==
                              LIBLIUI_RESULT_OK,
                          "colored decoration draw succeeds");
                });
            const int colored_x =
                20 + static_cast<int>(decorated_width * 0.5f);
            bool found_green = false;
            for (int y = static_cast<int>(
                             std::lround(80.0f + underline_offset)) -
                         2;
                 y <= static_cast<int>(
                          std::lround(80.0f + underline_offset)) +
                          3;
                 ++y) {
                const auto pixel = pixel_at(colored_image, colored_x, y);
                if (pixel.a >= 40 && pixel.g > pixel.r + 40 &&
                    pixel.g > pixel.b + 40) {
                    found_green = true;
                    break;
                }
            }
            check(found_green,
                  "decoration color overrides the text color");
            int green_rows = 0;
            for (int y = 0; y < static_cast<int>(colored_image.h); ++y) {
                const auto pixel = pixel_at(colored_image, colored_x, y);
                if (pixel.a >= 40 && pixel.g > pixel.r + 40 &&
                    pixel.g > pixel.b + 40) {
                    ++green_rows;
                }
            }
            check(green_rows >= 4,
                  "decoration thickness enlarges the decoration line");
        }

        {
            libliui_core_text_run outline_run{};
            outline_run.struct_size = sizeof(outline_run);
            outline_run.utf8 = "H";
            outline_run.utf8_length = 1;
            outline_run.style.struct_size = sizeof(outline_run.style);
            outline_run.style.size = 64.0f;
            outline_run.style.color =
                libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            outline_run.tag = 10;
            libliui_core_text *outline_text = nullptr;
            check(libliui_core_text_create(&outline_run, 1, 200.0f,
                                           &outline_text) ==
                          LIBLIUI_RESULT_OK &&
                      outline_text != nullptr,
                  "text outline source can be created");
            if (outline_text != nullptr) {
                bool outline_supported = false;
                check(libliui_core_text_outline_supported(
                          outline_text, &helper,
                          &outline_supported) == LIBLIUI_RESULT_OK &&
                          outline_supported,
                      "outline capability query accepts outline glyphs");
                check(libliui_core_text_outline_supported(
                          nullptr, &helper,
                          &outline_supported) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT,
                      "outline capability query rejects a null text");
                check(libliui_core_text_outline_supported(
                          outline_text, &helper, nullptr) ==
                          LIBLIUI_RESULT_INVALID_ARGUMENT,
                      "outline capability query rejects a null output");
                auto cpp_outline_text = libliui::core::Text::create(
                    "H",
                    libliui::core::TextStyle{.size = 64.0f},
                    200.0f);
                check(cpp_outline_text.has_value(),
                      "C++ Text outline query fixture can be created");
                if (cpp_outline_text) {
                    const auto cpp_canvas =
                        libliui::core::Canvas::from_native(&helper);
                    const auto cpp_supported =
                        cpp_outline_text->outline_supported(cpp_canvas);
                    check(cpp_supported && *cpp_supported,
                          "C++ outline_supported reports outline glyphs");
                }
                libliui_core_path *outline_path = nullptr;
                check(libliui_core_path_create(&outline_path) ==
                              LIBLIUI_RESULT_OK &&
                          outline_path != nullptr,
                      "text outline Path can be created");
                if (outline_path != nullptr) {
                    check(libliui_core_text_outline(
                              outline_text, &helper, 40.0f, 40.0f,
                              outline_path) == LIBLIUI_RESULT_OK,
                          "Text outline replaces the Path geometry");
                    libliui_rect outline_bounds{};
                    libliui_core_text_layout outline_layout{};
                    outline_layout.struct_size = sizeof(outline_layout);
                    check(libliui_core_text_measure(
                              outline_text, &helper, &outline_layout) ==
                              LIBLIUI_RESULT_OK,
                          "Text outline source measures");
                    check(libliui_core_path_bounds(
                              outline_path, &outline_bounds) ==
                              LIBLIUI_RESULT_OK &&
                              outline_bounds.width > 10.0f &&
                              outline_bounds.height > 10.0f &&
                              outline_bounds.x >= 40.0f &&
                              outline_bounds.y >= 40.0f &&
                              outline_bounds.x + outline_bounds.width <=
                                  40.0f + outline_layout.width + 1.0f &&
                              outline_bounds.y + outline_bounds.height <=
                                  40.0f + outline_layout.height + 1.0f,
                          "Text outline has glyph geometry inside the paragraph box");
                    const auto outline_image =
                        render([&](libliui_core_canvas &canvas) {
                            check(libliui_core_canvas_fill_path(
                                      &canvas, outline_path,
                                      libliui_color{1.0f, 0.0f, 0.0f, 1.0f}) ==
                                      LIBLIUI_RESULT_OK,
                                  "Text outline can be filled as a Path");
                        });
                    const auto pixels = outline_image.pixels();
                    int lit = 0;
                    for (std::size_t i = 3; i < pixels.size(); i += 4) {
                        if (pixels[i] > 0) {
                            ++lit;
                        }
                    }
                    check(lit > 100,
                          "Text outline fill produces visible pixels");
                    libliui_core_path_destroy(outline_path);
                }
                libliui_core_text_destroy(outline_text);
            }
        }

        {
            libliui_core_text_run emoji_run{};
            emoji_run.struct_size = sizeof(emoji_run);
            emoji_run.utf8 = "\xF0\x9F\x98\x80";
            emoji_run.utf8_length = 4;
            emoji_run.style.struct_size = sizeof(emoji_run.style);
            emoji_run.style.size = 32.0f;
            emoji_run.style.color =
                libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            libliui_core_text *emoji_text = nullptr;
            check(libliui_core_text_create(&emoji_run, 1, 200.0f,
                                           &emoji_text) ==
                          LIBLIUI_RESULT_OK &&
                      emoji_text != nullptr,
                  "emoji outline query fixture can be created");
            if (emoji_text != nullptr) {
                bool emoji_supported = true;
                check(libliui_core_text_outline_supported(
                          emoji_text, &helper, &emoji_supported) ==
                          LIBLIUI_RESULT_OK,
                      "emoji outline capability query succeeds");
                libliui_core_path *emoji_path = nullptr;
                check(libliui_core_path_create(&emoji_path) ==
                              LIBLIUI_RESULT_OK &&
                          emoji_path != nullptr,
                      "emoji outline Path can be created");
                if (emoji_path != nullptr) {
                    const libliui_rect marker{1.0f, 2.0f, 5.0f, 6.0f};
                    check(libliui_core_path_rect(emoji_path, marker) ==
                              LIBLIUI_RESULT_OK,
                          "emoji outline Path can hold a marker");
                    const libliui_result outline_result =
                        libliui_core_text_outline(
                            emoji_text, &helper, 10.0f, 10.0f,
                            emoji_path);
                    check(emoji_supported
                              ? outline_result == LIBLIUI_RESULT_OK
                              : outline_result ==
                                    LIBLIUI_RESULT_UNSUPPORTED,
                          "outline capability query matches outline result");
                    if (!emoji_supported) {
                        libliui_rect unchanged{};
                        check(libliui_core_path_bounds(
                                  emoji_path, &unchanged) ==
                                  LIBLIUI_RESULT_OK &&
                                  unchanged.x == marker.x &&
                                  unchanged.y == marker.y &&
                                  unchanged.width == marker.width &&
                                  unchanged.height == marker.height,
                              "unsupported outline leaves the Path unchanged");
                    }
                    libliui_core_text_layout fallback_layout{};
                    fallback_layout.struct_size =
                        sizeof(fallback_layout);
                    const auto emoji_image = render(
                        [&](libliui_core_canvas &canvas) {
                            check(libliui_core_text_draw(
                                      emoji_text, &canvas, 10.0f, 10.0f,
                                      &fallback_layout) == LIBLIUI_RESULT_OK,
                                  "text_draw remains the emoji fallback");
                        });
                    int visible = 0;
                    int chromatic = 0;
                    for (int y = 0; y < static_cast<int>(emoji_image.h); ++y) {
                        for (int x = 0; x < static_cast<int>(emoji_image.w); ++x) {
                            const Pixel pixel = pixel_at(emoji_image, x, y);
                            if (pixel.a <= 16) continue;
                            ++visible;
                            const int high = std::max(
                                pixel.r, std::max(pixel.g, pixel.b));
                            const int low = std::min(
                                pixel.r, std::min(pixel.g, pixel.b));
                            if (high - low > 24) ++chromatic;
                        }
                    }
                    check(visible > 32 && chromatic > 8,
                          "color glyph fallback renders real multicolor texture pixels");
                    libliui_core_path_destroy(emoji_path);
                }
                libliui_core_text_destroy(emoji_text);
            }
        }

        {
            libliui_core_text_run hole_run{};
            hole_run.struct_size = sizeof(hole_run);
            hole_run.utf8 = "O";
            hole_run.utf8_length = 1;
            hole_run.style.struct_size = sizeof(hole_run.style);
            hole_run.style.size = 64.0f;
            hole_run.style.color =
                libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            libliui_core_text *hole_text = nullptr;
            libliui_core_path *hole_path = nullptr;
            check(libliui_core_text_create(&hole_run, 1, 200.0f,
                                           &hole_text) ==
                          LIBLIUI_RESULT_OK &&
                      hole_text != nullptr &&
                      libliui_core_path_create(&hole_path) ==
                          LIBLIUI_RESULT_OK &&
                      hole_path != nullptr,
                  "text outline counter fixture can be created");
            if (hole_text != nullptr && hole_path != nullptr) {
                check(libliui_core_text_outline(
                          hole_text, &helper, 40.0f, 40.0f, hole_path) ==
                          LIBLIUI_RESULT_OK,
                      "text outline with a counter is emitted");
                libliui_rect hole_bounds{};
                check(libliui_core_path_bounds(hole_path, &hole_bounds) ==
                              LIBLIUI_RESULT_OK &&
                          hole_bounds.width > 10.0f &&
                          hole_bounds.height > 10.0f,
                      "text outline with a counter has bounds");
                if (hole_bounds.width > 10.0f &&
                    hole_bounds.height > 10.0f) {
                    const auto hole_image =
                        render([&](libliui_core_canvas &canvas) {
                            check(libliui_core_canvas_fill_path(
                                      &canvas, hole_path,
                                      libliui_color{1.0f, 0.0f, 0.0f, 1.0f}) ==
                                      LIBLIUI_RESULT_OK,
                                  "text outline counter fill succeeds");
                        });
                    const auto hole_center = pixel_at(
                        hole_image,
                        static_cast<int>(std::lround(
                            hole_bounds.x + hole_bounds.width * 0.5f)),
                        static_cast<int>(std::lround(
                            hole_bounds.y + hole_bounds.height * 0.5f)));
                    check(hole_center.a < 20,
                          "text outline preserves a non-zero fill counter");
                }
                libliui_core_path_destroy(hole_path);
            }
            libliui_core_text_destroy(hole_text);
        }

        auto render_color = [&](libliui::gfx::OutputColorSpace space,
                                libliui_color color,
                                bool working_linear = false) {
            std::vector<libliui::gfx::Prim> prims;
            painter.capture(
                prims, 1.0f, [&](libliui::ui::Painter &p) {
                    libliui_core_canvas canvas{};
                    canvas.painter = &p;
                    canvas.renderer = &renderer;
                    canvas.path_masks = &masks;
                    canvas.width = static_cast<float>(kWidth);
                    canvas.height = static_cast<float>(kHeight);
                    canvas.scale = 1.0f;
                    canvas.active = true;
                    check(libliui_core_canvas_fill_rect(
                              &canvas,
                              libliui_rect{0.0f, 0.0f,
                                           static_cast<float>(kWidth),
                                           static_cast<float>(kHeight)},
                              color, 0.0f) == LIBLIUI_RESULT_OK,
                          "color pipeline fill succeeds");
                });
            return renderer.render_offscreen_color(
                kWidth, kHeight, prims, space, working_linear);
        };
        auto color_pixel = [](const std::vector<float> &pixels, int x,
                              int y) {
            const std::size_t index =
                (static_cast<std::size_t>(y) * kWidth + x) * 4;
            return std::array<float, 4>{
                pixels[index], pixels[index + 1], pixels[index + 2],
                pixels[index + 3]};
        };
        const libliui_color gray{0.5f, 0.5f, 0.5f, 1.0f};
        const auto srgb_pixels =
            render_color(libliui::gfx::OutputColorSpace::srgb, gray);
        const auto srgb_pixel = color_pixel(srgb_pixels, 64, 64);
        check(std::abs(srgb_pixel[0] - 0.5f) < 0.002f &&
                  std::abs(srgb_pixel[3] - 1.0f) < 0.002f,
              "sRGB shader output is unchanged");
        const auto scrgb_pixels = render_color(
            libliui::gfx::OutputColorSpace::scrgb_linear, gray);
        const auto scrgb_pixel = color_pixel(scrgb_pixels, 64, 64);
        check(std::abs(scrgb_pixel[0] - 0.5431294f) < 0.002f &&
                  std::abs(scrgb_pixel[3] - 1.0f) < 0.002f,
              "scRGB shader output uses linear 203-nit encoding");
        const auto pq_pixels = render_color(
            libliui::gfx::OutputColorSpace::bt2100_pq, gray);
        const auto pq_pixel = color_pixel(pq_pixels, 64, 64);
        check(std::abs(pq_pixel[0] - 0.4270190f) < 0.002f,
              "BT.2100 PQ shader output");
        const auto p3_pixels = render_color(
            libliui::gfx::OutputColorSpace::display_p3, gray);
        const auto p3_pixel = color_pixel(p3_pixels, 64, 64);
        check(std::abs(p3_pixel[0] - 0.4962272f) < 0.002f,
              "Display P3 shader output");
        const auto alpha_pixels = render_color(
            libliui::gfx::OutputColorSpace::scrgb_linear,
            libliui_color{0.5f, 0.5f, 0.5f, 0.5f});
        const auto alpha_pixel = color_pixel(alpha_pixels, 64, 64);
        check(std::abs(alpha_pixel[0] - 0.2715647f) < 0.002f &&
                  std::abs(alpha_pixel[3] - 0.5f) < 0.002f,
              "scRGB output keeps premultiplied alpha");
        const auto linear_scrgb_pixel = color_pixel(
            render_color(libliui::gfx::OutputColorSpace::scrgb_linear,
                         gray, true),
            64, 64);
        check(std::abs(linear_scrgb_pixel[0] - 0.5431294f) < 0.002f,
              "linear working space produces scRGB output");
        const auto linear_pq_pixel = color_pixel(
            render_color(libliui::gfx::OutputColorSpace::bt2100_pq,
                         gray, true),
            64, 64);
        check(std::abs(linear_pq_pixel[0] - 0.4270190f) < 0.002f,
              "linear working space produces BT.2100 PQ output");
        const auto linear_p3_pixel = color_pixel(
            render_color(libliui::gfx::OutputColorSpace::display_p3,
                         gray, true),
            64, 64);
        check(std::abs(linear_p3_pixel[0] - 0.4962272f) < 0.002f,
              "linear working space produces Display P3 output");

        const std::uint8_t p3_texture_pixels[16] = {
            128, 64, 64, 255, 128, 64, 64, 255,
            128, 64, 64, 255, 128, 64, 64, 255};
        libliui_core_texture_desc p3_texture_desc{};
        p3_texture_desc.struct_size = sizeof(p3_texture_desc);
        p3_texture_desc.width = 2;
        p3_texture_desc.height = 2;
        p3_texture_desc.color_space =
            LIBLIUI_CORE_COLOR_SPACE_DISPLAY_P3;
        p3_texture_desc.pixel_format =
            LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM;
        p3_texture_desc.pixels = p3_texture_pixels;
        libliui_core_texture *p3_texture = nullptr;
        check(libliui_core_canvas_create_texture_ex(
                  &helper, &p3_texture_desc, &p3_texture) ==
                      LIBLIUI_RESULT_OK &&
                  p3_texture != nullptr,
              "Display P3 texture can be created");
        if (p3_texture != nullptr) {
            std::vector<libliui::gfx::Prim> texture_prims;
            painter.capture(
                texture_prims, 1.0f, [&](libliui::ui::Painter &p) {
                    libliui_core_canvas canvas{};
                    canvas.painter = &p;
                    canvas.renderer = &renderer;
                    canvas.path_masks = &masks;
                    canvas.width = static_cast<float>(kWidth);
                    canvas.height = static_cast<float>(kHeight);
                    canvas.scale = 1.0f;
                    canvas.active = true;
                    check(libliui_core_canvas_draw_texture(
                              &canvas, p3_texture,
                              libliui_rect{
                                  0.0f, 0.0f,
                                  static_cast<float>(kWidth),
                                  static_cast<float>(kHeight)},
                              libliui_color{1.0f, 1.0f, 1.0f, 1.0f},
                              0.0f, 0.0f) == LIBLIUI_RESULT_OK,
                          "Display P3 texture draw succeeds");
                });
            const auto p3_target_pixels = renderer.render_offscreen_color(
                kWidth, kHeight, texture_prims,
                libliui::gfx::OutputColorSpace::display_p3, true);
            const auto p3_target_center =
                color_pixel(p3_target_pixels, 64, 64);
            check(std::abs(p3_target_center[0] -
                           (128.0f / 255.0f)) < 0.01f &&
                      std::abs(p3_target_center[1] -
                               (64.0f / 255.0f)) < 0.01f,
                  "Display P3 texture round-trips through P3 output");
            const auto sdr_pixels = renderer.render_offscreen_color(
                kWidth, kHeight, texture_prims,
                libliui::gfx::OutputColorSpace::srgb, true);
            const auto sdr_center = color_pixel(sdr_pixels, 64, 64);
            const auto expected_srgb =
                libliui::gfx::decode_output_color(
                    {128.0f / 255.0f, 64.0f / 255.0f,
                     64.0f / 255.0f},
                    libliui::gfx::OutputColorSpace::display_p3);
            check(std::abs(sdr_center[0] - expected_srgb[0]) < 0.01f &&
                      std::abs(sdr_center[1] - expected_srgb[1]) < 0.01f,
                  "Display P3 texture converts to sRGB working space");
            libliui_core_texture_destroy(p3_texture);
        }
        libliui_core_texture_desc bad_texture = p3_texture_desc;
        bad_texture.color_space = 99;
        libliui_core_texture *bad_texture_handle = nullptr;
        check(libliui_core_canvas_create_texture_ex(
                  &helper, &bad_texture, &bad_texture_handle) ==
                      LIBLIUI_RESULT_INVALID_ARGUMENT &&
                  bad_texture_handle == nullptr,
              "texture descriptor rejects unknown color spaces");
        const std::uint16_t half_pixels[16] = {
            0x3C00, 0x3C00, 0x3C00, 0x3C00,
            0x3C00, 0x3C00, 0x3C00, 0x3C00,
            0x3C00, 0x3C00, 0x3C00, 0x3C00,
            0x3C00, 0x3C00, 0x3C00, 0x3C00};
        libliui_core_texture_desc float_texture_desc = p3_texture_desc;
        float_texture_desc.color_space =
            LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020;
        float_texture_desc.pixel_format =
            LIBLIUI_CORE_PIXEL_FORMAT_RGBA16_SFLOAT;
        float_texture_desc.pixels = half_pixels;
        libliui_core_texture *float_texture = nullptr;
        check(libliui_core_canvas_create_texture_ex(
                  &helper, &float_texture_desc, &float_texture) ==
                      LIBLIUI_RESULT_OK &&
                  float_texture != nullptr,
              "RGBA16F linear texture can be created");
        if (float_texture != nullptr) {
            libliui_core_texture_destroy(float_texture);
        }

        libliui_core_image_desc p3_image_desc{};
        p3_image_desc.struct_size = sizeof(p3_image_desc);
        p3_image_desc.width = 2;
        p3_image_desc.height = 2;
        p3_image_desc.color_space =
            LIBLIUI_CORE_COLOR_SPACE_DISPLAY_P3;
        p3_image_desc.pixel_format =
            LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM;
        p3_image_desc.filter = LIBLIUI_CORE_IMAGE_FILTER_LINEAR;
        p3_image_desc.pixels = p3_texture_pixels;
        libliui_core_image *p3_image = nullptr;
        check(libliui_core_image_create_ex(
                  &helper, &p3_image_desc, &p3_image) ==
                      LIBLIUI_RESULT_OK &&
                  p3_image != nullptr,
              "Display P3 Image can be created");
        if (p3_image != nullptr) {
            libliui_core_paint p3_paint{};
            p3_paint.struct_size = sizeof(p3_paint);
            p3_paint.kind = LIBLIUI_CORE_PAINT_IMAGE;
            p3_paint.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
            p3_paint.image_object = p3_image;
            p3_paint.x0 = 0.0f;
            p3_paint.y0 = 0.0f;
            p3_paint.x1 = static_cast<float>(kWidth);
            p3_paint.y1 = static_cast<float>(kHeight);
            const auto p3_image_render =
                render([&](libliui_core_canvas &canvas) {
                    check(libliui_core_canvas_fill_path_paint(
                              &canvas, rect, &p3_paint) ==
                              LIBLIUI_RESULT_OK,
                          "Display P3 Image paint succeeds");
                });
            const auto image_center = pixel_at(p3_image_render, 64, 64);
            const auto expected_srgb =
                libliui::gfx::decode_output_color(
                    {128.0f / 255.0f, 64.0f / 255.0f,
                     64.0f / 255.0f},
                    libliui::gfx::OutputColorSpace::display_p3);
            check(near(image_center.r,
                       static_cast<int>(std::lround(
                           expected_srgb[0] * 255.0f)),
                       4) &&
                      near(image_center.g,
                           static_cast<int>(std::lround(
                               expected_srgb[1] * 255.0f)),
                           4),
                  "Display P3 Image converts to sRGB in SDR rendering");
            libliui_core_image_destroy(p3_image);
        }

        constexpr std::string_view cache_icon_name =
            "libliui-cache-replacement-test";
        constexpr std::string_view full_icon_svg =
            R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24"><rect x="0" y="0" width="24" height="24" fill="#ffffff"/></svg>)";
        constexpr std::string_view inset_icon_svg =
            R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24"><rect x="6" y="6" width="12" height="12" fill="#ffffff"/></svg>)";
        const auto draw_test_icon = [&](std::string_view svg) {
            check(libliui_core_register_icon(
                      cache_icon_name.data(),
                      static_cast<std::uint32_t>(cache_icon_name.size()),
                      svg.data(),
                      static_cast<std::uint32_t>(svg.size())) ==
                      LIBLIUI_RESULT_OK,
                  "cache replacement icon can be registered");
            return render([&](libliui_core_canvas &canvas) {
                check(libliui_core_canvas_draw_icon(
                          &canvas, cache_icon_name.data(),
                          static_cast<std::uint32_t>(
                              cache_icon_name.size()),
                          libliui_rect{16.0f, 16.0f, 96.0f, 96.0f},
                          libliui_color{1.0f, 1.0f, 1.0f, 1.0f}) ==
                          LIBLIUI_RESULT_OK,
                      "cache replacement icon draws");
            });
        };
        const auto full_icon_image = draw_test_icon(full_icon_svg);
        const auto full_icon_corner = pixel_at(full_icon_image, 32, 32);
        const auto full_icon_center = pixel_at(full_icon_image, 64, 64);
        check(full_icon_corner.a >= 250 && full_icon_center.a >= 250,
              "first icon raster fills the draw rect");
        const auto inset_icon_image = draw_test_icon(inset_icon_svg);
        const auto inset_icon_corner = pixel_at(inset_icon_image, 32, 32);
        const auto inset_icon_center = pixel_at(inset_icon_image, 64, 64);
        check(inset_icon_corner.a < 40 && inset_icon_center.a >= 250,
              "replaced icon invalidates the cached rasterization");
        check(libliui_core_unregister_icon(
                  cache_icon_name.data(),
                  static_cast<std::uint32_t>(cache_icon_name.size())) ==
                  LIBLIUI_RESULT_OK,
              "cache replacement icon can be unregistered");

        {
            const auto make_geometry = [] {
                libliui::geom::Path path;
                (void)path.move_to(23.0, 31.0);
                (void)path.line_to(97.0, 37.0);
                (void)path.line_to(73.0, 91.0);
                (void)path.line_to(41.0, 67.0);
                (void)path.close();
                return path;
            };
            const auto first_path = make_geometry();
            const auto second_path = make_geometry();
            const auto first_mask = masks.get(first_path, 1.0);
            const auto second_mask = masks.get(second_path, 1.0);
            check(first_mask.has_value() && second_mask.has_value() &&
                      first_mask->texture == second_mask->texture,
                  "recreated identical path geometry shares the cached mask");
        }

        libliui_core_path_destroy(rect);

    } catch (const std::exception &error) {
        std::fprintf(stderr, "exception: %s\n", error.what());
        return 1;
    }
    if (failures != 0) {
        return 1;
    }
    std::printf("Canvas Core offscreen pixel test passed\n");
    return 0;
}
