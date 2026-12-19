// Small executable recipe scene for the LLM lexicon.
//
// It uses only public headers. The scene combines:
// - a theme-aware card and button (UI quick entries),
// - a Path + Paint + Shadow card (Canvas primitives),
// - a multi-stop Gradient panel,
// - a CanvasAgency projection for LAP observation.
//
// `scripts/lap probe --app build/libliui_llm_recipes_demo --capture out.png`
// exercises describe / observe.snapshot / render.snapshot against this scene.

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
#include "libliui/core/gradient.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/card.hpp"
#include "libliui/ui/label.hpp"
#include "libliui/ui/theme.hpp"

#include "../common/agency_frame_snapshot.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Color;
using libliui::core::Gradient;
using libliui::core::GradientStop;
using libliui::core::Paint;
using libliui::core::Path;
using libliui::core::Window;
using libliui::ui::ButtonKind;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;
using libliui::ui::ThemeKind;

void set_recipe_objects(libliui_canvas_agency *bridge) {
    libliui_canvas_agency_object objects[2]{};
    objects[0].struct_size =
        static_cast<std::uint32_t>(sizeof(objects[0]));
    objects[0].id = "recipe-card";
    objects[0].role = "panel";
    objects[0].name = "Recipe card";
    objects[0].description = "A UI quick-entry card from the LLM recipe scene";
    objects[0].bounds = libliui_rect{48.0f, 144.0f, 360.0f, 170.0f};
    objects[1].struct_size =
        static_cast<std::uint32_t>(sizeof(objects[1]));
    objects[1].id = "recipe-button";
    objects[1].role = "button";
    objects[1].name = "Save";
    objects[1].description = "The draw-only quick-entry save button";
    objects[1].bounds = libliui_rect{48.0f, 350.0f, 160.0f, 44.0f};
    (void)libliui_canvas_agency_set_objects(bridge, objects, 2);
}

struct RecipeAgency {
    libliui_agency_host *host = nullptr;
    libliui_canvas_agency *canvas_bridge = nullptr;
    libliui_example::AgencyFrameSnapshot frame_snapshot;

    ~RecipeAgency() {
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
        auto *runtime = static_cast<RecipeAgency *>(userdata);
        if (runtime != nullptr && runtime->host != nullptr) {
            (void)libliui_agency_host_tick(runtime->host);
        }
    }

    void start(Application &application, RecipeAgency *runtime) {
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
        std::fprintf(stderr, "recipe application creation failed\n");
        return 1;
    }
    auto theme = Theme::create(ThemeKind::dark);
    if (!theme) {
        std::fprintf(stderr, "recipe theme creation failed\n");
        return 1;
    }

    bool draw_ok = true;
    libliui_canvas_agency *frame_canvas_bridge = nullptr;
    std::optional<Gradient> gradient;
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
                std::fprintf(stderr, "recipe: %s\n", message);
                draw_ok = false;
            }
        };

        require(ui.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                        ThemeColor::bg)
                    .has_value(),
                "background fill failed");
        require(libliui::ui::draw_label(
                    ui, {48.0f, 40.0f, 520.0f, 38.0f},
                    "libliui LLM recipes", libliui::ui::TextRole::title,
                    ThemeColor::text)
                    .has_value(),
                "title label failed");
        require(libliui::ui::draw_label(
                    ui, {48.0f, 82.0f, 700.0f, 28.0f},
                    "words -> recipe -> program -> LAP observe",
                    libliui::ui::TextRole::body, ThemeColor::text_dim)
                    .has_value(),
                "subtitle label failed");

        if (!gradient) {
            const GradientStop stops[] = {
                {0.0f, Color{0.08f, 0.10f, 0.22f, 1.0f}},
                {0.55f, Color{0.24f, 0.12f, 0.34f, 1.0f}},
                {1.0f, Color{0.72f, 0.22f, 0.18f, 1.0f}}};
            if (auto created = Gradient::create(canvas, stops)) {
                gradient.emplace(std::move(*created));
            }
        }
        if (gradient) {
            Path panel;
            require(panel.rounded_rect({460.0f, 144.0f, 452.0f, 170.0f},
                                       20.0f)
                        .has_value(),
                    "gradient panel path failed");
            Paint paint = Paint::linear_gradient(
                *gradient, 460.0f, 144.0f, 912.0f, 314.0f);
            paint.set_shadow(libliui::core::Shadow{
                .color = {0.0f, 0.0f, 0.0f, 0.30f},
                .offset_x = 4.0f,
                .offset_y = 8.0f,
                .blur = 18.0f});
            require(libliui::core::fill_path_paint(canvas, panel, paint)
                        .has_value(),
                    "gradient panel fill failed");
        }

        const libliui::ui::CardDesc card{
            .title = "Recipe card",
            .message = "UI quick entry, no widget tree",
            .footer = "draw_card"};
        if (const auto card_size =
                libliui::ui::measure_card(ui, card)) {
            require(libliui::ui::draw_card(
                        ui, {48.0f, 144.0f, card_size->width,
                             card_size->height},
                        card)
                        .has_value(),
                    "card draw failed");
        } else {
            draw_ok = false;
        }
        require(libliui::ui::draw_button(
                    ui, {48.0f, 350.0f, 160.0f, 44.0f}, "Save",
                    ButtonKind::primary)
                    .has_value(),
                "button draw failed");
        require(libliui::ui::draw_label(
                    ui, {48.0f, 420.0f, 760.0f, 60.0f},
                    "A recipe is a small, observable program.",
                    libliui::ui::TextRole::body, ThemeColor::text)
                    .has_value(),
                "recipe label failed");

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
                        .title = "libliui LLM recipes"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "recipe window creation failed\n");
        return 1;
    }

    std::unique_ptr<RecipeAgency> agency;
    std::optional<AgencyPump> pump;
    if (!agency_socket.empty()) {
        auto runtime = std::make_unique<RecipeAgency>();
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
        host_desc.app_name = "libliui LLM recipes";
        host_desc.app_version = "0.1";
        host_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
        host_desc.server = &server_desc;
        if (libliui_agency_host_create(&host_desc, &runtime->host) !=
                LIBLIUI_RESULT_OK ||
            runtime->host == nullptr) {
            std::fprintf(stderr, "recipe Agency host creation failed\n");
            return 1;
        }
        libliui_agency_world *world =
            libliui_agency_host_world(runtime->host);
        libliui_canvas_agency_desc bridge_desc{};
        bridge_desc.struct_size =
            static_cast<std::uint32_t>(sizeof(bridge_desc));
        bridge_desc.id_prefix = "recipe";
        if (world == nullptr ||
            libliui_canvas_agency_create(
                world, &bridge_desc, &runtime->canvas_bridge) !=
                LIBLIUI_RESULT_OK ||
            runtime->canvas_bridge == nullptr) {
            std::fprintf(stderr, "recipe CanvasAgency creation failed\n");
            return 1;
        }
        set_recipe_objects(runtime->canvas_bridge);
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
        std::fprintf(stderr, "recipe application run failed\n");
        return 1;
    }
    return draw_ok ? 0 : 1;
}
