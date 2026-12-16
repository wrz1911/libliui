#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/calendar.hpp"
#include "libliui/ui/calendar_grid.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/date_time_picker.hpp"
#include "libliui/ui/label.hpp"
#include "libliui/ui/pillar_strip.hpp"
#include "libliui/ui/theme.hpp"

namespace {

using libliui::core::PointerButton;
using libliui::core::PointerEvent;
using libliui::core::PointerEventType;
using libliui::ui::ButtonDesc;
using libliui::ui::ButtonKind;
using libliui::ui::CalendarCell;
using libliui::ui::CalendarCellFlag;
using libliui::ui::CalendarGridDesc;
using libliui::ui::DateTimePickerDesc;
using libliui::ui::DateTimePickerState;
using libliui::ui::LabelDesc;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;
using libliui::ui::TextRole;

constexpr float left_x = 32.0f;
constexpr float right_x = 400.0f;
constexpr float grid_y = 96.0f;
constexpr float grid_width = 336.0f;
constexpr float grid_height = 288.0f;
constexpr float header_height = 24.0f;
constexpr float cell_width = 48.0f;
constexpr float cell_height = 44.0f;
constexpr std::uint32_t week_start = 1;

constexpr libliui::core::Rect prev_button{32.0f, 48.0f, 64.0f, 32.0f};
constexpr libliui::core::Rect next_button{304.0f, 48.0f, 64.0f, 32.0f};
constexpr libliui::core::Rect month_title{112.0f, 48.0f, 160.0f, 32.0f};
constexpr libliui::core::Rect grid_rect{left_x, grid_y, grid_width, grid_height};
constexpr libliui::core::Rect pillars_rect{right_x, 32.0f, 240.0f, 84.0f};
constexpr libliui::core::Rect ke_button{660.0f, 52.0f, 112.0f, 32.0f};
constexpr libliui::core::Rect picker_rect{right_x, 128.0f, 372.0f, 40.0f};
constexpr libliui::core::Rect card_origin{right_x, 196.0f, 420.0f, 0.0f};

bool inside(float x, float y, libliui::core::Rect rect) {
    return x >= rect.x && x < rect.x + rect.width &&
           y >= rect.y && y < rect.y + rect.height;
}

ThemeColor element_color(std::string_view element) {
    if (element == "木") {
        return ThemeColor::wood;
    }
    if (element == "火") {
        return ThemeColor::fire;
    }
    if (element == "土") {
        return ThemeColor::earth;
    }
    if (element == "金") {
        return ThemeColor::metal;
    }
    if (element == "水") {
        return ThemeColor::water;
    }
    return ThemeColor::text;
}

void initialize_today(libliui::ui::SolarDateTime &today) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    today.year = local.tm_year + 1900;
    today.month = static_cast<std::uint32_t>(local.tm_mon + 1);
    today.day = static_cast<std::uint32_t>(local.tm_mday);
    today.hour = static_cast<std::uint32_t>(local.tm_hour);
    today.minute = static_cast<std::uint32_t>(local.tm_min);
    today.second = 0;
}

} // namespace

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
            continue;
        }
        std::fprintf(stderr, "usage: %s [--quit-after-ms N]\n", argv[0]);
        return 2;
    }

    auto application = libliui::core::Application::create(
        libliui::core::Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "application_create failed\n");
        return 1;
    }
    auto theme = Theme::create(libliui::ui::ThemeKind::light);
    if (!theme) {
        std::fprintf(stderr, "theme_create failed\n");
        return 1;
    }

    libliui::ui::SolarDateTime today{};
    initialize_today(today);
    libliui::ui::SolarDateTime selected = today;
    bool include_ke = true;
    std::optional<libliui::core::Window> window;

    auto request_frame = [&window] {
        if (window) {
            (void)window->request_frame();
        }
    };
    auto shift_month = [&](int delta) {
        int year = selected.year;
        int month = static_cast<int>(selected.month) + delta;
        while (month < 1) {
            month += 12;
            --year;
        }
        while (month > 12) {
            month -= 12;
            ++year;
        }
        selected.year = year;
        selected.month = static_cast<std::uint32_t>(month);
        selected.day = 1;
        request_frame();
    };

    libliui::core::Window::Callbacks callbacks;
    callbacks.frame = [&](libliui::core::Canvas &core_canvas) {
        libliui::ui::Canvas canvas(core_canvas, *theme);
        const auto size = canvas.base().size();
        if (!size) {
            return;
        }
        (void)canvas.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                          ThemeColor::bg);

        (void)libliui::ui::draw_button(
            canvas, prev_button,
            ButtonDesc{.label = "‹", .kind = ButtonKind::ghost});
        (void)libliui::ui::draw_button(
            canvas, next_button,
            ButtonDesc{.label = "›", .kind = ButtonKind::ghost});
        const std::string month_text =
            std::to_string(selected.year) + "年" +
            std::to_string(selected.month) + "月";
        (void)libliui::ui::draw_label(
            canvas, month_title,
            LabelDesc{.text = month_text,
                      .role = TextRole::title,
                      .color = ThemeColor::text,
                      .align = libliui::ui::LabelAlign::center});

        const auto cells = libliui::ui::month_cells(
            selected.year, selected.month, week_start);
        if (cells) {
            std::vector<CalendarCell> display = *cells;
            for (CalendarCell &cell : display) {
                if (cell.year == selected.year &&
                    cell.month == selected.month &&
                    cell.day == selected.day) {
                    cell.flags = cell.flags | CalendarCellFlag::selected;
                }
                if (cell.year == today.year &&
                    cell.month == today.month && cell.day == today.day) {
                    cell.flags = cell.flags | CalendarCellFlag::today;
                }
            }
            const CalendarGridDesc desc{.week_start = week_start,
                                        .cells = display};
            (void)libliui::ui::draw_calendar_grid(canvas, grid_rect, desc);
        }

        const auto chart = libliui::ui::bazi(selected, include_ke);
        if (chart) {
            std::array<libliui::ui::Pillar, 5> pillars;
            for (std::uint32_t i = 0; i < chart->pillar_count; ++i) {
                const auto &source = chart->pillars[i];
                pillars[i] = libliui::ui::Pillar{
                    .label = source.label,
                    .characters = source.ganzhi,
                    .first_color = element_color(source.stem),
                    .second_color = element_color(source.branch)};
            }
            const std::span<const libliui::ui::Pillar> span(
                pillars.data(), chart->pillar_count);
            const libliui::ui::PillarStripDesc strip{.pillars = span};
            const auto strip_size =
                libliui::ui::measure_pillar_strip(canvas, strip);
            if (strip_size) {
                (void)libliui::ui::draw_pillar_strip(
                    canvas,
                    libliui::core::Rect{pillars_rect.x, pillars_rect.y,
                                        strip_size->width,
                                        strip_size->height},
                    strip);
            }
        }
        (void)libliui::ui::draw_button(
            canvas, ke_button,
            ButtonDesc{.label = include_ke ? "切到 4 柱" : "切到 5 柱",
                       .kind = ButtonKind::secondary});

        const DateTimePickerDesc picker{
            .year = selected.year,
            .month = selected.month,
            .day = selected.day,
            .hour = selected.hour,
            .minute = selected.minute,
            .state = DateTimePickerState::none,
            .focus_field = 2,
        };
        (void)libliui::ui::draw_date_time_picker(canvas, picker_rect, picker);

        const auto card_size =
            libliui::ui::measure_almanac_card(canvas, selected);
        if (card_size) {
            (void)libliui::ui::draw_almanac_card(
                canvas,
                libliui::core::Rect{card_origin.x, card_origin.y,
                                    card_size->width, card_size->height},
                selected);
        }
    };
    callbacks.pointer = [&](const PointerEvent &event) {
        if (event.type != PointerEventType::release ||
            event.button != PointerButton::left || event.cancelled) {
            return;
        }
        if (inside(event.x, event.y, prev_button)) {
            shift_month(-1);
            return;
        }
        if (inside(event.x, event.y, next_button)) {
            shift_month(1);
            return;
        }
        if (inside(event.x, event.y, ke_button)) {
            include_ke = !include_ke;
            request_frame();
            return;
        }
        if (!inside(event.x, event.y, grid_rect)) {
            return;
        }
        const float local_y = event.y - grid_rect.y - header_height;
        if (local_y < 0.0f) {
            return;
        }
        const int column =
            static_cast<int>((event.x - grid_rect.x) / cell_width);
        const int row = static_cast<int>(local_y / cell_height);
        if (column < 0 || column >= 7 || row < 0 || row >= 6) {
            return;
        }
        const int index = row * 7 + column;
        const auto cells = libliui::ui::month_cells(
            selected.year, selected.month, week_start);
        if (!cells || index < 0 ||
            static_cast<std::size_t>(index) >= cells->size()) {
            return;
        }
        const CalendarCell &cell = (*cells)[static_cast<std::size_t>(index)];
        selected.year = cell.year;
        selected.month = cell.month;
        selected.day = cell.day;
        selected.second = 0;
        request_frame();
    };

    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{.width = 900, .height = 900,
                                       .title = "libliui almanac"},
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window_create failed\n");
        return 1;
    }
    window.emplace(std::move(*created));

    std::optional<std::jthread> timeout;
    if (quit_after_ms != 0) {
        timeout.emplace([&](std::stop_token stop) {
            const auto deadline = std::chrono::steady_clock::now() +
                                  std::chrono::milliseconds(quit_after_ms);
            while (!stop.stop_requested() &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            if (!stop.stop_requested()) {
                (void)application->stop();
            }
        });
    }
    const auto run = application->run();
    if (timeout) {
        timeout->request_stop();
        timeout->join();
    }
    if (!run) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }
    return 0;
}
