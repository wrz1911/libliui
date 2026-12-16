#include <atomic>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <thread>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/calendar.hpp"
#include "libliui/ui/calendar_grid.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/date_time_picker.hpp"
#include "libliui/ui/pillar_strip.hpp"
#include "libliui/ui/theme.hpp"

int main() {
    using namespace libliui;
    auto application =
        core::Application::create(core::Backend::Wayland);
    if (!application) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    auto theme = ui::Theme::create(ui::ThemeKind::light);
    if (!theme) {
        std::fprintf(stderr, "theme creation failed\n");
        return 1;
    }
    std::atomic<bool> drawn{false};
    core::Window::Callbacks callbacks;
    callbacks.frame = [&](core::Canvas &core_canvas) {
        ui::Canvas canvas(core_canvas, *theme);
        bool ok = true;
        const auto cells = ui::month_cells(2024, 2, 0);
        if (!cells || cells->size() != 42) {
            ok = false;
        } else {
            const ui::CalendarGridDesc grid{.week_start = 0, .cells = *cells};
            const auto grid_size = ui::measure_calendar_grid(canvas, grid);
            ok = ok && grid_size &&
                 ui::draw_calendar_grid(
                     canvas,
                     core::Rect{20.0f, 20.0f, grid_size->width,
                                grid_size->height},
                     grid)
                     .has_value();
        }
        const ui::SolarDateTime date{
            .year = 2024, .month = 2, .day = 10,
            .hour = 0, .minute = 0, .second = 0};
        const auto chart = ui::bazi(date, true);
        if (!chart || chart->pillar_count != 5) {
            ok = false;
        } else {
            ui::PillarStripDesc strip_desc;
            std::array<ui::Pillar, 5> pillars;
            for (std::size_t i = 0; i < 5; ++i) {
                pillars[i].label = chart->pillars[i].label;
                pillars[i].characters = chart->pillars[i].ganzhi;
            }
            strip_desc.pillars = pillars;
            const auto strip_size =
                ui::measure_pillar_strip(canvas, strip_desc);
            ok = ok && strip_size &&
                 ui::draw_pillar_strip(
                     canvas,
                     core::Rect{20.0f, 310.0f, strip_size->width,
                                strip_size->height},
                     strip_desc)
                     .has_value();
        }
        const auto card_size = ui::measure_almanac_card(canvas, date);
        if (!card_size || card_size->width != 420.0f ||
            card_size->height <= 0.0f) {
            ok = false;
        } else {
            ok = ok && ui::draw_almanac_card(
                            canvas,
                            core::Rect{20.0f, 410.0f, card_size->width,
                                       card_size->height},
                            date)
                            .has_value();
        }
        const ui::DateTimePickerDesc picker{
            .year = 2024, .month = 2, .day = 10, .hour = 0, .minute = 0,
            .state = ui::DateTimePickerState::focused,
            .focus_field = 2};
        const auto picker_size =
            ui::measure_date_time_picker(canvas, picker);
        ok = ok && picker_size &&
             ui::draw_date_time_picker(
                 canvas,
                 core::Rect{460.0f, 20.0f, picker_size->width,
                            picker_size->height},
                 picker)
                 .has_value();
        drawn.store(ok);
        (void)application->stop();
    };
    auto window = core::Window::create(
        *application,
        core::Window::Options{.width = 900, .height = 1000,
                              .title = "calendar ui test"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    std::jthread timeout([&](std::stop_token stop) {
        for (int i = 0; i < 200 && !stop.stop_requested(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (!stop.stop_requested()) {
            (void)application->stop();
        }
    });
    const auto run = application->run();
    timeout.request_stop();
    timeout.join();
    if (!run || !drawn.load()) {
        std::fprintf(stderr, "calendar ui draw failed\n");
        return 1;
    }
    std::printf("calendar ui: drawn\n");
    return 0;
}
