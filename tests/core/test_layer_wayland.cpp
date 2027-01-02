// Public-API functional test for libliui_core_window_create_layer.
// Run inside an isolated KWin session (see test_layer_wayland.py).

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/window.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Window;

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

struct CaptureResult {
    bool called = false;
    uint32_t width = 0;
    uint32_t height = 0;
    bool center_green = false;
};

void LIBLIUI_CALL on_capture(void *userdata, const uint8_t *bgra,
                             uint32_t width, uint32_t height) {
    auto *result = static_cast<CaptureResult *>(userdata);
    result->called = true;
    result->width = width;
    result->height = height;
    result->center_green = false;
    if (bgra == nullptr || width == 0 || height == 0) {
        return;
    }
    const uint32_t cx = width / 2;
    const uint32_t cy = height / 2;
    const uint8_t *pixel = bgra + (static_cast<size_t>(cy) * width + cx) * 4;
    // Premultiplied BGRA8: pure (0, 1, 0, 1) -> B=0, G=255, R=0, A=255.
    result->center_green = pixel[0] < 8 && pixel[1] > 247 &&
                           pixel[2] < 8 && pixel[3] > 247;
}

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        }
    }

    libliui_core_layer_window_desc init_desc{};
    libliui_core_layer_window_desc_init(&init_desc);
    check(init_desc.struct_size == sizeof(init_desc),
          "desc_init sets struct_size");
    check(init_desc.layer == LIBLIUI_CORE_LAYER_ROLE_TOP,
          "desc_init defaults to top layer");
    check(init_desc.keyboard_interactivity == LIBLIUI_CORE_LAYER_KEYBOARD_NONE,
          "desc_init defaults keyboard interactivity to none");

    libliui_core_window_desc init_win{};
    init_win.struct_size = sizeof(init_win);
    init_win.width = 320;
    init_win.height = 120;
    libliui_core_window *raw_null = reinterpret_cast<libliui_core_window *>(1);
    check(libliui_core_window_create_layer(nullptr, &init_desc, &init_win,
                                           nullptr, &raw_null) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT &&
              raw_null == nullptr,
          "create_layer rejects a null application");

    auto application = Application::create(Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "layer test requires Wayland\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    libliui_core_application *raw_app = application->native_handle();

    auto expect_arg_error = [&](libliui_core_layer_window_desc d,
                                libliui_core_window_desc w,
                                const char *message) {
        libliui_core_window *handle = nullptr;
        const libliui_result r = libliui_core_window_create_layer(
            raw_app, &d, &w, nullptr, &handle);
        check(r == LIBLIUI_RESULT_INVALID_ARGUMENT && handle == nullptr,
              message);
    };

    {
        libliui_core_layer_window_desc d{};
        libliui_core_layer_window_desc_init(&d);
        d.layer = 99;
        expect_arg_error(d, init_win, "invalid layer level is rejected");
        d = init_desc;
        d.anchors = 1u << 10;
        expect_arg_error(d, init_win, "invalid anchor bits are rejected");
        d = init_desc;
        d.keyboard_interactivity = 99;
        expect_arg_error(d, init_win, "invalid keyboard interactivity is rejected");
        d = init_desc;
        d.name_space = "bad\0name";
        d.name_space_length = 8;
        expect_arg_error(d, init_win, "embedded NUL in namespace is rejected");
        d = init_desc;
        d.output_name = "libliui-no-such-output";
        d.output_name_length = 23;
        expect_arg_error(d, init_win, "unknown output name is rejected");
        d = init_desc;
        libliui_core_window_desc w = init_win;
        w.width = 0;
        expect_arg_error(d, w, "zero width is rejected");
    }

    int frame_count = 0;
    int pointer_press_count = 0;
    float last_press_x = 0.0f;
    float last_press_y = 0.0f;
    std::uint32_t content_w = 320;
    std::uint32_t content_h = 120;
    (void)frame_count;

    Window::Callbacks callbacks;
    callbacks.frame = [&](Canvas &canvas) {
        ++frame_count;
        (void)canvas.fill_rect(
            {0.0f, 0.0f, static_cast<float>(content_w),
             static_cast<float>(content_h)},
            {0.0f, 1.0f, 0.0f, 1.0f});
    };
    callbacks.pointer = [&](const libliui::core::PointerEvent &event) {
        if (event.type == libliui::core::PointerEventType::press) {
            ++pointer_press_count;
            last_press_x = event.x;
            last_press_y = event.y;
        }
    };

    Window::LayerOptions layer_options;
    layer_options.layer = LIBLIUI_CORE_LAYER_ROLE_OVERLAY;
    layer_options.anchors = LIBLIUI_CORE_LAYER_ANCHOR_TOP |
                            LIBLIUI_CORE_LAYER_ANCHOR_LEFT;
    layer_options.margin_top = 40;
    layer_options.margin_left = 60;
    layer_options.exclusive_zone = -1;
    layer_options.keyboard_interactivity = LIBLIUI_CORE_LAYER_KEYBOARD_NONE;
    layer_options.name_space = "libliui-layer-test";

    auto created = Window::create_layer(
        *application, layer_options,
        Window::Options{.width = 320, .height = 120, .title = "layer test"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "layer window creation failed: code=%d\n",
                     created.error().code);
        return 1;
    }
    std::optional<Window> layer_window;
    layer_window.emplace(std::move(*created));

    const auto initial_state = layer_window->state();
    check(initial_state.has_value(), "layer window state query succeeds");
    if (initial_state) {
        check(!initial_state->client_side_decorations,
              "layer window has no client-side decorations");
        check(initial_state->width == 320 && initial_state->height == 120,
              "layer window initial size matches request");
    }

    check(libliui_core_window_set_title(layer_window->native_handle(), "x", 1) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "set_title returns UNSUPPORTED for layer window");
    check(layer_window->set_app_id("test").has_value() == false &&
              libliui_core_window_set_app_id(layer_window->native_handle(), "a", 1) ==
                  LIBLIUI_RESULT_UNSUPPORTED,
          "set_app_id returns UNSUPPORTED for layer window");
    check(libliui_core_window_set_min_size(layer_window->native_handle(), 10, 10) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "set_min_size returns UNSUPPORTED");
    check(libliui_core_window_set_shadow(layer_window->native_handle(), 10, 2) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "set_shadow returns UNSUPPORTED");
    check(libliui_core_window_minimize(layer_window->native_handle()) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "minimize returns UNSUPPORTED");
    check(libliui_core_window_toggle_maximize(layer_window->native_handle()) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "toggle_maximize returns UNSUPPORTED");
    check(libliui_core_window_move(layer_window->native_handle()) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "move returns UNSUPPORTED");
    check(libliui_core_window_resize(layer_window->native_handle(),
                                     LIBLIUI_CORE_WINDOW_RESIZE_EDGE_TOP) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "resize returns UNSUPPORTED");
    check(libliui_core_window_show_menu(layer_window->native_handle(), 0, 0) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "show_menu returns UNSUPPORTED");
    check(libliui_core_window_set_fullscreen(layer_window->native_handle(), true) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "set_fullscreen returns UNSUPPORTED");
    check(libliui_core_window_request_activation(
              layer_window->native_handle(), nullptr, 0) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "request_activation returns UNSUPPORTED");
    check(libliui_core_window_set_decoration_mode(
              layer_window->native_handle(),
              LIBLIUI_CORE_DECORATION_SERVER_SIDE) == LIBLIUI_RESULT_UNSUPPORTED,
          "set_decoration_mode returns UNSUPPORTED");
    check(!layer_window->popup_position().has_value() &&
              layer_window->popup_position().error().code ==
                  LIBLIUI_RESULT_INVALID_STATE,
          "popup_position returns INVALID_STATE for layer window");

    // Multi-instance and sibling destruction: create a second layer window on
    // the bottom-right of TOP layer, then destroy it without affecting the first.
    Window::LayerOptions second_options;
    second_options.layer = LIBLIUI_CORE_LAYER_ROLE_TOP;
    second_options.anchors = LIBLIUI_CORE_LAYER_ANCHOR_BOTTOM |
                             LIBLIUI_CORE_LAYER_ANCHOR_RIGHT;
    second_options.exclusive_zone = 0;
    second_options.name_space = "libliui-layer-test-2";
    auto second = Window::create_layer(
        *application, second_options,
        Window::Options{.width = 200, .height = 80, .title = ""});
    check(second.has_value(), "second layer window creates");
    if (second) {
        std::optional<Window> second_window;
        second_window.emplace(std::move(*second));
        second_window.reset();
        check(layer_window->state().has_value(),
              "first layer window survives sibling destruction");
    }

    // Pointer injection uses the same callbacks as compositor input.
    const libliui_core_pointer_event press_event{
        .struct_size = sizeof(libliui_core_pointer_event),
        .type = LIBLIUI_CORE_POINTER_PRESS,
        .button = LIBLIUI_CORE_POINTER_BUTTON_LEFT,
        .mods = 0,
        .x = 50.0f,
        .y = 40.0f,
        .scroll_x = 0.0f,
        .scroll_y = 0.0f,
        .time = 1,
    };
    check(libliui_core_window_inject_pointer(layer_window->native_handle(),
                                             &press_event) ==
              LIBLIUI_RESULT_OK &&
              pointer_press_count == 1 && last_press_x == 50.0f &&
              last_press_y == 40.0f,
          "pointer injection reaches layer window callback");

    // Output geometry enumeration + explicit output_name placement.
    const auto output_count = application->output_count();
    check(output_count.has_value() && *output_count >= 1,
          "application reports at least one Wayland output");
    if (output_count && *output_count >= 1) {
        const auto geo = application->output_geometry(0);
        check(geo.has_value() && geo->width > 0 && geo->height > 0 &&
                  geo->scale >= 1,
              "output_geometry returns logical dimensions and scale");
        const auto name0 = application->output_name(0);
        check(name0.has_value() && !name0->empty(),
              "output_name returns non-empty wl_output name");
        if (name0 && !name0->empty()) {
            Window::LayerOptions explicit_output;
            explicit_output.layer = LIBLIUI_CORE_LAYER_ROLE_TOP;
            explicit_output.anchors = LIBLIUI_CORE_LAYER_ANCHOR_TOP |
                                      LIBLIUI_CORE_LAYER_ANCHOR_LEFT;
            explicit_output.margin_left = 16;
            explicit_output.margin_top = 16;
            explicit_output.output_name = std::string(*name0);
            auto placed = Window::create_layer(
                *application, explicit_output,
                Window::Options{.width = 120, .height = 60, .title = ""});
            check(placed.has_value(),
                  "layer window accepts explicit output_name from enumeration");
            if (placed) {
                std::optional<Window> placed_window;
                placed_window.emplace(std::move(*placed));
                placed_window.reset();
            }
        }
    }

    // Stage rendering/size verification on the event loop.
    std::vector<libliui::core::EventSource> timers;
    CaptureResult capture1;
    CaptureResult capture2;
    bool requested_capture1 = false;
    bool requested_resize = false;
    bool saw_resized = false;

    if (auto t = application->add_timer(
            std::chrono::milliseconds(250), std::chrono::milliseconds(0), [&] {
                if (!requested_capture1) {
                    requested_capture1 = true;
                    libliui_core_window_capture_next_async(
                        layer_window->native_handle(), on_capture, &capture1);
                }
            })) {
        timers.push_back(std::move(*t));
    }

    if (auto t = application->add_timer(
            std::chrono::milliseconds(100), std::chrono::milliseconds(100), [&] {
                if (capture1.called && !requested_resize) {
                    requested_resize = true;
                    check(capture1.width == 320 && capture1.height == 120,
                          "initial capture has requested size");
                    check(capture1.center_green,
                          "initial frame renders expected color");
                    libliui_core_window_set_size(layer_window->native_handle(),
                                                 400, 160);
                }
                if (requested_resize && !saw_resized) {
                    const auto state = layer_window->state();
                    if (state && state->width == 400 && state->height == 160) {
                        saw_resized = true;
                        content_w = 400;
                        content_h = 160;
                        (void)layer_window->request_frame();
                        libliui_core_window_capture_next_async(
                            layer_window->native_handle(), on_capture, &capture2);
                    }
                }
                if (capture2.called) {
                    check(capture2.width == 400 && capture2.height == 160,
                          "resized capture has new size");
                    check(capture2.center_green,
                          "resized frame renders expected color");
                    (void)application->stop();
                }
            })) {
        timers.push_back(std::move(*t));
    }

    bool timed_out = false;
    if (auto t = application->add_timer(
            std::chrono::milliseconds(8000), std::chrono::milliseconds(0),
            [&] {
                timed_out = true;
                (void)application->stop();
            })) {
        timers.push_back(std::move(*t));
    }

    auto run_result = application->run();
    timers.clear();
    check(run_result.has_value(), "event loop returns cleanly");
    check(!timed_out, "layer window test did not time out");
    check(capture1.called && capture2.called, "both captures completed");

    layer_window.reset();
    if (failures != 0) {
        std::fprintf(stderr, "layer-shell test failed: %d failures\n", failures);
        return 1;
    }
    std::printf("layer-shell Wayland test passed\n");
    return 0;
}
