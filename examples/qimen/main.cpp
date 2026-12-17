#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/document.hpp"
#include "libliui/ui/document_table.hpp"
#include "libliui/ui/splitter.hpp"
#include "libliui/ui/theme.hpp"

#include "qimen/engine/chart_data_factory.h"

namespace {

using libliui::core::Canvas;
using libliui::core::PointerButton;
using libliui::core::PointerEvent;
using libliui::core::PointerEventType;
using libliui::core::Rect;
using libliui::ui::DocumentBlock;
using libliui::ui::DocumentDesc;
using libliui::ui::DocumentRun;
using libliui::ui::DocumentTableCell;
using libliui::ui::DocumentTableDesc;
using libliui::ui::SplitterDesc;
using libliui::ui::SplitterOrientation;
using libliui::ui::SplitterState;
using libliui::ui::TextRole;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;

constexpr float window_width = 1120.0f;
constexpr float window_height = 780.0f;

Rect main_rect(float width, float height) {
    return Rect{28.0f, 96.0f, width - 56.0f, height - 128.0f};
}

DocumentRun text_run(std::string_view text, TextRole role = TextRole::body,
                     ThemeColor color = ThemeColor::text) {
    DocumentRun run;
    run.text = text;
    run.role = role;
    run.color = color;
    return run;
}

void draw_board(libliui::ui::Canvas &canvas, const Rect &rect,
                const qimen::ChartData &chart) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    const float pad = 18.0f;
    const float grid = std::min(rect.width - pad * 2.0f,
                                rect.height - pad * 2.0f);
    const float cell_size = grid / 3.0f;
    const float origin_x = rect.x + (rect.width - grid) * 0.5f;
    const float origin_y = rect.y + (rect.height - grid) * 0.5f;
    static constexpr int grid_numbers[3][3] = {
        {4, 9, 2}, {3, 5, 7}, {8, 1, 6}};

    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            const int number = grid_numbers[row][column];
            const Rect cell{origin_x + column * cell_size,
                            origin_y + row * cell_size, cell_size, cell_size};
            const qimen::PalaceData &palace = chart[number];
            const Rect inner{cell.x + 3.0f, cell.y + 3.0f,
                             cell.width - 6.0f, cell.height - 6.0f};
            (void)canvas.fill(inner, 10.0f, ThemeColor::elevated);
            (void)canvas.stroke(inner, 10.0f, 1.0f,
                                ThemeColor::border);
            const float x = cell.x + 14.0f;
            (void)canvas.draw_text(x, cell.y + 32.0f,
                                   "宫 " + std::to_string(number),
                                   TextRole::caption, ThemeColor::text_dim);
            (void)canvas.draw_text(x, cell.y + 70.0f, palace.display_name(),
                                   TextRole::title, ThemeColor::text);
            std::string middle;
            if (palace.deity) {
                middle += *palace.deity;
            }
            if (palace.star) {
                if (!middle.empty()) {
                    middle += " · ";
                }
                middle += *palace.star;
            }
            if (palace.gate) {
                if (!middle.empty()) {
                    middle += " · ";
                }
                middle += *palace.gate;
            }
            (void)canvas.draw_text(x, cell.y + 106.0f, middle,
                                   TextRole::body, ThemeColor::accent);
            std::string stems;
            if (palace.heaven_stem) {
                stems += "天 " + *palace.heaven_stem;
            }
            if (palace.earth_stem) {
                if (!stems.empty()) {
                    stems += "   ";
                }
                stems += "地 " + *palace.earth_stem;
            }
            if (palace.hidden_stem) {
                if (!stems.empty()) {
                    stems += "   ";
                }
                stems += "暗 " + *palace.hidden_stem;
            }
            (void)canvas.draw_text(x, cell.y + 140.0f, stems,
                                   TextRole::body, ThemeColor::text);
            std::string marks;
            if (palace.is_kong) {
                marks += "空";
            }
            if (palace.is_ma) {
                if (!marks.empty()) {
                    marks += " · ";
                }
                marks += "马";
            }
            if (!marks.empty()) {
                (void)canvas.draw_text(x, cell.y + cell_size - 18.0f,
                                       marks, TextRole::caption,
                                       ThemeColor::danger);
            }
        }
    }
}

void draw_details(libliui::ui::Canvas &canvas, const Rect &rect,
                  const qimen::ChartData &chart) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    const float pad = 22.0f;
    const float width = rect.width - pad * 2.0f;
    const std::string ju = chart.ju_label();
    std::vector<DocumentRun> runs;
    std::vector<DocumentBlock> blocks;
    runs.reserve(32);
    blocks.reserve(8);
    const auto add_block =
        [&](std::initializer_list<DocumentRun> list) {
            const std::size_t begin = runs.size();
            for (const DocumentRun &run : list) {
                runs.push_back(run);
            }
            DocumentBlock block;
            block.runs =
                std::span<const DocumentRun>(runs.data() + begin, list.size());
            blocks.push_back(block);
        };

    add_block({text_run("奇门时盘", TextRole::display, ThemeColor::text)});
    add_block({
        text_run(chart.solar_text, TextRole::body, ThemeColor::text),
        text_run(" · ", TextRole::body, ThemeColor::text_dim),
        text_run(chart.lunar_text, TextRole::body, ThemeColor::text_dim),
        text_run(" · ", TextRole::body, ThemeColor::text_dim),
        text_run(chart.yin_yang, TextRole::body, ThemeColor::accent),
        text_run(" · ", TextRole::body, ThemeColor::text_dim),
        text_run(ju, TextRole::body, ThemeColor::text),
    });
    add_block({
        text_run("值符 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.zhi_fu, TextRole::body, ThemeColor::text),
        text_run("  值使 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.zhi_shi, TextRole::body, ThemeColor::text),
    });
    add_block({
        text_run("旬首 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.xun_shou, TextRole::body, ThemeColor::text),
        text_run("  空亡 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.kong_wang, TextRole::body, ThemeColor::text),
        text_run("  驿马 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.ma_xing, TextRole::body, ThemeColor::text),
    });
    add_block({
        text_run("节气 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.jie_qi_text, TextRole::body, ThemeColor::text),
        text_run("  月将 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.moon_general, TextRole::body, ThemeColor::text),
    });
    if (!chart.lunar_text_full.empty()) {
        add_block({
            text_run(chart.lunar_text_full, TextRole::caption,
                     ThemeColor::text_dim),
        });
    }
    DocumentDesc desc;
    desc.blocks = blocks;
    const auto layout = libliui::ui::measure_document(canvas, desc, width);
    if (layout) {
        const Rect document_rect{rect.x + pad, rect.y + pad, width,
                                 std::max(layout->height, 1.0f)};
        (void)libliui::ui::draw_document(canvas, document_rect, desc);
    }

    const std::size_t column_count =
        std::min(chart.pillars.size(), chart.pillar_labels.size());
    if (column_count == 0 || !layout) {
        return;
    }
    std::vector<DocumentRun> table_runs;
    std::vector<DocumentBlock> table_blocks;
    std::vector<DocumentTableCell> cells;
    std::vector<float> widths;
    table_runs.reserve(column_count * 2);
    table_blocks.reserve(column_count * 2);
    cells.reserve(column_count);
    widths.reserve(column_count);
    const float cell_width = width / static_cast<float>(column_count);
    for (std::size_t i = 0; i < column_count; ++i) {
        const std::size_t run_begin = table_runs.size();
        table_runs.push_back(text_run(chart.pillar_labels[i],
                                      TextRole::caption,
                                      ThemeColor::text_dim));
        table_runs.push_back(text_run(chart.pillars[i], TextRole::title,
                                      ThemeColor::text));
        DocumentBlock block;
        block.runs = std::span<const DocumentRun>(
            table_runs.data() + run_begin, 2);
        table_blocks.push_back(block);
        DocumentTableCell cell;
        cell.document.blocks =
            std::span<const DocumentBlock>(table_blocks.data() +
                                               table_blocks.size() - 1,
                                           1);
        cells.push_back(cell);
        widths.push_back(cell_width);
    }
    DocumentTableDesc table;
    table.column_widths = widths;
    table.cells = cells;
    table.row_count = 1;
    table.pad_x = 6.0f;
    table.pad_y = 4.0f;
    const auto table_layout =
        libliui::ui::measure_document_table(canvas, table);
    if (table_layout) {
        const Rect table_rect{rect.x + pad,
                              rect.y + pad + layout->height + 16.0f, width,
                              table_layout->height};
        (void)libliui::ui::draw_document_table(canvas, table_rect, table);
    }
}

void draw(Canvas &base, const Theme &theme, const qimen::ChartData &chart,
          float ratio, bool dragging, bool hover) {
    const auto size = base.size();
    if (!size) {
        return;
    }
    libliui::ui::Canvas canvas(base, theme);
    (void)canvas.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                      ThemeColor::bg);
    (void)canvas.draw_text(28.0f, 48.0f, "奇门 · 原生只读切片",
                           TextRole::display, ThemeColor::text);
    const std::string subtitle =
        chart.solar_text + "  ·  " + chart.lunar_text;
    (void)canvas.draw_text(28.0f, 74.0f, subtitle, TextRole::body,
                           ThemeColor::text_dim);
    const Rect main = main_rect(size->width, size->height);
    SplitterDesc splitter;
    splitter.orientation = SplitterOrientation::horizontal;
    splitter.state = dragging
                         ? SplitterState::dragging
                         : (hover ? SplitterState::hovered
                                  : SplitterState::none);
    splitter.ratio = ratio;
    splitter.thickness = 8.0f;
    const auto geometry = libliui::ui::splitter_layout(splitter, main);
    if (geometry) {
        draw_board(canvas, geometry->first, chart);
        draw_details(canvas, geometry->second, chart);
    }
    (void)libliui::ui::draw_splitter(canvas, main, splitter);
}

} // namespace

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--quit-after-ms" && i + 1 < argc) {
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

    qimen::ChartDataOptions options;
    options.time = qimen::CivilTime{.year = 2026, .month = 9, .day = 23,
                                    .hour = 0, .minute = 6, .second = 0};
    options.pan_type = qimen::PanType::Shi;
    const auto chart = qimen::create_chart_data(options);
    if (!chart) {
        std::fprintf(stderr, "qimen create_chart_data failed: %s\n",
                     chart.error().c_str());
        return 1;
    }

    auto application =
        libliui::core::Application::create(libliui::core::Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "application_create failed\n");
        return 1;
    }
    auto theme = Theme::create(libliui::ui::ThemeKind::dark);
    if (!theme) {
        std::fprintf(stderr, "theme_create failed\n");
        return 1;
    }

    float ratio = 0.64f;
    bool dragging = false;
    bool hover = false;
    unsigned frame_count = 0;
    std::optional<libliui::core::Window> window;
    const auto splitter = [&] {
        SplitterDesc value;
        value.orientation = SplitterOrientation::horizontal;
        value.ratio = ratio;
        value.thickness = 8.0f;
        return value;
    };
    libliui::core::Window::Callbacks callbacks{
        .frame =
            [&](Canvas &canvas) {
                ++frame_count;
                draw(canvas, *theme, *chart, ratio, dragging, hover);
            },
        .close = {},
        .pointer =
            [&](const PointerEvent &event) {
                const Rect main = main_rect(window_width, window_height);
                if (event.type == PointerEventType::press &&
                    event.button == PointerButton::left) {
                    const auto hit = libliui::ui::hit_splitter(
                        splitter(), main, event.x, event.y);
                    dragging = hit.value_or(false);
                    if (dragging) {
                        const auto next = libliui::ui::splitter_drag_ratio(
                            splitter(), main, event.x, event.y);
                        if (next) {
                            ratio = *next;
                        }
                    }
                } else if (event.type == PointerEventType::release) {
                    dragging = false;
                } else if (event.type == PointerEventType::move) {
                    if (dragging) {
                        const auto next = libliui::ui::splitter_drag_ratio(
                            splitter(), main, event.x, event.y);
                        if (next) {
                            ratio = *next;
                        }
                    } else {
                        const auto hit = libliui::ui::hit_splitter(
                            splitter(), main, event.x, event.y);
                        hover = hit.value_or(false);
                    }
                }
                if (window) {
                    (void)window->request_frame();
                }
            },
        .touch = {},
        .tablet = {},
        .tablet_pad = {},
        .drag = {},
        .drag_source = {},
        .pointer_constraint = {},
        .key =
            [&](const libliui::core::KeyEvent &event) {
                if (event.pressed && event.keysym == XKB_KEY_Escape) {
                    (void)application->stop();
                }
            },
        .focus = {},
        .text_input = {},
        .paste = {},
        .state = {},
    };
    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{
            .width = static_cast<std::uint32_t>(window_width),
            .height = static_cast<std::uint32_t>(window_height),
            .title = "libliui · 奇门原生切片",
        },
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window_create failed\n");
        return 1;
    }
    window.emplace(std::move(*created));

    std::optional<std::jthread> quit_thread;
    if (quit_after_ms != 0) {
        quit_thread.emplace([&application, quit_after_ms] {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(quit_after_ms));
            (void)application->stop();
        });
    }
    const auto run_result = application->run();
    if (quit_thread) {
        quit_thread->join();
    }
    if (!run_result) {
        std::fprintf(stderr, "application_run failed\n");
        return 1;
    }
    std::fprintf(stderr, "rendered %u frame(s)\n", frame_count);
    if (frame_count == 0) {
        std::fprintf(stderr, "qimen slice rendered no frames\n");
        return 1;
    }
    return 0;
}
