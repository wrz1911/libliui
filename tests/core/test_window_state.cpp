#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "internal.hpp"
#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Window;
using libliui::core::WindowState;

struct Results {
    bool min_size = false;
    bool set_size = false;
    bool toggle_maximize = false;
    bool app_id = false;
    bool icon_name = false;
    bool icon_pixels = false;
    bool activation = false;
    bool decoration_mode = false;
    bool shadow = false;
    bool transparent = false;
    bool server_decorations = false;
    bool client_decorations = false;
    int shadow_margin = -1;
    bool shadow_decoration_known = false;
    bool shadow_client_side = false;
    std::optional<WindowState> state;
    std::optional<WindowState> sized_state;
    std::optional<WindowState> maximized_state;
    std::optional<WindowState> restored_state;
    std::optional<WindowState> fullscreen_state;
    std::optional<WindowState> fullscreen_restored_state;
    std::optional<WindowState> tiled_state;
};

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    std::optional<float> expected_scale;
    bool require_server_decorations = false;
    bool wait_tiled = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--require-wayland") {
            require_wayland = true;
        } else if (arg == "--expect-scale" && i + 1 < argc) {
            expected_scale = std::strtof(argv[++i], nullptr);
        } else if (arg == "--expect-server-decorations") {
            require_server_decorations = true;
        } else if (arg == "--wait-tiled") {
            wait_tiled = true;
        }
    }

    auto application = Application::create(Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "window state test requires a Wayland session\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    Results results;
    std::vector<WindowState> states;
    Window::Callbacks callbacks;
    callbacks.state = [&](const WindowState &state) {
        states.push_back(state);
        results.server_decorations |= !state.client_side_decorations;
        results.client_decorations |= state.client_side_decorations;
    };
    auto window = Window::create(
        *application, Window::Options{.width = 320, .height = 200, .title = "state test"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed: %s\n", window.error().message.data());
        return 1;
    }

    libliui_core_application *raw = application->native_handle();
    Window *window_ptr = &*window;
    raw->loop->after(std::chrono::milliseconds(250), [window_ptr, &results] {
        results.min_size = window_ptr->set_min_size(256, 160).has_value();
        results.set_size = window_ptr->set_size(420, 260).has_value();
        results.shadow = window_ptr->set_shadow(24, 12).has_value();
        const auto shadow_state = window_ptr->state();
        results.shadow_decoration_known = shadow_state.has_value();
        results.shadow_client_side = shadow_state.has_value() &&
                                     shadow_state->client_side_decorations;
        // 透明输出只是切换帧清屏的 alpha；打开再关回去，不影响后面的断言。
        results.transparent = window_ptr->set_transparent(true).has_value() &&
                              window_ptr->set_transparent(false).has_value();
        libliui_core_window *raw_window = window_ptr->native_handle();
        if (raw_window != nullptr && raw_window->native != nullptr) {
            results.shadow_margin = raw_window->native->margin();
        }
        results.app_id = window_ptr->set_app_id("org.libliui.core.window-state-test").has_value();
        const auto icon_name = window_ptr->set_icon_name("org.libliui.core.window-state-test");
        results.icon_name = icon_name.has_value() ||
                            (!icon_name.has_value() &&
                             icon_name.error().code == LIBLIUI_RESULT_UNSUPPORTED);
        std::vector<std::uint32_t> pixels(16u * 16u, 0xFFFF0000u);
        const auto icon_pixels = window_ptr->set_icon_pixels(16, 16, pixels);
        results.icon_pixels = icon_pixels.has_value() ||
                              (!icon_pixels.has_value() &&
                               icon_pixels.error().code == LIBLIUI_RESULT_UNSUPPORTED);
        const auto activation = window_ptr->request_activation();
        results.activation = activation.has_value() ||
                             (!activation.has_value() &&
                              activation.error().code == LIBLIUI_RESULT_UNSUPPORTED);
        const auto state = window_ptr->state();
        if (state) {
            results.state = *state;
        }
    });
    raw->loop->after(std::chrono::milliseconds(550), [window_ptr, &results] {
        const auto state = window_ptr->state();
        if (state) {
            results.sized_state = *state;
        }
    });
    raw->loop->after(std::chrono::milliseconds(650), [window_ptr, &results] {
        results.toggle_maximize = window_ptr->toggle_maximize().has_value();
    });
    raw->loop->after(std::chrono::milliseconds(950), [window_ptr, &results] {
        const auto state = window_ptr->state();
        if (state) {
            results.maximized_state = *state;
        }
    });
    raw->loop->after(std::chrono::milliseconds(1050), [window_ptr] {
        (void)window_ptr->toggle_maximize();
    });
    raw->loop->after(std::chrono::milliseconds(1350), [window_ptr, &results] {
        const auto state = window_ptr->state();
        if (state) {
            results.restored_state = *state;
        }
    });
    raw->loop->after(std::chrono::milliseconds(1450), [window_ptr] {
        (void)window_ptr->set_fullscreen(true);
    });
    raw->loop->after(std::chrono::milliseconds(1750), [window_ptr, &results] {
        const auto state = window_ptr->state();
        if (state) {
            results.fullscreen_state = *state;
        }
    });
    raw->loop->after(std::chrono::milliseconds(1850), [window_ptr] {
        (void)window_ptr->set_fullscreen(false);
    });
    raw->loop->after(std::chrono::milliseconds(2150), [window_ptr, &results] {
        const auto state = window_ptr->state();
        if (state) {
            results.fullscreen_restored_state = *state;
        }
    });
    raw->loop->after(std::chrono::milliseconds(2250), [window_ptr, &results] {
        const auto decoration_mode =
            window_ptr->set_decoration_mode(libliui::core::DecorationMode::server_side);
        results.decoration_mode =
            decoration_mode.has_value() ||
            (!decoration_mode.has_value() &&
             decoration_mode.error().code == LIBLIUI_RESULT_UNSUPPORTED);
    });
    if (wait_tiled) {
        raw->loop->after(std::chrono::milliseconds(3000), [window_ptr, &results] {
            const auto state = window_ptr->state();
            if (state) {
                results.tiled_state = *state;
            }
        });
    }
    raw->loop->after(std::chrono::milliseconds(wait_tiled ? 3100 : 2600), [raw] {
        (void)libliui_core_application_stop(raw);
    });

    const auto run_result = application->run();
    if (!run_result) {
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

    CHECK(!states.empty());
    CHECK(results.min_size);
    CHECK(results.set_size);
    CHECK(results.toggle_maximize);
    CHECK(results.app_id);
    CHECK(results.icon_name);
    CHECK(results.icon_pixels);
    CHECK(results.activation);
    CHECK(results.decoration_mode);
    CHECK(results.shadow);
    CHECK(results.transparent);
    CHECK(results.shadow_decoration_known);
    if (results.shadow_decoration_known) {
        const int expected_shadow = results.shadow_client_side ? 24 : 0;
        std::printf("window shadow: decoration=%s margin=%d expected=%d\n",
                    results.shadow_client_side ? "client" : "server",
                    results.shadow_margin, expected_shadow);
        CHECK(results.shadow_margin == expected_shadow);
    }
    if (require_server_decorations) {
        CHECK(results.server_decorations);
    }
    CHECK(results.state.has_value());
    if (results.state) {
        CHECK(results.state->width == 420);
        CHECK(results.state->height == 260);
        CHECK(results.state->scale > 0.0f);
        if (expected_scale) {
            CHECK(std::abs(results.state->scale - *expected_scale) < 0.01f);
        }
    }
    CHECK(results.sized_state.has_value());
    if (results.sized_state) {
        CHECK(results.sized_state->width == 420);
        CHECK(results.sized_state->height == 260);
    }
    CHECK(results.maximized_state.has_value());
    if (results.maximized_state) {
        CHECK(results.maximized_state->maximized);
    }
    CHECK(results.restored_state.has_value());
    if (results.restored_state) {
        CHECK(!results.restored_state->maximized);
        CHECK(results.restored_state->width == 420);
        CHECK(results.restored_state->height == 260);
    }
    CHECK(results.fullscreen_state.has_value());
    if (results.fullscreen_state) {
        CHECK(results.fullscreen_state->fullscreen);
    }
    CHECK(results.fullscreen_restored_state.has_value());
    if (results.fullscreen_restored_state) {
        CHECK(!results.fullscreen_restored_state->fullscreen);
        CHECK(results.fullscreen_restored_state->width == 420);
        CHECK(results.fullscreen_restored_state->height == 260);
    }
    if (wait_tiled) {
        CHECK(results.tiled_state.has_value());
        if (results.tiled_state) {
            CHECK(results.tiled_state->tiled);
        }
    }
    const bool saw_scale = std::ranges::any_of(states, [&](const WindowState &state) {
        return state.scale > 0.0f && state.width > 0 && state.height > 0;
    });
    CHECK(saw_scale);
    CHECK(results.client_decorations);
    CHECK(std::ranges::any_of(states, [](const WindowState &state) {
        return state.maximized;
    }));
    if (expected_scale) {
        CHECK(std::ranges::any_of(states, [&](const WindowState &state) {
            return std::abs(state.scale - *expected_scale) < 0.01f;
        }));
    }

#undef CHECK
    return failures == 0 ? 0 : 1;
}
