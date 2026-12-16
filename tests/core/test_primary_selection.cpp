#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>

#include <linux/input-event-codes.h>

#include "internal.hpp"
#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::PasteEvent;
using libliui::core::PasteSource;
using libliui::core::Window;

struct Results {
    bool read_external = false;
    bool copied = false;
    bool read_self = false;
    bool wrong_source = false;
    std::string wrong_text;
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
            std::fprintf(stderr, "primary selection test requires a Wayland session\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    libliui_core_application *raw_app = application->native_handle();
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(5000);
    auto expired = [&] {
        return std::chrono::steady_clock::now() >= deadline;
    };
    auto stop = [&] {
        (void)libliui_core_application_stop(raw_app);
    };

    Results results;
    Window *window_ptr = nullptr;
    std::function<void()> request_read;
    std::function<void()> copy_primary;

    request_read = [&] {
        if (window_ptr == nullptr || expired()) {
            return;
        }
        const auto result = window_ptr->request_paste_text_primary();
        if (!result) {
            raw_app->loop->after(std::chrono::milliseconds(150), [&] {
                if (!expired()) {
                    request_read();
                }
            });
        }
    };

    copy_primary = [&] {
        if (window_ptr == nullptr || expired()) {
            return;
        }
        libliui_core_window *raw_window = window_ptr->native_handle();
        if (raw_window != nullptr && raw_window->native != nullptr &&
            raw_app->wayland != nullptr) {
            libliui::wl::Input &input = *raw_app->wayland->display.input;
            wl_surface *surface = raw_window->native->surface();
            input.pointer_enter(700, surface, 10.0f, 10.0f);
            input.pointer_button(701, 3000, BTN_LEFT, true);
            input.pointer_button(702, 3010, BTN_LEFT, false);
        }
        const auto result = window_ptr->copy_text_primary("libliui primary");
        if (result) {
            results.copied = true;
            raw_app->loop->after(std::chrono::milliseconds(400), [&] {
                request_read();
            });
        } else {
            raw_app->loop->after(std::chrono::milliseconds(150), [&] {
                if (!expired()) {
                    copy_primary();
                }
            });
        }
    };

    Window::Callbacks callbacks;
    callbacks.paste = [&](const PasteEvent &event) {
        const std::string text(event.text);
        if (event.source != PasteSource::primary) {
            results.wrong_source = true;
            stop();
            return;
        }
        if (!results.read_external) {
            if (text == "external primary") {
                results.read_external = true;
                copy_primary();
            } else if (!expired()) {
                raw_app->loop->after(std::chrono::milliseconds(150), [&] {
                    request_read();
                });
            } else {
                results.wrong_text = text;
                stop();
            }
            return;
        }
        if (results.read_self) {
            return;
        }
        if (text == "libliui primary") {
            results.read_self = true;
            stop();
        } else if (!expired()) {
            raw_app->loop->after(std::chrono::milliseconds(150), [&] {
                request_read();
            });
        } else {
            results.wrong_text = text;
            stop();
        }
    };

    auto window = Window::create(
        *application, Window::Options{.width = 320, .height = 200, .title = "primary test"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed: %s\n", window.error().message.data());
        return 1;
    }
    window_ptr = &*window;

    raw_app->loop->after(std::chrono::milliseconds(500), [&] {
        request_read();
    });
    raw_app->loop->after(std::chrono::milliseconds(5500), [&] {
        stop();
    });
    const auto run = application->run();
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
    CHECK(results.read_external);
    CHECK(results.copied);
    CHECK(results.read_self);
    CHECK(!results.wrong_source);
    if (!results.wrong_text.empty()) {
        std::fprintf(stderr, "unexpected primary selection text: %s\n", results.wrong_text.c_str());
    }
    CHECK(results.wrong_text.empty());
#undef CHECK
    return failures == 0 ? 0 : 1;
}
