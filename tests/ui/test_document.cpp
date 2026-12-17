#include <cstdio>
#include <string_view>

#include "internal.hpp"
#include "libliui/ui/document.h"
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
