// End-to-end public-contract example: capture a real window frame, expose it
// through a host render provider, and retrieve it from Agency render.snapshot.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "libliui/agency/agency.h"
#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/theme.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Window;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;
using libliui::ui::ThemeKind;

struct Frame {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> bgra;
    std::string base64;
    std::atomic<bool> captured{false};
};

std::string base64_encode(const std::uint8_t *data, std::size_t size) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((size + 2) / 3) * 4);
    for (std::size_t i = 0; i < size; i += 3) {
        const std::uint32_t a = data[i];
        const std::uint32_t b = i + 1 < size ? data[i + 1] : 0;
        const std::uint32_t c = i + 2 < size ? data[i + 2] : 0;
        const std::uint32_t value = (a << 16) | (b << 8) | c;
        out.push_back(alphabet[(value >> 18) & 63]);
        out.push_back(alphabet[(value >> 12) & 63]);
        out.push_back(i + 1 < size ? alphabet[(value >> 6) & 63] : '=');
        out.push_back(i + 2 < size ? alphabet[value & 63] : '=');
    }
    return out;
}

libliui_result on_render(void *userdata, char **out_json) {
    auto *frame = static_cast<Frame *>(userdata);
    if (frame == nullptr || !frame->captured.load() ||
        frame->base64.empty()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    std::string json;
    json.reserve(frame->base64.size() + 160);
    json += "{\"width\":";
    json += std::to_string(frame->width);
    json += ",\"height\":";
    json += std::to_string(frame->height);
    json += ",\"encoding\":\"bgra8\",\"image_base64\":\"";
    json += frame->base64;
    json += "\"}";
    char *copy = static_cast<char *>(std::malloc(json.size() + 1));
    if (copy == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(copy, json.c_str(), json.size() + 1);
    *out_json = copy;
    return LIBLIUI_RESULT_OK;
}

bool contains(const char *haystack, const std::string &needle) {
    return haystack != nullptr && std::strstr(haystack, needle.c_str()) != nullptr;
}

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
            std::fprintf(stderr, "agency render example: no Wayland session\n");
            return 1;
        }
        std::printf("SKIP: agency render example needs a Wayland session\n");
        return 0;
    }
    auto theme = Theme::create(ThemeKind::dark);
    if (!theme) {
        std::fprintf(stderr, "agency render example: theme creation failed\n");
        return 1;
    }

    Frame frame;
    Window::Callbacks callbacks;
    callbacks.frame = [&](Canvas &canvas) {
        const auto size = canvas.size();
        if (!size) {
            return;
        }
        libliui::ui::Canvas ui(canvas, *theme);
        (void)ui.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                      ThemeColor::bg);
        (void)ui.fill({24.0f, 24.0f, 140.0f, 88.0f}, 12.0f,
                      ThemeColor::accent);
        (void)ui.fill({184.0f, 24.0f, 112.0f, 88.0f}, 12.0f,
                      ThemeColor::danger);
        (void)ui.fill({24.0f, 132.0f, 272.0f, 56.0f}, 10.0f,
                      ThemeColor::surface);
    };
    auto window = Window::create(
        *application,
        Window::Options{.width = 320, .height = 220,
                        .title = "libliui agency render acceptance"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "agency render example: window creation failed\n");
        return 1;
    }

    const auto requested = window->capture_next(
        [&](std::uint32_t width, std::uint32_t height,
            std::span<const std::uint8_t> pixels) {
            frame.width = width;
            frame.height = height;
            frame.bgra.assign(pixels.begin(), pixels.end());
            frame.base64 =
                base64_encode(frame.bgra.data(), frame.bgra.size());
            frame.captured.store(true, std::memory_order_release);
        });
    if (!requested) {
        std::fprintf(stderr, "agency render example: capture request failed\n");
        return 1;
    }

    std::jthread watchdog([&](std::stop_token stop) {
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!stop.stop_requested() &&
               !frame.captured.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!stop.stop_requested()) {
            (void)application->stop();
        }
    });
    const auto run = application->run();
    watchdog.request_stop();
    watchdog.join();
    if (!run) {
        std::fprintf(stderr, "agency render example: run failed\n");
        return 1;
    }
    if (!frame.captured.load(std::memory_order_acquire) || frame.width == 0 ||
        frame.height == 0 ||
        frame.bgra.size() !=
            static_cast<std::size_t>(frame.width) * frame.height * 4u) {
        std::fprintf(stderr, "agency render example: capture failed\n");
        return 1;
    }

    libliui_agency_world_desc world_desc{};
    world_desc.struct_size = static_cast<std::uint32_t>(sizeof(world_desc));
    world_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
    world_desc.app_name = "agency-render-demo";
    world_desc.app_version = "0.1";
    libliui_agency_world *world = nullptr;
    if (libliui_agency_world_create(&world_desc, &world) != LIBLIUI_RESULT_OK ||
        world == nullptr) {
        std::fprintf(stderr, "agency render example: world creation failed\n");
        return 1;
    }
    const libliui_result handler_result =
        libliui_agency_world_set_render_handler(world, on_render, &frame);
    if (handler_result != LIBLIUI_RESULT_OK) {
        std::fprintf(stderr, "agency render example: render handler failed\n");
        libliui_agency_world_destroy(world);
        return 1;
    }

    libliui_agency_session *session = nullptr;
    if (libliui_agency_session_create(world, "render-demo", &session) !=
            LIBLIUI_RESULT_OK ||
        session == nullptr) {
        std::fprintf(stderr, "agency render example: session creation failed\n");
        libliui_agency_world_destroy(world);
        return 1;
    }

    char *response = nullptr;
    char *notifications = nullptr;
    const char *hello =
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"session.hello\","
        "\"params\":{\"protocol\":\"libliui-agency/0.1\",\"profile\":\"agent\"}}";
    const char *snapshot =
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"render.snapshot\","
        "\"params\":{\"target\":\"window\",\"format\":\"bgra8\"}}";

    bool ok = libliui_agency_session_handle_json(session, hello, &response,
                                                  &notifications) ==
              LIBLIUI_RESULT_OK;
    if (response != nullptr) {
        libliui_agency_string_free(response);
        response = nullptr;
    }
    if (notifications != nullptr) {
        libliui_agency_string_free(notifications);
        notifications = nullptr;
    }
    ok = ok &&
         libliui_agency_session_handle_json(session, snapshot, &response,
                                            &notifications) ==
             LIBLIUI_RESULT_OK;

    const std::string width_needle =
        "\"width\":" + std::to_string(frame.width);
    const std::string height_needle =
        "\"height\":" + std::to_string(frame.height);
    if (!ok || response == nullptr ||
        !contains(response, "\"result\"") ||
        !contains(response, width_needle) ||
        !contains(response, height_needle) ||
        !contains(response, "\"encoding\":\"bgra8\"") ||
        !contains(response, frame.base64)) {
        std::fprintf(stderr,
                     "agency render example: render.snapshot did not return "
                     "the captured frame\n");
        if (response != nullptr) {
            libliui_agency_string_free(response);
        }
        if (notifications != nullptr) {
            libliui_agency_string_free(notifications);
        }
        libliui_agency_session_destroy(session);
        libliui_agency_world_destroy(world);
        return 1;
    }

    std::printf("Agency render.snapshot returned the captured window frame: "
                "%ux%u, base64=%zu\n",
                frame.width, frame.height, frame.base64.size());
    libliui_agency_string_free(response);
    if (notifications != nullptr) {
        libliui_agency_string_free(notifications);
    }
    libliui_agency_session_destroy(session);
    libliui_agency_world_destroy(world);
    return 0;
}
