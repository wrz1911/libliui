#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "internal.hpp"
#include "libliui/ui/document.h"
#include "libliui/ui/document.hpp"
#include "libliui/ui/document_table.h"
#include "libliui/ui/accessibility.h"
#include "libliui/ui/accessibility.hpp"
#include "libliui/ui/date_time_picker.hpp"
#include "libliui/ui/list.hpp"
#include "libliui/ui/splitter.h"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL document: %s\n", message);
        ++failures;
    }
}

libliui_ui_document_run run(const char *text, uint32_t role, uint32_t color,
                            uint32_t flags = 0, const char *link = nullptr) {
    libliui_ui_document_run result{};
    result.struct_size = sizeof(result);
    result.utf8 = text;
    for (result.utf8_length = 0; text[result.utf8_length] != '\0';
         ++result.utf8_length) {
    }
    result.role = role;
    result.color = color;
    result.flags = flags;
    result.link = link;
    for (result.link_length = 0;
         link != nullptr && link[result.link_length] != '\0';
         ++result.link_length) {
    }
    return result;
}

} // namespace

int document_failures() {
    libliui::text::Fonts fonts;
    libliui::text::Shaper shaper(fonts);
    libliui::ui::Painter painter{shaper, fonts};
    libliui_core_canvas core_canvas{};
    core_canvas.painter = &painter;
    core_canvas.active = true;
    core_canvas.width = 600.0f;
    core_canvas.height = 400.0f;
    core_canvas.scale = 1.0f;

    libliui_ui_theme *theme = nullptr;
    check(libliui_ui_theme_create(LIBLIUI_UI_THEME_LIGHT, &theme) ==
              LIBLIUI_RESULT_OK,
          "theme create");
    if (theme == nullptr) {
        return failures;
    }
    libliui_ui_canvas canvas{};
    libliui_ui_canvas_init(&canvas, &core_canvas, theme);

    libliui_ui_document_run link_run = run(
        "link", LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_ACCENT,
        LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE, "https://example.test/a");
    libliui_ui_document_block link_block{};
    link_block.struct_size = sizeof(link_block);
    link_block.runs = &link_run;
    link_block.run_count = 1;
    libliui_ui_document_desc link_desc{};
    link_desc.struct_size = sizeof(link_desc);
    link_desc.blocks = &link_block;
    link_desc.block_count = 1;

    libliui_ui_document_layout layout{};
    layout.struct_size = sizeof(layout);
    check(libliui_ui_document_measure(&canvas, &link_desc, 400.0f,
                                      &layout) == LIBLIUI_RESULT_OK,
          "document measure");
    libliui_ui_document_run strike_run = run(
        "struck", LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT,
        LIBLIUI_UI_DOCUMENT_RUN_STRIKETHROUGH);
    libliui_ui_document_block strike_block{};
    strike_block.struct_size = sizeof(strike_block);
    strike_block.runs = &strike_run;
    strike_block.run_count = 1;
    libliui_ui_document_desc strike_desc{};
    strike_desc.struct_size = sizeof(strike_desc);
    strike_desc.blocks = &strike_block;
    strike_desc.block_count = 1;
    libliui_ui_document_layout strike_layout{};
    strike_layout.struct_size = sizeof(strike_layout);
    check(libliui_ui_document_measure(&canvas, &strike_desc, 400.0f,
                                      &strike_layout) == LIBLIUI_RESULT_OK,
          "document measure accepts strikethrough");
    check(layout.width > 0.0f && layout.height > 0.0f &&
              layout.line_count == 1,
          "document has one line");
    bool hit = false;
    const char *link = nullptr;
    uint32_t link_length = 0;
    check(libliui_ui_document_link_at(
              &canvas, &link_desc, 400.0f, 1.0f, layout.height * 0.5f,
              &hit, &link, &link_length) == LIBLIUI_RESULT_OK,
          "link hit call");
    check(hit && link != nullptr && link_length == 22 &&
              std::string_view(link, link_length) ==
                  "https://example.test/a",
          "link hit returns href");
    check(libliui_ui_document_link_at(
              &canvas, &link_desc, 400.0f, 1.0f, 1000.0f, &hit, &link,
              &link_length) == LIBLIUI_RESULT_OK &&
              !hit && link == nullptr && link_length == 0,
          "link miss clears outputs");
    libliui_ui_document_position position{};
    position.struct_size = sizeof(position);
    check(libliui_ui_document_position_at(
              &canvas, &link_desc, 400.0f, 0.0f, layout.height * 0.5f,
              &position) == LIBLIUI_RESULT_OK &&
              position.hit && position.block == 0 &&
              position.byte_offset == 0,
          "document position at start");
    position.hit = false;
    position.byte_offset = 99;
    check(libliui_ui_document_position_at(
              &canvas, &link_desc, 400.0f, 1000.0f, layout.height * 0.5f,
              &position) == LIBLIUI_RESULT_OK &&
              position.hit && position.byte_offset == 4,
          "document position at end");
    libliui_ui_document_selection selection{};
    selection.struct_size = sizeof(selection);
    selection.start_byte = 0;
    selection.end_byte = 2;
    check(libliui_ui_document_draw_selection(
              &canvas, &link_desc,
              libliui_rect{10.0f, 20.0f, 300.0f, 30.0f},
              &selection) == LIBLIUI_RESULT_OK,
          "document selection draw");

    const char *title = "A heading";
    const char *body =
        "body text that wraps over several lines when the width is small";
    libliui_ui_document_run runs[] = {
        run(title, LIBLIUI_UI_TEXT_TITLE, LIBLIUI_UI_THEME_COLOR_TEXT,
            LIBLIUI_UI_DOCUMENT_RUN_BOLD),
        run(body, LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT_DIM),
    };
    libliui_ui_document_block blocks[] = {
        {.struct_size = sizeof(libliui_ui_document_block),
         .runs = &runs[0],
         .run_count = 1,
         .spacing_before = 0.0f,
         .spacing_after = 8.0f,
         .indent = 0.0f},
        {.struct_size = sizeof(libliui_ui_document_block),
         .runs = &runs[1],
         .run_count = 1,
         .spacing_before = 0.0f,
         .spacing_after = 0.0f,
         .indent = 12.0f},
    };
    libliui_ui_document_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.blocks = blocks;
    desc.block_count = 2;
    libliui_ui_document_layout multi{};
    multi.struct_size = sizeof(multi);
    check(libliui_ui_document_measure(&canvas, &desc, 80.0f, &multi) ==
              LIBLIUI_RESULT_OK,
          "multi block measure");
    check(multi.height > layout.height && multi.line_count >= 2,
          "multi block has more lines");
    check(libliui_ui_document_link_at(&canvas, &desc, 80.0f, 1.0f, 4.0f,
                                      &hit, &link, &link_length) ==
              LIBLIUI_RESULT_OK &&
              !hit,
          "run without link is not a link hit");

    libliui_ui_document_run invalid_run =
        run("x", 999u, LIBLIUI_UI_THEME_COLOR_TEXT);
    libliui_ui_document_block invalid_block{};
    invalid_block.struct_size = sizeof(invalid_block);
    invalid_block.runs = &invalid_run;
    invalid_block.run_count = 1;
    libliui_ui_document_desc invalid_desc{};
    invalid_desc.struct_size = sizeof(invalid_desc);
    invalid_desc.blocks = &invalid_block;
    invalid_desc.block_count = 1;
    check(libliui_ui_document_measure(&canvas, &invalid_desc, 100.0f,
                                      &multi) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid role rejected");

    libliui_ui_document_hit_tester *tester = nullptr;
    check(libliui_ui_document_hit_tester_create(theme, &tester) ==
              LIBLIUI_RESULT_OK &&
              tester != nullptr,
          "offscreen document tester create");
    if (tester != nullptr) {
        libliui_ui_document_layout tester_layout{};
        tester_layout.struct_size = sizeof(tester_layout);
        check(libliui_ui_document_hit_tester_measure(
                  tester, &link_desc, 400.0f, &tester_layout) ==
                  LIBLIUI_RESULT_OK,
              "offscreen document measure");
        check(tester_layout.width == layout.width &&
                  tester_layout.height == layout.height &&
                  tester_layout.line_count == layout.line_count,
              "offscreen measure matches canvas");
        position.hit = false;
        position.byte_offset = 99;
        check(libliui_ui_document_hit_tester_position_at(
                  tester, &link_desc, 400.0f, 0.0f,
                  tester_layout.height * 0.5f, &position) ==
                  LIBLIUI_RESULT_OK &&
                  position.hit && position.block == 0 &&
                  position.byte_offset == 0,
              "offscreen document position");
        check(libliui_ui_document_hit_tester_link_at(
                  tester, &link_desc, 400.0f, 1.0f,
                  tester_layout.height * 0.5f, &hit, &link,
                  &link_length) == LIBLIUI_RESULT_OK &&
                  hit && link_length == 22,
              "offscreen document link");
        libliui_ui_document_hit_tester *invalid_tester =
            reinterpret_cast<libliui_ui_document_hit_tester *>(1);
        check(libliui_ui_document_hit_tester_create(
                  nullptr, &invalid_tester) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT &&
                  invalid_tester == nullptr,
              "offscreen tester rejects null theme");
        libliui_ui_document_hit_tester_destroy(tester);
    }

    {
        libliui::ui::DocumentBuilder builder;
        builder.add("alpha\nbeta", libliui::ui::TextRole::body,
                    libliui::ui::ThemeColor::text, 1.0f, 2.0f);
        builder.add_owned(std::string("gamma"),
                          libliui::ui::TextRole::label,
                          libliui::ui::ThemeColor::text_dim);
        std::vector<libliui::ui::DocumentBlock> blocks;
        const libliui::ui::DocumentDesc desc = builder.make(blocks);
        check(desc.blocks.size() == 3 && blocks.size() == 3 &&
                  builder.paragraph_count() == 3 &&
                  builder.runs().size() == 3,
              "document builder splits lines and makes blocks");
        check(builder.paragraphs()[0].run == 0 &&
                  builder.paragraphs()[0].spacing_before == 1.0f &&
                  builder.paragraphs()[0].spacing_after == 2.0f,
              "document builder preserves paragraph spacing");
        check(builder.runs()[0].text == "alpha" &&
                  builder.runs()[1].text == "beta" &&
                  builder.runs()[2].text == "gamma",
              "document builder keeps line texts");
        check(desc.blocks[2].runs.size() == 1 &&
                  desc.blocks[2].runs[0].text == "gamma",
              "document builder descriptor refers to created runs");
        builder.clear();
        check(builder.empty() && builder.paragraph_count() == 0 &&
                  builder.runs().empty(),
              "document builder clears all state");
    }

    libliui_ui_theme_destroy(theme);
    return failures;
}

int splitter_failures() {
    const int before = failures;
    libliui_ui_splitter_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.orientation = LIBLIUI_UI_SPLITTER_HORIZONTAL;
    desc.ratio = 0.5f;
    desc.thickness = 6.0f;
    const libliui_rect rect{10.0f, 20.0f, 210.0f, 110.0f};
    libliui_ui_splitter_geometry geometry{};
    geometry.struct_size = sizeof(geometry);
    check(libliui_ui_splitter_layout(&desc, rect, &geometry) ==
              LIBLIUI_RESULT_OK,
          "splitter layout");
    check(geometry.first.x == 10.0f && geometry.first.y == 20.0f &&
              geometry.first.width == 102.0f &&
              geometry.first.height == 110.0f,
          "horizontal first pane");
    check(geometry.handle.x == 112.0f && geometry.handle.width == 6.0f &&
              geometry.second.x == 118.0f &&
              geometry.second.width == 102.0f,
          "horizontal handle and second pane");
    bool hit = false;
    check(libliui_ui_splitter_hit(&desc, rect, 114.0f, 50.0f, &hit) ==
              LIBLIUI_RESULT_OK &&
              hit,
          "splitter handle hit");
    check(libliui_ui_splitter_hit(&desc, rect, 20.0f, 50.0f, &hit) ==
              LIBLIUI_RESULT_OK &&
              !hit,
          "splitter pane miss");
    float ratio = 0.0f;
    check(libliui_ui_splitter_drag_ratio(&desc, rect, 115.0f, 50.0f,
                                         &ratio) == LIBLIUI_RESULT_OK &&
              std::fabs(ratio - 0.5f) < 0.001f,
          "splitter drag ratio");
    desc.orientation = LIBLIUI_UI_SPLITTER_VERTICAL;
    check(libliui_ui_splitter_layout(&desc, rect, &geometry) ==
              LIBLIUI_RESULT_OK,
          "vertical splitter layout");
    check(geometry.first.height == 52.0f &&
              geometry.handle.height == 6.0f &&
              geometry.second.height == 52.0f,
          "vertical pane sizes");
    desc.ratio = 1.5f;
    check(libliui_ui_splitter_layout(&desc, rect, &geometry) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid splitter ratio");
    return failures - before;
}

int list_failures() {
    const int before = failures;
    const std::array<libliui::ui::ListItem, 2> items{
        libliui::ui::ListItem{.label = "First", .detail = "2026-12-17"},
        libliui::ui::ListItem{.label = "Second", .detail = "2026-12-16"},
    };
    const libliui::ui::ListDesc list{.items = items};
    const libliui::core::Rect rect{10.0f, 20.0f, 220.0f, 120.0f};
    const auto first = libliui::ui::hit_list(list, rect, 30.0f, 40.0f);
    const auto second = libliui::ui::hit_list(list, rect, 30.0f, 80.0f);
    const auto miss = libliui::ui::hit_list(list, rect, 30.0f, 200.0f);
    check(first && first->hit && first->index == 0,
          "list first row hit");
    check(second && second->hit && second->index == 1,
          "list second row hit");
    check(miss && !miss->hit && miss->index == -1,
          "list miss clears index");
    return failures - before;
}

int date_time_picker_failures() {
    const int before = failures;
    const libliui::core::Rect rect{10.0f, 20.0f, 372.0f, 40.0f};
    const auto year =
        libliui::ui::date_time_picker_field_at(rect, 20.0f, 30.0f);
    const auto month =
        libliui::ui::date_time_picker_field_at(rect, 112.0f, 30.0f);
    const auto minute =
        libliui::ui::date_time_picker_field_at(rect, 328.0f, 30.0f);
    const auto separator =
        libliui::ui::date_time_picker_field_at(rect, 98.0f, 30.0f);
    const auto outside =
        libliui::ui::date_time_picker_field_at(rect, 20.0f, 100.0f);
    check(year && year->hit && year->field == 0, "picker year field");
    check(month && month->hit && month->field == 1, "picker month field");
    check(minute && minute->hit && minute->field == 4, "picker minute field");
    check(separator && !separator->hit && separator->field == 5,
          "picker separator miss");
    check(outside && !outside->hit && outside->field == 5,
          "picker outside miss");
    const auto year_rect =
        libliui::ui::date_time_picker_field_rect(rect, 0);
    const auto minute_rect =
        libliui::ui::date_time_picker_field_rect(rect, 4);
    check(year_rect && year_rect->x == 10.0f &&
              year_rect->width == 84.0f &&
              minute_rect && minute_rect->x == 318.0f &&
              minute_rect->width == 64.0f,
          "picker adaptive field rects");
    return failures - before;
}

int a11y_failures() {
    const int before = failures;
    libliui_ui_a11y_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.application_name = "test";
    desc.application_name_length = 4;
    libliui_ui_a11y *bridge = nullptr;
    check(libliui_ui_a11y_create(&desc, &bridge) == LIBLIUI_RESULT_OK &&
              bridge != nullptr,
          "a11y bridge create");
    libliui_ui_a11y_node node{};
    node.struct_size = sizeof(node);
    node.id = 1;
    node.parent = 0;
    node.role = LIBLIUI_UI_A11Y_ROLE_WINDOW;
    node.name = "window";
    node.name_length = 6;
    node.rect = libliui_rect{0.0f, 0.0f, 100.0f, 80.0f};
    check(libliui_ui_a11y_update(bridge, &node, 1) == LIBLIUI_RESULT_OK,
          "a11y bridge update");
    node.role = 99;
    check(libliui_ui_a11y_update(bridge, &node, 1) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "a11y bridge rejects bad role");
    node.role = LIBLIUI_UI_A11Y_ROLE_WINDOW;
    node.flags = 1u << 30;
    check(libliui_ui_a11y_update(bridge, &node, 1) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "a11y bridge rejects unknown flags");
    int activation_count = 0;
    libliui_ui_a11y_take_activation_requests(
        bridge,
        [](void *userdata, std::uint64_t) {
            ++*static_cast<int *>(userdata);
        },
        &activation_count);
    check(activation_count == 0, "a11y bridge has no synthetic actions");
    int value_count = 0;
    libliui_ui_a11y_take_value_requests(
        bridge,
        [](void *userdata, std::uint64_t, double) {
            ++*static_cast<int *>(userdata);
        },
        &value_count);
    check(value_count == 0, "a11y bridge has no synthetic values");
    int text_selection_count = 0;
    libliui_ui_a11y_take_text_selection_requests(
        bridge,
        [](void *userdata, std::uint64_t, std::uint32_t, std::uint32_t) {
            ++*static_cast<int *>(userdata);
        },
        &text_selection_count);
    check(text_selection_count == 0,
          "a11y bridge has no synthetic text selections");
    int text_scroll_count = 0;
    libliui_ui_a11y_take_text_scroll_requests(
        bridge,
        [](void *userdata, std::uint64_t, std::uint32_t, std::uint32_t,
           std::uint32_t, std::uint32_t, std::int32_t, std::int32_t) {
            ++*static_cast<int *>(userdata);
        },
        &text_scroll_count);
    check(text_scroll_count == 0,
          "a11y bridge has no synthetic text scrolls");
    libliui_ui_a11y_stop(bridge);
    libliui_ui_a11y_destroy(bridge);
    const auto cpp = libliui::ui::AccessibilityBridge::create("test");
    check(cpp.has_value(), "a11y C++ bridge create");
    return failures - before;
}

int document_table_failures() {
    const int before = failures;
    libliui::text::Fonts fonts;
    libliui::text::Shaper shaper(fonts);
    libliui::ui::Painter painter{shaper, fonts};
    libliui_core_canvas core_canvas{};
    core_canvas.painter = &painter;
    core_canvas.active = true;
    core_canvas.width = 600.0f;
    core_canvas.height = 400.0f;
    core_canvas.scale = 1.0f;

    libliui_ui_theme *theme = nullptr;
    if (libliui_ui_theme_create(LIBLIUI_UI_THEME_LIGHT, &theme) !=
        LIBLIUI_RESULT_OK) {
        check(false, "table theme create");
        return failures - before;
    }
    libliui_ui_canvas canvas{};
    libliui_ui_canvas_init(&canvas, &core_canvas, theme);

    libliui_ui_document_run run_a = run(
        "A", LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT, 0,
        "run://a");
    libliui_ui_document_run run_b =
        run("B", LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT);
    libliui_ui_document_run run_c =
        run("C", LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT);
    libliui_ui_document_run run_d =
        run("D", LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT);
    libliui_ui_document_block block_a{};
    block_a.struct_size = sizeof(block_a);
    block_a.runs = &run_a;
    block_a.run_count = 1;
    libliui_ui_document_block block_b{};
    block_b.struct_size = sizeof(block_b);
    block_b.runs = &run_b;
    block_b.run_count = 1;
    libliui_ui_document_block block_c{};
    block_c.struct_size = sizeof(block_c);
    block_c.runs = &run_c;
    block_c.run_count = 1;
    libliui_ui_document_block block_d{};
    block_d.struct_size = sizeof(block_d);
    block_d.runs = &run_d;
    block_d.run_count = 1;
    libliui_ui_document_desc cells[4]{};
    for (auto &cell : cells) {
        cell.struct_size = sizeof(cell);
    }
    cells[0].blocks = &block_a;
    cells[0].block_count = 1;
    cells[1].blocks = &block_b;
    cells[1].block_count = 1;
    cells[2].blocks = &block_c;
    cells[2].block_count = 1;
    cells[3].blocks = &block_d;
    cells[3].block_count = 1;
    const float widths[2] = {100.0f, 100.0f};
    const char *links[4] = {nullptr, "cell://b", nullptr, nullptr};
    const uint32_t link_lengths[4] = {0, 8, 0, 0};
    libliui_ui_document_table_desc table{};
    table.struct_size = sizeof(table);
    table.row_count = 2;
    table.column_count = 2;
    table.cells = cells;
    table.column_widths = widths;
    table.cell_links = links;
    table.cell_link_lengths = link_lengths;
    table.pad_x = 4.0f;
    table.pad_y = 2.0f;
    libliui_ui_document_table_layout layout{};
    layout.struct_size = sizeof(layout);
    check(libliui_ui_document_table_measure(&canvas, &table, &layout) ==
              LIBLIUI_RESULT_OK,
          "document table measure");
    check(layout.width == 200.0f && layout.height >= 48.0f,
          "document table extent");
    bool hit = false;
    const char *link = nullptr;
    uint32_t link_length = 0;
    check(libliui_ui_document_table_link_at(
              &canvas, &table, 5.0f, 6.0f, &hit, &link, &link_length) ==
              LIBLIUI_RESULT_OK &&
              hit && link_length == 7 &&
              std::string_view(link, link_length) == "run://a",
          "table run link hit");
    check(libliui_ui_document_table_link_at(
              &canvas, &table, 101.0f, 6.0f, &hit, &link, &link_length) ==
              LIBLIUI_RESULT_OK &&
              hit && link_length == 8 &&
              std::string_view(link, link_length) == "cell://b",
          "table whole-cell link hit");
    check(libliui_ui_document_table_link_at(
              &canvas, &table, 5.0f, 1000.0f, &hit, &link, &link_length) ==
              LIBLIUI_RESULT_OK &&
              !hit && link == nullptr,
          "table link miss");
    uint32_t row = 99;
    uint32_t column = 99;
    check(libliui_ui_document_table_cell_at(
              &canvas, &table, 5.0f, 6.0f, &hit, &row, &column) ==
              LIBLIUI_RESULT_OK &&
              hit && row == 0 && column == 0,
          "table cell hit first");
    check(libliui_ui_document_table_cell_at(
              &canvas, &table, 101.0f, 6.0f, &hit, &row, &column) ==
              LIBLIUI_RESULT_OK &&
              hit && row == 0 && column == 1,
          "table cell hit second column");
    check(libliui_ui_document_table_cell_at(
              &canvas, &table, 5.0f, 1000.0f, &hit, &row, &column) ==
              LIBLIUI_RESULT_OK &&
              !hit,
          "table cell miss below");

    {
        const uint32_t row_spans[4] = {2, 1, 1, 1};
        libliui_ui_document_table_desc spanned = table;
        spanned.cell_row_spans = row_spans;
        libliui_ui_document_table_layout spanned_layout{};
        spanned_layout.struct_size = sizeof(spanned_layout);
        check(libliui_ui_document_table_measure(
                  &canvas, &spanned, &spanned_layout) ==
                  LIBLIUI_RESULT_OK,
              "row span measure");
        check(libliui_ui_document_table_cell_at(
                  &canvas, &spanned, 5.0f,
                  spanned_layout.height - 1.0f, &hit, &row,
                  &column) == LIBLIUI_RESULT_OK &&
                  hit && row == 0 && column == 0,
              "row span hit returns origin cell");
        check(libliui_ui_document_table_draw(
                  &canvas, &spanned,
                  libliui_rect{10.0f, 10.0f, spanned_layout.width,
                               spanned_layout.height}) ==
                  LIBLIUI_RESULT_OK,
              "row span draw");
        libliui_rect cell_rect{};
        uint32_t origin_row = 9;
        uint32_t origin_column = 9;
        check(libliui_ui_document_table_cell_rect(
                  &canvas, &spanned, 1, 0, &hit, &cell_rect,
                  &origin_row, &origin_column) == LIBLIUI_RESULT_OK &&
                  hit && origin_row == 0 && origin_column == 0 &&
                  cell_rect.width == 100.0f &&
                  cell_rect.height == spanned_layout.height,
              "row span cell rect resolves origin");
    }
    {
        const uint32_t column_spans[4] = {2, 1, 1, 1};
        libliui_ui_document_table_desc spanned = table;
        spanned.cell_column_spans = column_spans;
        libliui_ui_document_table_layout spanned_layout{};
        spanned_layout.struct_size = sizeof(spanned_layout);
        check(libliui_ui_document_table_measure(
                  &canvas, &spanned, &spanned_layout) ==
                  LIBLIUI_RESULT_OK,
              "column span measure");
        check(libliui_ui_document_table_cell_at(
                  &canvas, &spanned, 150.0f, 5.0f, &hit, &row,
                  &column) == LIBLIUI_RESULT_OK &&
                  hit && row == 0 && column == 0,
              "column span hit returns origin cell");
        check(libliui_ui_document_table_draw(
                  &canvas, &spanned,
                  libliui_rect{10.0f, 10.0f, spanned_layout.width,
                               spanned_layout.height}) ==
                  LIBLIUI_RESULT_OK,
              "column span draw");
        libliui_rect cell_rect{};
        uint32_t origin_row = 9;
        uint32_t origin_column = 9;
        check(libliui_ui_document_table_cell_rect(
                  &canvas, &spanned, 0, 1, &hit, &cell_rect,
                  &origin_row, &origin_column) == LIBLIUI_RESULT_OK &&
                  hit && origin_row == 0 && origin_column == 0 &&
                  cell_rect.width == 200.0f,
              "column span cell rect resolves origin");
    }
    {
        const uint32_t alignments[4] = {
            LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT,
            LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER,
            LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_LEFT,
            LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_DEFAULT
        };
        libliui_ui_document_table_desc stretched = table;
        stretched.cell_alignments = alignments;
        stretched.flags = LIBLIUI_UI_DOCUMENT_TABLE_STRETCH;
        stretched.available_width = 300.0f;
        libliui_ui_document_table_layout stretched_layout{};
        stretched_layout.struct_size = sizeof(stretched_layout);
        check(libliui_ui_document_table_measure(
                  &canvas, &stretched, &stretched_layout) ==
                      LIBLIUI_RESULT_OK &&
                  std::fabs(stretched_layout.width - 300.0f) < 0.01f,
              "stretch table distributes weights over available width");
        check(libliui_ui_document_table_draw(
                  &canvas, &stretched,
                  libliui_rect{10.0f, 10.0f, stretched_layout.width,
                               stretched_layout.height}) ==
                  LIBLIUI_RESULT_OK,
              "stretch and aligned table draw");
        check(libliui_ui_document_table_link_at(
                  &canvas, &stretched, 5.0f, 6.0f, &hit, &link,
                  &link_length) == LIBLIUI_RESULT_OK && !hit,
              "right-aligned run is not hit at the old left position");
        check(libliui_ui_document_table_link_at(
                  &canvas, &stretched, 145.0f, 6.0f, &hit, &link,
                  &link_length) == LIBLIUI_RESULT_OK && hit &&
                  std::string_view(link, link_length) == "run://a",
              "right-aligned run link uses the aligned content origin");
    }
    {
        const uint32_t document_alignments[4] = {
            LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT,
            LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER,
            LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_LEFT,
            LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_DEFAULT
        };
        libliui_ui_document_table_desc stretched = table;
        stretched.cell_alignments = document_alignments;
        stretched.flags = LIBLIUI_UI_DOCUMENT_TABLE_STRETCH;
        stretched.available_width = 300.0f;
        libliui_ui_document_block table_block{};
        table_block.struct_size = sizeof(table_block);
        table_block.style = LIBLIUI_UI_DOCUMENT_BLOCK_TABLE;
        table_block.table = &stretched;
        libliui_ui_document_desc containing{};
        containing.struct_size = sizeof(containing);
        containing.blocks = &table_block;
        containing.block_count = 1;
        libliui_ui_document_layout containing_layout{};
        containing_layout.struct_size = sizeof(containing_layout);
        check(libliui_ui_document_measure(
                  &canvas, &containing, 300.0f, &containing_layout) ==
                      LIBLIUI_RESULT_OK &&
                  std::fabs(containing_layout.width - 300.0f) < 0.01f &&
                  containing_layout.line_count >= 2,
              "Document measures a structured table block");
        check(libliui_ui_document_draw(
                  &canvas, &containing,
                  libliui_rect{0.0f, 0.0f, 300.0f,
                               containing_layout.height}) ==
                  LIBLIUI_RESULT_OK,
              "Document draws a structured table block");
        const libliui_result delegated_link = libliui_ui_document_link_at(
            &canvas, &containing, 300.0f, 145.0f, 6.0f, &hit,
            &link, &link_length);
        if (delegated_link != LIBLIUI_RESULT_OK || !hit) {
            std::fprintf(stderr,
                         "document table link result=%d hit=%d length=%u\n",
                         delegated_link, hit ? 1 : 0, link_length);
        }
        check(delegated_link == LIBLIUI_RESULT_OK && hit &&
                  std::string_view(link, link_length) == "run://a",
              "Document delegates table link hit-testing");

        libliui::ui::DocumentBuilder builder;
        builder.add_owned_table(stretched);
        std::vector<libliui::ui::DocumentBlock> owned_blocks;
        const auto owned = builder.make(owned_blocks);
        auto owned_view = libliui::ui::detail::make_document_view(owned);
        check(owned_view.has_value(),
              "DocumentBuilder table converts to the public C view");
        if (owned_view) {
            const auto public_owned =
                libliui::ui::detail::public_document_desc(owned, *owned_view);
            libliui_ui_document_layout owned_layout{};
            owned_layout.struct_size = sizeof(owned_layout);
            check(libliui_ui_document_measure(
                      &canvas, &public_owned, 300.0f, &owned_layout) ==
                          LIBLIUI_RESULT_OK &&
                      std::fabs(owned_layout.width - 300.0f) < 0.01f,
                  "DocumentBuilder owns a copied table descriptor");
        }

        libliui_ui_document_hit_tester *tester = nullptr;
        check(libliui_ui_document_hit_tester_create(theme, &tester) ==
                      LIBLIUI_RESULT_OK &&
                  tester != nullptr,
              "table offscreen tester create");
        if (tester != nullptr) {
            libliui_ui_document_layout offscreen_layout{};
            offscreen_layout.struct_size = sizeof(offscreen_layout);
            check(libliui_ui_document_hit_tester_measure(
                      tester, &containing, 300.0f, &offscreen_layout) ==
                          LIBLIUI_RESULT_OK &&
                      std::fabs(offscreen_layout.width -
                                containing_layout.width) < 0.01f &&
                      std::fabs(offscreen_layout.height -
                                containing_layout.height) < 0.01f,
                  "offscreen and canvas table layout match");
            check(libliui_ui_document_hit_tester_link_at(
                      tester, &containing, 300.0f, 145.0f, 6.0f, &hit,
                      &link, &link_length) == LIBLIUI_RESULT_OK && hit &&
                      std::string_view(link, link_length) == "run://a",
                  "offscreen table link hit uses aligned coordinates");
            libliui_ui_document_hit_tester_destroy(tester);
        }
    }
    {
        uint32_t neighbor_row = 99;
        uint32_t neighbor_column = 99;
        check(libliui_ui_document_table_cell_neighbor(
                  &table, 0, 0, LIBLIUI_UI_DOCUMENT_TABLE_MOVE_RIGHT,
                  &hit, &neighbor_row, &neighbor_column) ==
                  LIBLIUI_RESULT_OK &&
                  hit && neighbor_row == 0 && neighbor_column == 1,
              "table neighbor right");
        check(libliui_ui_document_table_cell_neighbor(
                  &table, 0, 0, LIBLIUI_UI_DOCUMENT_TABLE_MOVE_DOWN,
                  &hit, &neighbor_row, &neighbor_column) ==
                  LIBLIUI_RESULT_OK &&
                  hit && neighbor_row == 1 && neighbor_column == 0,
              "table neighbor down");
        check(libliui_ui_document_table_cell_neighbor(
                  &table, 0, 0, LIBLIUI_UI_DOCUMENT_TABLE_MOVE_LEFT,
                  &hit, &neighbor_row, &neighbor_column) ==
                  LIBLIUI_RESULT_OK &&
                  !hit,
              "table neighbor left edge");
        check(libliui_ui_document_table_cell_neighbor(
                  &table, 0, 0, LIBLIUI_UI_DOCUMENT_TABLE_MOVE_UP,
                  &hit, &neighbor_row, &neighbor_column) ==
                  LIBLIUI_RESULT_OK &&
                  !hit,
              "table neighbor top edge");
    }

    {
        // Block styles: CODE gets pad_x/pad_y and a box, QUOTE shifts the
        // text by bar+gap, RULE is a 1px hairline with no runs.
        libliui_ui_document_run text_run = run(
            "styled block", LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT);
        libliui_ui_document_block plain{};
        plain.struct_size = sizeof(plain);
        plain.runs = &text_run;
        plain.run_count = 1;
        plain.spacing_before = 4.0f;
        plain.spacing_after = 6.0f;
        libliui_ui_document_run mono_run = text_run;
        mono_run.flags = LIBLIUI_UI_DOCUMENT_RUN_MONO;
        libliui_ui_document_run inline_run = mono_run;
        inline_run.flags |= LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE;
        libliui_ui_document_block mono = plain;
        mono.runs = &mono_run;
        libliui_ui_document_block inline_code = plain;
        inline_code.runs = &inline_run;
        libliui_ui_document_block code = plain;
        code.style = LIBLIUI_UI_DOCUMENT_BLOCK_CODE;
        code.pad_x = 10.0f;
        code.pad_y = 6.0f;
        libliui_ui_document_block quote = plain;
        quote.style = LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE;
        quote.pad_x = 2.0f;
        quote.pad_y = 3.0f;
        libliui_ui_document_block rule{};
        rule.struct_size = sizeof(rule);
        rule.spacing_before = 4.0f;
        rule.spacing_after = 6.0f;
        rule.style = LIBLIUI_UI_DOCUMENT_BLOCK_RULE;
        libliui_ui_document_block blocks[] = {
            plain, code, quote, rule, inline_code
        };
        libliui_ui_document_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.blocks = blocks;
        desc.block_count = 5;

        libliui_ui_document_layout styled_layout{};
        styled_layout.struct_size = sizeof(styled_layout);
        check(libliui_ui_document_measure(&canvas, &desc, 400.0f,
                                          &styled_layout) ==
                  LIBLIUI_RESULT_OK,
              "styled document measure");

        libliui_ui_document_desc single{};
        single.struct_size = sizeof(single);
        single.blocks = &plain;
        single.block_count = 1;
        libliui_ui_document_layout plain_layout{};
        plain_layout.struct_size = sizeof(plain_layout);
        libliui_ui_document_desc code_only{};
        code_only.struct_size = sizeof(code_only);
        code_only.blocks = &code;
        code_only.block_count = 1;
        libliui_ui_document_layout code_layout{};
        code_layout.struct_size = sizeof(code_layout);
        check(libliui_ui_document_measure(&canvas, &single, 400.0f,
                                          &plain_layout) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_ui_document_measure(&canvas, &code_only, 400.0f,
                                              &code_layout) ==
                      LIBLIUI_RESULT_OK,
              "plain and code block measure");
        libliui_ui_document_desc mono_only{};
        mono_only.struct_size = sizeof(mono_only);
        mono_only.blocks = &mono;
        mono_only.block_count = 1;
        libliui_ui_document_desc inline_only{};
        inline_only.struct_size = sizeof(inline_only);
        inline_only.blocks = &inline_code;
        inline_only.block_count = 1;
        libliui_ui_document_layout mono_layout{};
        mono_layout.struct_size = sizeof(mono_layout);
        libliui_ui_document_layout inline_layout{};
        inline_layout.struct_size = sizeof(inline_layout);
        check(libliui_ui_document_measure(
                  &canvas, &mono_only, 400.0f, &mono_layout) ==
                      LIBLIUI_RESULT_OK &&
                  libliui_ui_document_measure(
                      &canvas, &inline_only, 400.0f, &inline_layout) ==
                      LIBLIUI_RESULT_OK,
              "mono and inline-code measure");
        check(std::fabs(mono_layout.width - inline_layout.width) < 0.01f &&
                  std::fabs(mono_layout.height - inline_layout.height) <
                      0.01f &&
                  mono_layout.line_count == inline_layout.line_count,
              "inline-code background does not affect text layout");
        check(std::fabs(code_layout.height -
                        (plain_layout.height + 12.0f)) < 0.01f,
              "CODE block adds pad_y above and below its text");
        check(code_layout.width >= plain_layout.width + 20.0f - 0.01f,
              "CODE block reports pad_x on both sides");
        libliui_ui_document_layout quote_only{};
        quote_only.struct_size = sizeof(quote_only);
        libliui_ui_document_desc quote_desc{};
        quote_desc.struct_size = sizeof(quote_desc);
        quote_desc.blocks = &quote;
        quote_desc.block_count = 1;
        check(libliui_ui_document_measure(&canvas, &quote_desc, 400.0f,
                                          &quote_only) ==
                  LIBLIUI_RESULT_OK,
              "quote block measure");
        check(std::fabs(quote_only.height -
                        (plain_layout.height + 6.0f)) < 0.01f,
              "QUOTE block adds pad_y and keeps the bar inside the block");

        // Line-to-line geometry: the rule is exactly spacing + 1px.
        libliui_ui_document_desc rule_desc{};
        rule_desc.struct_size = sizeof(rule_desc);
        rule_desc.blocks = &rule;
        rule_desc.block_count = 1;
        libliui_ui_document_layout rule_layout{};
        rule_layout.struct_size = sizeof(rule_layout);
        check(libliui_ui_document_measure(&canvas, &rule_desc, 400.0f,
                                          &rule_layout) ==
                      LIBLIUI_RESULT_OK &&
                  std::fabs(rule_layout.height - 11.0f) < 0.01f,
              "RULE block is spacing plus a 1px hairline");

        // Hit testing inside the CODE padding misses; inside the text hits.
        libliui_ui_document_desc code_and_rule{};
        libliui_ui_document_block code_pair[] = {code, rule};
        code_and_rule.struct_size = sizeof(code_and_rule);
        code_and_rule.blocks = code_pair;
        code_and_rule.block_count = 2;
        libliui_ui_document_position pos{};
        pos.struct_size = sizeof(pos);
        check(libliui_ui_document_position_at(
                  &canvas, &code_and_rule, 400.0f, 3.0f, 4.0f + 2.0f,
                  &pos) == LIBLIUI_RESULT_OK &&
                  !pos.hit,
              "position inside CODE padding misses");
        pos.hit = false;
        check(libliui_ui_document_position_at(
                  &canvas, &code_only, 400.0f, 10.0f + 1.0f + 2.0f,
                  code_layout.height * 0.5f, &pos) == LIBLIUI_RESULT_OK &&
                  pos.hit && pos.block == 0,
              "position inside CODE text hits");
        // An old 32-byte block (no style fields) is still accepted.
        libliui_ui_document_block legacy{};
        legacy.struct_size =
            static_cast<std::uint32_t>(offsetof(
                libliui_ui_document_block, style));
        legacy.runs = &text_run;
        legacy.run_count = 1;
        libliui_ui_document_desc legacy_desc{};
        legacy_desc.struct_size = sizeof(legacy_desc);
        legacy_desc.blocks = &legacy;
        legacy_desc.block_count = 1;
        libliui_ui_document_layout legacy_layout{};
        legacy_layout.struct_size = sizeof(legacy_layout);
        check(libliui_ui_document_measure(&canvas, &legacy_desc, 400.0f,
                                          &legacy_layout) ==
                  LIBLIUI_RESULT_OK,
              "32-byte legacy block without style fields still measures");
        // Unknown style bits and RULE with runs are rejected.
        libliui_ui_document_block invalid = plain;
        invalid.style = 1u << 20;
        libliui_ui_document_desc invalid_desc{};
        invalid_desc.struct_size = sizeof(invalid_desc);
        invalid_desc.blocks = &invalid;
        invalid_desc.block_count = 1;
        libliui_ui_document_layout invalid_layout{};
        invalid_layout.struct_size = sizeof(invalid_layout);
        check(libliui_ui_document_measure(&canvas, &invalid_desc, 400.0f,
                                          &invalid_layout) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "unknown block style bits are rejected");
        libliui_ui_document_block rule_with_runs = plain;
        rule_with_runs.style = LIBLIUI_UI_DOCUMENT_BLOCK_RULE;
        invalid_desc.blocks = &rule_with_runs;
        check(libliui_ui_document_measure(&canvas, &invalid_desc, 400.0f,
                                          &invalid_layout) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "RULE block with text runs is rejected");
        // Drawing the styled document (and a selection over it) succeeds.
        check(libliui_ui_document_draw(
                  &canvas, &desc,
                  libliui_rect{0.0f, 0.0f, 400.0f,
                               styled_layout.height}) == LIBLIUI_RESULT_OK,
              "styled document draw");
        libliui_ui_document_selection selection{};
        selection.struct_size = sizeof(selection);
        selection.start_block = 1;
        selection.start_byte = 0;
        selection.end_block = 1;
        selection.end_byte = 4;
        check(libliui_ui_document_draw_selection(
                  &canvas, &desc,
                  libliui_rect{0.0f, 0.0f, 400.0f,
                               styled_layout.height},
                  &selection) == LIBLIUI_RESULT_OK,
              "styled document selection draw");
    }

    libliui_ui_theme_destroy(theme);
    return failures - before;
}
