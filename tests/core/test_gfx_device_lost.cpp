#include <chrono>
#include <cstdio>
#include <utility>

#include "gfx/context.hpp"
#include "internal.hpp"
#include "libliui/core/application.hpp"
#include "libliui/core/window.h"

namespace {

using libliui::core::Application;
using libliui::core::Backend;

struct FrameState {
    libliui_core_application *application = nullptr;
    int frames = 0;
};

void LIBLIUI_CALL frame_callback(libliui_core_window *,
                                 libliui_core_canvas *, void *userdata) {
    auto &state = *static_cast<FrameState *>(userdata);
    ++state.frames;
    if (state.frames == 1) {
        throw libliui::gfx::DeviceLostError(
            "simulated device loss in frame callback");
    }
    if (state.frames == 2) {
        (void)libliui_core_application_stop(state.application);
    }
}

} // namespace

int main() {
    auto application = Application::create(Backend::Wayland);
    if (!application) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }

    libliui_core_application *raw = application->native_handle();
    const std::uint64_t generation =
        raw->wayland != nullptr
            ? raw->wayland->renderer.generation()
            : 0;
    FrameState state{.application = raw};
    libliui_core_window_desc description{};
    description.struct_size = sizeof(description);
    description.title = "gfx device lost test";
    description.title_length = 20;
    description.width = 200;
    description.height = 120;
    libliui_core_window_callbacks callbacks{};
    callbacks.struct_size = sizeof(callbacks);
    callbacks.frame = &frame_callback;
    callbacks.frame_userdata = &state;
    libliui_core_window *window = nullptr;
    if (libliui_core_window_create(raw, &description, &callbacks, &window) !=
            LIBLIUI_RESULT_OK ||
        window == nullptr) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    raw->loop->after(std::chrono::milliseconds(4000), [raw] {
        (void)libliui_core_application_stop(raw);
    });
    const auto run = application->run();
    libliui_core_window_destroy(window);
    if (!run || state.frames != 2 ||
        raw->wayland == nullptr ||
        raw->wayland->renderer.generation() != generation + 1) {
        std::fprintf(stderr,
                     "device recovery failed: run=%d frames=%d generation=%llu\n",
                     run.has_value() ? 1 : 0, state.frames,
                     static_cast<unsigned long long>(
                         raw->wayland != nullptr
                             ? raw->wayland->renderer.generation()
                             : 0));
        return 1;
    }
    std::printf("GPU device-loss recovery test passed\n");
    return 0;
}
