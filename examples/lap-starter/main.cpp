// Minimal public-API LAP starter.
//
// A wish begins here: replace the placeholder frame and, when needed, publish
// semantic objects in set_scene_objects. Keep the LAP host, CanvasAgency and
// render.snapshot wiring; it lets an agent observe and act on the same World.
// The starter deliberately chooses no visual style.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>

#include "libliui/agency/agency.h"
#include "libliui/agency_host/host.h"
#include "libliui/canvas_agency/projection.h"
#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/window.hpp"

#include "../common/agency_frame_snapshot.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Window;

void set_scene_objects(libliui_canvas_agency *bridge) {
    // TODO: publish semantic objects here, e.g. a panel for the card and a
    // button for the action. Use declared bounds in Canvas-local pixels.
    (void)bridge;
}

struct StarterAgency {
    libliui_agency_host *host = nullptr;
    libliui_canvas_agency *canvas_bridge = nullptr;
    libliui_example::AgencyFrameSnapshot frame_snapshot;

    ~StarterAgency() {
        frame_snapshot.detach();
        if (canvas_bridge != nullptr) {
            libliui_canvas_agency_destroy(canvas_bridge);
        }
        if (host != nullptr) {
            libliui_agency_host_destroy(host);
        }
    }
};

struct AgencyPump {
    std::jthread thread;

    static void LIBLIUI_CALL tick(void *userdata) {
        auto *runtime = static_cast<StarterAgency *>(userdata);
        if (runtime != nullptr && runtime->host != nullptr) {
            (void)libliui_agency_host_tick(runtime->host);
        }
    }

    void start(Application &application, StarterAgency *runtime) {
        thread = std::jthread([&application, runtime](std::stop_token stop) {
            while (!stop.stop_requested()) {
                (void)application.post(&AgencyPump::tick, runtime);
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(16));
            }
        });
    }
};

} // namespace

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    std::string agency_socket;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--agency" && i + 1 < argc) {
            agency_socket = argv[++i];
        } else if (argument == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
        } else {
            std::fprintf(stderr,
                         "usage: %s [--agency SOCKET] [--quit-after-ms N]\n",
                         argv[0]);
            return 2;
        }
    }

    auto application = Application::create(Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "application creation failed\n");
        return 1;
    }

    bool draw_ok = true;
    libliui_canvas_agency *frame_canvas_bridge = nullptr;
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
        // Placeholder scene. Replace this with the requested composition.
        if (!canvas.fill_rect({0.0f, 0.0f, size->width, size->height},
                              {0.04f, 0.05f, 0.08f, 1.0f}, 0.0f)) {
            draw_ok = false;
        }
        if (frame_canvas_bridge != nullptr) {
            (void)libliui_canvas_agency_sync(frame_canvas_bridge,
                                             canvas.native_handle());
        }
        if (maybe_capture_frame) {
            maybe_capture_frame();
        }
    };

    auto window = Window::create(
        *application,
        Window::Options{.width = 960, .height = 600,
                        .title = "libliui starter"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }

    std::unique_ptr<StarterAgency> agency;
    std::optional<AgencyPump> pump;
    if (!agency_socket.empty()) {
        auto runtime = std::make_unique<StarterAgency>();
        libliui_agency_grant grant{};
        grant.struct_size = static_cast<std::uint32_t>(sizeof(grant));
        grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
        grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                             LIBLIUI_AGENCY_CAPABILITY_RENDER;
        libliui_agency_server_desc server_desc{};
        server_desc.struct_size =
            static_cast<std::uint32_t>(sizeof(server_desc));
        server_desc.socket_path = agency_socket.c_str();
        server_desc.grant = &grant;
        server_desc.max_clients = 4;
        libliui_agency_host_desc host_desc{};
        host_desc.struct_size =
            static_cast<std::uint32_t>(sizeof(host_desc));
        host_desc.app_name = "libliui starter";
        host_desc.app_version = "0.1";
        host_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
        host_desc.server = &server_desc;
        if (libliui_agency_host_create(&host_desc, &runtime->host) !=
                LIBLIUI_RESULT_OK ||
            runtime->host == nullptr) {
            std::fprintf(stderr, "Agency host creation failed\n");
            return 1;
        }
        libliui_agency_world *world =
            libliui_agency_host_world(runtime->host);
        libliui_canvas_agency_desc bridge_desc{};
        bridge_desc.struct_size =
            static_cast<std::uint32_t>(sizeof(bridge_desc));
        bridge_desc.id_prefix = "scene";
        if (world == nullptr ||
            libliui_canvas_agency_create(
                world, &bridge_desc, &runtime->canvas_bridge) !=
                LIBLIUI_RESULT_OK ||
            runtime->canvas_bridge == nullptr) {
            std::fprintf(stderr, "CanvasAgency creation failed\n");
            return 1;
        }
        set_scene_objects(runtime->canvas_bridge);
        frame_canvas_bridge = runtime->canvas_bridge;
        (void)runtime->frame_snapshot.attach(world);
        runtime->frame_snapshot.set_refresh(
            [&] { (void)window->request_frame(); });
        maybe_capture_frame = [&] {
            if (!agency || !agency->frame_snapshot.attached() ||
                !agency->frame_snapshot.take_want()) {
                return;
            }
            auto requested = window->capture_next(
                [snapshot = &agency->frame_snapshot](
                    std::uint32_t width, std::uint32_t height,
                    std::span<const std::uint8_t> pixels) {
                    snapshot->set_frame(pixels.data(), width, height);
                });
            if (!requested) {
                agency->frame_snapshot.mark();
            }
        };
        agency = std::move(runtime);
        pump.emplace();
        pump->start(*application, agency.get());
    }

    std::jthread watchdog([&](std::stop_token stop) {
        if (quit_after_ms == 0) {
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(quit_after_ms);
        while (!stop.stop_requested() &&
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
    pump.reset();
    agency.reset();
    frame_canvas_bridge = nullptr;
    if (!run) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }
    return draw_ok ? 0 : 1;
}
