#include <cstdio>
#include <thread>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

int text_layout_failures();
int color_pipeline_failures();

namespace {

int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);              \
            failures += 1;                                                                         \
        }                                                                                          \
    } while (0)

void stop_task(void *userdata) {
    (void)libliui_core_application_stop(static_cast<libliui_core_application *>(userdata));
}

} // namespace

int main() {
    using libliui::core::Application;
    using libliui::core::Backend;
    using libliui::core::Window;

    auto wayland = Application::create(Backend::Wayland);
    CHECK(!wayland.has_value());
    if (!wayland.has_value()) {
        CHECK(wayland.error().code == LIBLIUI_RESULT_PLATFORM);
    }

    auto application = Application::create(Backend::Headless);
    CHECK(application.has_value());
    if (!application.has_value()) {
        return 1;
    }
    libliui_core_font_desc font_desc{};
    font_desc.struct_size = sizeof(font_desc);
    auto fonts = application->set_fonts(font_desc);
    CHECK(!fonts.has_value());
    if (!fonts.has_value()) {
        CHECK(fonts.error().code == LIBLIUI_RESULT_UNSUPPORTED);
    }

    auto headless_window = Window::create(
        *application,
        Window::Options{.width = 640, .height = 480, .title = "test"},
        {});
    CHECK(!headless_window.has_value());
    if (!headless_window.has_value()) {
        CHECK(headless_window.error().code == LIBLIUI_RESULT_UNSUPPORTED);
    }
    Window::Callbacks callbacks;
    callbacks.state = [](const libliui::core::WindowState &) {};
    (void)callbacks;

    libliui_core_application *raw = application->native_handle();
    std::thread poster([raw] {
        (void)libliui_core_application_post(raw, stop_task, raw);
    });
    const auto result = application->run();
    poster.join();
    CHECK(result.has_value());

    auto too_late = application->post(stop_task, raw);
    CHECK(!too_late.has_value());
    if (!too_late.has_value()) {
        CHECK(too_late.error().code == LIBLIUI_RESULT_INVALID_STATE);
    }

    failures += text_layout_failures();
    failures += color_pipeline_failures();
    return failures == 0 ? 0 : 1;
}
