#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/accordion.hpp"
#include "libliui/ui/app_bar.hpp"
#include "libliui/ui/breadcrumb.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/card.hpp"
#include "libliui/ui/color_palette.hpp"
#include "libliui/ui/icon_button.hpp"
#include "libliui/ui/list.hpp"
#include "libliui/ui/menu_bar.hpp"
#include "libliui/ui/menu_button.hpp"
#include "libliui/ui/number_input.hpp"
#include "libliui/ui/pagination.hpp"
#include "libliui/ui/progress_ring.hpp"
#include "libliui/ui/range_slider.hpp"
#include "libliui/ui/rating.hpp"
#include "libliui/ui/search_field.hpp"
#include "libliui/ui/scroll_area.hpp"
#include "libliui/ui/split_button.hpp"
#include "libliui/ui/status_bar.hpp"
#include "libliui/ui/table.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/ui/timeline.hpp"
#include "libliui/ui/tree_view.hpp"

namespace {

using libliui::core::Canvas;
using libliui::core::Rect;
using libliui::ui::Theme;

constexpr float window_width = 1200.0f;
constexpr float window_height = 900.0f;

void draw(Canvas &canvas, const Theme &theme) {
    libliui::ui::Canvas ui(canvas, theme);
    const auto size = canvas.size();
    if (!size) {
        return;
    }
    (void)ui.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                  libliui::ui::ThemeColor::bg);

    const libliui::ui::AppBarDesc app_bar{
        .title = "libliui UI gallery",
        .subtitle = "Public draw-only control subset",
        .leading_icon = "chevron-left",
        .trailing_icon = "info",
    };
    (void)libliui::ui::draw_app_bar(ui, {0.0f, 0.0f, 1200.0f, 56.0f},
                                    app_bar);

    const std::array<libliui::ui::MenuBarItem, 3> menu_items{
        libliui::ui::MenuBarItem{.label = "File"},
        libliui::ui::MenuBarItem{.label = "Edit"},
        libliui::ui::MenuBarItem{.label = "View"},
    };
    const libliui::ui::MenuBarDesc menu_bar{.items = menu_items};
    const auto menu_size = libliui::ui::measure_menu_bar(ui, menu_bar);
    if (menu_size) {
        (void)libliui::ui::draw_menu_bar(
            ui, {24.0f, 72.0f, menu_size->width, menu_size->height},
            menu_bar);
    }

    const std::array<std::string_view, 3> trail{"Home", "Controls",
                                                "Gallery"};
    const libliui::ui::BreadcrumbDesc breadcrumb{.labels = trail,
                                                 .hovered = 1};
    (void)libliui::ui::draw_breadcrumb(ui, {360.0f, 82.0f, 320.0f, 24.0f},
                                       breadcrumb);

    const libliui::ui::PaginationDesc pagination{.page_count = 7,
                                                 .current = 2,
                                                 .hovered_button = 0,
                                                 .focused_button = 1};
    (void)libliui::ui::draw_pagination(ui, {800.0f, 76.0f, 224.0f, 32.0f},
                                       pagination);

    const libliui::ui::SearchFieldDesc search{
        .value = "tea", .placeholder = "Search", .width = 360.0f};
    (void)libliui::ui::draw_search_field(ui,
                                         {24.0f, 128.0f, 360.0f, 40.0f},
                                         search);

    const libliui::ui::NumberInputDesc number{
        .value = 2.5,
        .minimum = 0.0,
        .maximum = 10.0,
        .step = 0.5,
        .decimals = 1,
        .suffix = "ms",
        .focused_button = 1,
    };
    (void)libliui::ui::draw_number_input(ui,
                                         {400.0f, 128.0f, 160.0f, 40.0f},
                                         number);

    const libliui::ui::RangeSliderDesc range{
        .low = 25.0,
        .high = 75.0,
        .minimum = 0.0,
        .maximum = 100.0,
        .width = 240.0f,
    };
    (void)libliui::ui::draw_range_slider(ui,
                                         {580.0f, 132.0f, 240.0f, 32.0f},
                                         range);

    const std::array<libliui::core::Color, 6> palette_colors{
        libliui::core::Color{1.0f, 0.0f, 0.0f, 1.0f},
        libliui::core::Color{0.0f, 1.0f, 0.0f, 1.0f},
        libliui::core::Color{0.0f, 0.0f, 1.0f, 1.0f},
        libliui::core::Color{1.0f, 1.0f, 0.0f, 1.0f},
        libliui::core::Color{0.0f, 1.0f, 1.0f, 1.0f},
        libliui::core::Color{1.0f, 0.0f, 1.0f, 1.0f},
    };
    const libliui::ui::ColorPaletteDesc palette{
        .colors = palette_colors,
        .columns = 3,
        .selected = 1,
        .hovered = 2,
        .focused = 2,
        .swatch_size = 24.0f,
    };
    (void)libliui::ui::draw_color_palette(ui,
                                          {840.0f, 128.0f, 84.0f, 54.0f},
                                          palette);

    const libliui::ui::ProgressRingDesc ring{.value = 0.62f,
                                             .size = 64.0f,
                                             .thickness = 4.0f};
    (void)libliui::ui::draw_progress_ring(ui,
                                          {950.0f, 124.0f, 64.0f, 64.0f},
                                          ring);
    const libliui::ui::RatingDesc rating{.value = 4, .maximum = 5,
                                         .size = 24.0f};
    (void)libliui::ui::draw_rating(ui, {1040.0f, 144.0f, 136.0f, 24.0f},
                                   rating);

    const libliui::ui::CardDesc card{
        .title = "Card",
        .message = "Line one\nLine two",
        .footer = "Footer",
        .icon = "info",
        .width = 340.0f,
    };
    if (const auto card_size = libliui::ui::measure_card(ui, card)) {
        (void)libliui::ui::draw_card(
            ui, {24.0f, 200.0f, card_size->width, card_size->height},
            card);
    }

    const std::array<libliui::ui::AccordionSection, 2> sections{
        libliui::ui::AccordionSection{
            .label = "General",
            .body = "Public controls",
            .flags = libliui::ui::AccordionSectionFlag::expanded},
        libliui::ui::AccordionSection{.label = "Details",
                                      .body = "Collapsed"},
    };
    const libliui::ui::AccordionDesc accordion{
        .sections = sections, .hovered = 0, .focused = 1};
    if (const auto accordion_size =
            libliui::ui::measure_accordion(ui, accordion)) {
        (void)libliui::ui::draw_accordion(
            ui,
            {390.0f, 200.0f, accordion_size->width,
             accordion_size->height},
            accordion);
    }

    const std::array<libliui::ui::ListItem, 3> list_items{
        libliui::ui::ListItem{.label = "First",
                              .detail = "Detail",
                              .icon = "info"},
        libliui::ui::ListItem{.label = "Second",
                              .detail = "Selected",
                              .icon = "star-fill",
                              .flags = libliui::ui::ListItemFlag::selected},
        libliui::ui::ListItem{.label = "Third",
                              .detail = "Disabled",
                              .icon = "star",
                              .flags = libliui::ui::ListItemFlag::disabled},
    };
    const libliui::ui::ListDesc list{.items = list_items,
                                     .hovered = 0,
                                     .focused = 1};
    if (const auto list_size = libliui::ui::measure_list(ui, list)) {
        (void)libliui::ui::draw_list(
            ui, {780.0f, 200.0f, list_size->width, list_size->height},
            list);
    }

    const std::array<libliui::ui::TableColumn, 2> table_columns{
        libliui::ui::TableColumn{.label = "Name", .width = 160.0f},
        libliui::ui::TableColumn{.label = "Value", .width = 100.0f},
    };
    const std::array<std::string_view, 2> row_a{"Year", "2026"};
    const std::array<std::string_view, 2> row_b{"Theme", "Light"};
    const std::array<libliui::ui::TableRow, 2> table_rows{
        libliui::ui::TableRow{.cells = row_a},
        libliui::ui::TableRow{.cells = row_b},
    };
    const libliui::ui::TableDesc table{
        .columns = table_columns,
        .rows = table_rows,
        .hovered = 0,
        .focused = 1,
        .selected = 1,
    };
    if (const auto table_size = libliui::ui::measure_table(ui, table)) {
        (void)libliui::ui::draw_table(
            ui, {24.0f, 380.0f, table_size->width, table_size->height},
            table);
    }

    const std::array<libliui::ui::TreeItem, 3> tree_items{
        libliui::ui::TreeItem{
            .label = "Root",
            .detail = "2 items",
            .icon = "info",
            .depth = 0,
            .flags = libliui::ui::TreeItemFlag::has_children |
                     libliui::ui::TreeItemFlag::expanded},
        libliui::ui::TreeItem{.label = "Child",
                              .detail = "Selected",
                              .icon = "star-fill",
                              .depth = 1,
                              .flags = libliui::ui::TreeItemFlag::selected},
        libliui::ui::TreeItem{.label = "Other",
                              .detail = "Disabled",
                              .icon = "star",
                              .depth = 1,
                              .flags = libliui::ui::TreeItemFlag::disabled},
    };
    const libliui::ui::TreeViewDesc tree_view{
        .items = tree_items, .hovered = 1, .focused = 0};
    if (const auto tree_size =
            libliui::ui::measure_tree_view(ui, tree_view)) {
        (void)libliui::ui::draw_tree_view(
            ui, {340.0f, 380.0f, tree_size->width, tree_size->height},
            tree_view);
    }

    const std::array<libliui::ui::TimelineItem, 3> timeline_items{
        libliui::ui::TimelineItem{.time = "09:00",
                                  .title = "Breakfast",
                                  .body = "Oatmeal"},
        libliui::ui::TimelineItem{
            .time = "12:00",
            .title = "Lunch",
            .body = "Rice and vegetables",
            .flags = libliui::ui::TimelineItemFlag::active},
        libliui::ui::TimelineItem{
            .time = "18:00",
            .title = "Dinner",
            .flags = libliui::ui::TimelineItemFlag::disabled},
    };
    const libliui::ui::TimelineDesc timeline{.items = timeline_items};
    if (const auto timeline_size =
            libliui::ui::measure_timeline(ui, timeline)) {
        (void)libliui::ui::draw_timeline(
            ui,
            {620.0f, 380.0f, timeline_size->width, timeline_size->height},
            timeline);
    }

    float x = 24.0f;
    const libliui::ui::ButtonDesc primary{
        .label = "Primary", .kind = libliui::ui::ButtonKind::primary};
    if (const auto button_size = libliui::ui::measure_button(ui, primary)) {
        (void)libliui::ui::draw_button(
            ui, {x, 600.0f, button_size->width, button_size->height},
            primary);
        x += button_size->width + 12.0f;
    }
    const libliui::ui::ButtonDesc secondary{
        .label = "Secondary",
        .kind = libliui::ui::ButtonKind::secondary};
    if (const auto button_size =
            libliui::ui::measure_button(ui, secondary)) {
        (void)libliui::ui::draw_button(
            ui, {x, 600.0f, button_size->width, button_size->height},
            secondary);
        x += button_size->width + 12.0f;
    }
    const libliui::ui::IconButtonDesc icon_button{
        .icon = "search", .active = true, .size = 40.0f};
    (void)libliui::ui::draw_icon_button(ui, {x, 600.0f, 40.0f, 40.0f},
                                        icon_button);
    x += 52.0f;
    const libliui::ui::MenuButtonDesc menu_button{
        .label = "Actions", .icon = "info", .height = 40.0f};
    if (const auto menu_button_size =
            libliui::ui::measure_menu_button(ui, menu_button)) {
        (void)libliui::ui::draw_menu_button(
            ui,
            {x, 600.0f, menu_button_size->width, menu_button_size->height},
            menu_button);
        x += menu_button_size->width + 12.0f;
    }
    const libliui::ui::SplitButtonDesc split_button{
        .label = "Save",
        .kind = libliui::ui::ButtonKind::primary,
        .main_state = libliui::ui::ButtonState::focused,
        .arrow_state = libliui::ui::ButtonState::hovered,
        .height = 40.0f};
    if (const auto split_size =
            libliui::ui::measure_split_button(ui, split_button)) {
        (void)libliui::ui::draw_split_button(
            ui, {x, 600.0f, split_size->width, split_size->height},
            split_button);
    }

    const libliui::ui::ScrollAreaDesc scroll_area{
        .content_width = 400.0f,
        .content_height = 300.0f,
        .offset_x = 20.0f,
        .offset_y = 40.0f,
        .width = 260.0f,
        .height = 140.0f,
        .content = [](libliui::ui::Canvas &content_canvas,
                      libliui::core::Rect content_rect) {
            (void)content_canvas.fill(content_rect, 0.0f,
                                      libliui::ui::ThemeColor::fill);
            for (int i = 0; i < 5; ++i) {
                (void)content_canvas.fill(
                    {content_rect.x + 16.0f,
                     content_rect.y + 16.0f + i * 50.0f, 220.0f, 32.0f},
                    4.0f, libliui::ui::ThemeColor::surface);
            }
        },
    };
    (void)libliui::ui::draw_scroll_area(
        ui, {900.0f, 600.0f, 260.0f, 140.0f}, scroll_area);

    const libliui::ui::StatusBarDesc status{.left = "Draw-only controls",
                                            .right = "1200 × 900"};
    (void)libliui::ui::draw_status_bar(ui,
                                       {24.0f, 850.0f, 1152.0f, 28.0f},
                                       status);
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
    auto application =
        libliui::core::Application::create(
            libliui::core::Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "application_create failed\n");
        return 1;
    }
    auto theme = Theme::create(libliui::ui::ThemeKind::dark);
    if (!theme) {
        std::fprintf(stderr, "theme_create failed\n");
        return 1;
    }
    libliui::core::Window::Callbacks callbacks{
        .frame = [&](Canvas &canvas) { draw(canvas, *theme); },
        .key = [&](const libliui::core::KeyEvent &event) {
            if (event.pressed && event.keysym == XKB_KEY_Escape) {
                (void)application->stop();
            }
        },
    };
    auto window = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{
            .width = static_cast<std::uint32_t>(window_width),
            .height = static_cast<std::uint32_t>(window_height),
            .title = "libliui UI gallery",
        },
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window_create failed\n");
        return 1;
    }
    std::optional<std::jthread> quit_thread;
    if (quit_after_ms > 0) {
        quit_thread.emplace([&application, quit_after_ms] {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(quit_after_ms));
            (void)application->stop();
        });
    }
    const auto result = application->run();
    if (quit_thread) {
        quit_thread->join();
    }
    if (!result) {
        std::fprintf(stderr, "application_run failed\n");
        return 1;
    }
    return 0;
}
