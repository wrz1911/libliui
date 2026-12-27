#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "libliui/agency/agency.h"
#include "libliui/agency/text_surface.h"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

constexpr double kOriginX = 10.0;
constexpr double kOriginY = 20.0;
constexpr double kCellWidth = 8.0;
constexpr double kCellHeight = 16.0;
const char *const kActions[] = {"focus", "input"};
const char *const kCellA = "A";
const char *const kCellWide = "界";
const char *const kCellCombining = "e\xCC\x81";
const char *const kCellEmoji = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9"
                               "\xE2\x80\x8D\xF0\x9F\x91\xA7\xE2\x80\x8D"
                               "\xF0\x9F\x91\xA6";

libliui_agency_text_cell cell(const char *utf8, std::uint32_t length,
                              std::uint32_t column, std::uint32_t span) {
    libliui_agency_text_cell result{};
    result.struct_size = sizeof(result);
    result.utf8 = utf8;
    result.utf8_length = length;
    result.column = column;
    result.span = span;
    return result;
}

libliui_agency_text_surface_line line(
    const libliui_agency_text_cell *cells, std::uint32_t count) {
    libliui_agency_text_surface_line result{};
    result.struct_size = sizeof(result);
    result.cells = cells;
    result.cell_count = count;
    return result;
}

libliui_agency_text_surface make_surface(
    const libliui_agency_text_surface_line *lines, std::uint32_t count) {
    libliui_agency_text_surface result{};
    result.struct_size = sizeof(result);
    result.lines = lines;
    result.line_count = count;
    result.origin_x = kOriginX;
    result.origin_y = kOriginY;
    result.cell_width = kCellWidth;
    result.cell_height = kCellHeight;
    result.caret = 11;
    result.anchor = 2;
    result.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                   LIBLIUI_AGENCY_NODE_FOCUSED;
    result.id = "terminal";
    result.parent = "root";
    result.name = "Terminal";
    result.description = "terminal screen";
    result.help_text = "Type to send input";
    result.bounds[0] = 0.0;
    result.bounds[1] = 0.0;
    result.bounds[2] = 200.0;
    result.bounds[3] = 120.0;
    result.actions = kActions;
    result.action_count = 2;
    return result;
}

libliui_result measure(const libliui_agency_text_surface &surface,
                       std::uint32_t &value_length,
                       std::uint32_t &rect_count) {
    return libliui_agency_text_surface_measure(&surface, &value_length,
                                               &rect_count);
}

struct Projected {
    libliui_agency_node_desc node{};
    std::vector<char> value;
    std::vector<double> rects;
    libliui_result result = LIBLIUI_RESULT_OK;
};

Projected project(const libliui_agency_text_surface &surface) {
    Projected projected;
    projected.node.struct_size = sizeof(projected.node);
    std::uint32_t value_length = 0;
    std::uint32_t rect_count = 0;
    projected.result = libliui_agency_text_surface_measure(
        &surface, &value_length, &rect_count);
    if (projected.result != LIBLIUI_RESULT_OK) {
        return projected;
    }
    projected.value.assign(static_cast<std::size_t>(value_length) + 1, '\0');
    projected.rects.assign(rect_count * 4u, 0.0);
    projected.result = libliui_agency_text_surface_project(
        &surface, &projected.node, projected.value.data(),
        value_length + 1,
        rect_count == 0 ? nullptr : projected.rects.data(), rect_count);
    return projected;
}

bool near(double actual, double expected) {
    return std::abs(actual - expected) < 0.001;
}

bool rect_is(const Projected &projected, std::uint32_t index, double x,
             double y, double width, double height) {
    const double *rect = projected.rects.data() + index * 4u;
    return near(rect[0], x) && near(rect[1], y) && near(rect[2], width) &&
           near(rect[3], height);
}

bool position_is(const libliui_agency_text_surface &surface,
                 std::uint32_t byte_offset, std::uint32_t expected_line,
                 std::uint32_t expected_column, std::uint32_t expected_span) {
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::uint32_t span = 0;
    return libliui_agency_text_surface_position(
               &surface, byte_offset, &line, &column, &span) ==
               LIBLIUI_RESULT_OK &&
           line == expected_line && column == expected_column &&
           span == expected_span;
}

bool offset_is(const libliui_agency_text_surface &surface, std::uint32_t line,
               std::uint32_t column, std::uint32_t expected_byte) {
    std::uint32_t offset = 0;
    return libliui_agency_text_surface_offset(&surface, line, column,
                                              &offset) ==
               LIBLIUI_RESULT_OK &&
           offset == expected_byte;
}

} // namespace

int main() {
    libliui_agency_text_cell cells0[] = {cell(kCellA, 1, 0, 1),
                                         cell(kCellWide, 3, 2, 2)};
    libliui_agency_text_cell cells1[] = {cell(kCellCombining, 3, 0, 1)};
    libliui_agency_text_cell cells2[] = {cell(kCellEmoji, 25, 1, 2)};
    const libliui_agency_text_surface_line lines[] = {
        line(cells0, 2), line(cells1, 1), line(cells2, 1)};
    libliui_agency_text_surface surface = make_surface(lines, 3);
    const std::string emoji(kCellEmoji, 25);
    const std::string expected =
        std::string("A 界\n") + kCellCombining + "\n " + emoji;

    {
        std::uint32_t value_length = 0;
        std::uint32_t rect_count = 0;
        check(measure(surface, value_length, rect_count) == LIBLIUI_RESULT_OK,
              "surface measure succeeds");
        check(value_length == 36, "value counts UTF-8 bytes including newlines");
        check(rect_count == 15, "rects count code points including newlines");
    }

    {
        Projected projected = project(surface);
        check(projected.result == LIBLIUI_RESULT_OK, "surface project succeeds");
        check(projected.value.size() == 37 &&
                  std::strcmp(projected.value.data(), expected.c_str()) == 0,
              "projected value joins lines with newlines");
        check(projected.node.role != nullptr &&
                  std::strcmp(projected.node.role, "terminal") == 0,
              "surface node uses the terminal role");
        check(projected.node.value == projected.value.data(),
              "node borrows the caller value buffer");
        check(projected.node.id != nullptr &&
                  std::strcmp(projected.node.id, "terminal") == 0 &&
                  projected.node.parent != nullptr &&
                  std::strcmp(projected.node.parent, "root") == 0,
              "node identity is copied from the surface");
        check(projected.node.name != nullptr &&
                  std::strcmp(projected.node.name, "Terminal") == 0 &&
                  projected.node.help_text != nullptr &&
                  std::strcmp(projected.node.help_text,
                              "Type to send input") == 0,
              "node text metadata is copied from the surface");
        check(projected.node.actions == kActions &&
                  projected.node.action_count == 2,
              "surface actions stay in caller order");
        check((projected.node.flags & LIBLIUI_AGENCY_NODE_HAS_TEXT) != 0 &&
                  (projected.node.flags & LIBLIUI_AGENCY_NODE_FOCUSED) != 0 &&
                  (projected.node.flags & LIBLIUI_AGENCY_NODE_EDITABLE) == 0,
              "surface sets HAS_TEXT and keeps requested flags");
        check(projected.node.caret == 11 && projected.node.anchor == 2,
              "surface keeps caret and anchor byte offsets");
        check(projected.node.text_rect_count == 15, "node carries 15 rects");
        check(projected.node.bounds[2] == 200.0 &&
                  projected.node.bounds[3] == 120.0,
              "node keeps surface bounds");

        check(rect_is(projected, 0, 10.0, 20.0, 8.0, 16.0),
              "single-width cluster rect starts at its column");
        check(rect_is(projected, 1, 18.0, 20.0, 8.0, 16.0),
              "blank gap column gets one space rect");
        check(rect_is(projected, 2, 26.0, 20.0, 16.0, 16.0),
              "wide cluster rect covers both columns");
        check(rect_is(projected, 3, 42.0, 20.0, 0.0, 16.0),
              "newline rect is zero-width at the line end");
        check(rect_is(projected, 4, 10.0, 36.0, 8.0, 16.0) &&
                  rect_is(projected, 5, 10.0, 36.0, 8.0, 16.0),
              "combining mark shares its base cell rect");
        check(rect_is(projected, 6, 18.0, 36.0, 0.0, 16.0),
              "second line newline sits at its own end column");
        check(rect_is(projected, 7, 10.0, 52.0, 8.0, 16.0),
              "blank column before an emoji cluster gets its own rect");
        for (std::uint32_t index = 8; index < 15; ++index) {
            check(rect_is(projected, index, 18.0, 52.0, 16.0, 16.0),
                  "every code point of an emoji cluster shares its cell rect");
        }

        check(offset_is(surface, 0, 0, 0) && offset_is(surface, 0, 1, 1) &&
                  offset_is(surface, 0, 2, 2) &&
                  offset_is(surface, 0, 3, 2) &&
                  offset_is(surface, 0, 4, 5) &&
                  offset_is(surface, 0, 99, 5),
              "cell to byte offset maps gaps, wide trailing columns and ends");
        check(offset_is(surface, 1, 0, 6) && offset_is(surface, 1, 1, 9),
              "cell to byte offset maps combining cluster lines");
        check(offset_is(surface, 2, 0, 10) && offset_is(surface, 2, 1, 11) &&
                  offset_is(surface, 2, 2, 11) &&
                  offset_is(surface, 2, 99, 36),
              "cell to byte offset maps emoji clusters and value end");

        check(position_is(surface, 0, 0, 0, 1) &&
                  position_is(surface, 1, 0, 1, 1) &&
                  position_is(surface, 2, 0, 2, 2) &&
                  position_is(surface, 5, 0, 4, 0),
              "byte offset to cell maps single, gap, wide and newline");
        check(position_is(surface, 6, 1, 0, 1) &&
                  position_is(surface, 7, 1, 0, 1) &&
                  position_is(surface, 9, 1, 1, 0),
              "byte offset to cell maps combining marks to the base cell");
        check(position_is(surface, 10, 2, 0, 1) &&
                  position_is(surface, 11, 2, 1, 2) &&
                  position_is(surface, 15, 2, 1, 2) &&
                  position_is(surface, 36, 2, 3, 0),
              "byte offset to cell maps emoji cluster code points and end");

        std::uint32_t line = 0;
        std::uint32_t column = 0;
        std::uint32_t span = 0;
        std::uint32_t offset = 0;
        check(libliui_agency_text_surface_position(&surface, 3, &line, &column,
                                                   &span) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "position rejects an offset inside a code point");
        check(libliui_agency_text_surface_position(&surface, 37, &line, &column,
                                                   &span) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "position rejects an offset past the value");
        check(libliui_agency_text_surface_offset(&surface, 3, 0, &offset) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "offset rejects an out-of-range line");

        libliui_agency_world_desc world_desc{};
        world_desc.struct_size = sizeof(world_desc);
        world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
        world_desc.app_name = "surface-test";
        world_desc.app_version = "0";
        libliui_agency_world *world = nullptr;
        check(libliui_agency_world_create(&world_desc, &world) ==
                      LIBLIUI_RESULT_OK &&
                  world != nullptr,
              "World can be created for surface projection");
        if (world != nullptr) {
            check(libliui_agency_world_set_node(world, &projected.node) ==
                      LIBLIUI_RESULT_OK,
                  "projected terminal node publishes to the World");
            const std::uint64_t first_seq =
                libliui_agency_world_seq(world);
            char *json = nullptr;
            check(libliui_agency_world_snapshot_json(world, &json) ==
                          LIBLIUI_RESULT_OK &&
                      json != nullptr,
                  "World snapshot is available");
            if (json != nullptr) {
                const auto snapshot = nlohmann::json::parse(json);
                libliui_agency_string_free(json);
                check(!snapshot["nodes"].empty(),
                      "World snapshot has projected nodes");
                if (!snapshot["nodes"].empty()) {
                    const auto &node = snapshot["nodes"][0];
                    check(node["role"] == "terminal",
                          "World snapshot keeps the terminal role");
                    check(node["value"] == expected,
                          "World snapshot carries the projected value");
                    check(node["text"]["caret"] == 11 &&
                              node["text"]["anchor"] == 2 &&
                              node["text"]["editable"] == false,
                          "World snapshot carries caret and anchor bytes");
                    check(node["text"]["rects"].size() == 15 &&
                              node["text"]["rects"][1][0] == 18.0 &&
                              node["text"]["rects"][2][2] == 16.0 &&
                              node["text"]["rects"][3][2] == 0.0,
                          "World snapshot carries per-code-point rects");
                    check(node["actions"].size() == 2 &&
                              node["actions"][0] == "focus" &&
                              node["actions"][1] == "input",
                          "World snapshot keeps surface action order");
                }
            }
            check(libliui_agency_world_set_node(world, &projected.node) ==
                      LIBLIUI_RESULT_OK &&
                      libliui_agency_world_seq(world) == first_seq,
                  "republishing an unchanged surface emits no new event");

            libliui_agency_text_surface scrolled = surface;
            scrolled.lines = &lines[2];
            scrolled.line_count = 1;
            scrolled.caret = 0;
            scrolled.anchor = 0;
            Projected shifted = project(scrolled);
            const std::string shifted_value = " " + emoji;
            check(shifted.result == LIBLIUI_RESULT_OK &&
                      shifted.node.value == shifted_value &&
                      shifted.node.text_rect_count == 8,
                  "scrolled projection replaces the visible value");
            check(rect_is(shifted, 0, 10.0, 20.0, 8.0, 16.0) &&
                      rect_is(shifted, 1, 18.0, 20.0, 16.0, 16.0) &&
                      rect_is(shifted, 7, 18.0, 20.0, 16.0, 16.0),
                  "scrolled projection moves rects to the new top row");
            check(libliui_agency_world_set_node(world, &shifted.node) ==
                          LIBLIUI_RESULT_OK &&
                      libliui_agency_world_seq(world) > first_seq,
                  "a changed surface publishes a new World revision");
            char *scrolled_json = nullptr;
            check(libliui_agency_world_snapshot_json(world, &scrolled_json) ==
                          LIBLIUI_RESULT_OK &&
                      scrolled_json != nullptr,
                  "scrolled snapshot is available");
            if (scrolled_json != nullptr) {
                const auto snapshot = nlohmann::json::parse(scrolled_json);
                libliui_agency_string_free(scrolled_json);
                check(!snapshot["nodes"].empty() &&
                          snapshot["nodes"][0]["value"] == shifted_value,
                      "World snapshot reflects the scrolled window");
            }
            libliui_agency_world_destroy(world);
        }
    }

    {
        libliui_agency_text_surface bad = surface;
        std::uint32_t value_length = 0;
        std::uint32_t rect_count = 0;
        check(libliui_agency_text_surface_measure(nullptr, &value_length,
                                                  &rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "measure rejects a null surface");
        check(libliui_agency_text_surface_measure(&bad, nullptr, nullptr) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "measure requires at least one output");
        bad = surface;
        bad.id = nullptr;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface requires a node id");
        bad = surface;
        bad.cell_width = 0.0;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects a zero cell width");
        bad = surface;
        bad.cell_height = std::nan("");
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects a non-finite cell height");
        bad = surface;
        bad.bounds[0] = std::nan("");
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects non-finite bounds");
        bad = surface;
        bad.caret = 3;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects a caret inside a code point");
        bad = surface;
        bad.caret = 37;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects a caret past the value");
        bad = surface;
        bad.anchor = 4;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects an anchor inside a code point");
        bad = surface;
        bad.flags |= (1u << 30);
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects unknown node flags");
        bad = surface;
        bad.flags |= LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects numeric flags without numeric fields");
        bad = surface;
        bad.action_count = 1;
        bad.actions = nullptr;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects actions without an array");
    }

    {
        libliui_agency_text_cell overlap[] = {cell(kCellA, 1, 0, 1),
                                              cell(kCellWide, 3, 0, 2)};
        const libliui_agency_text_surface_line bad_lines[] = {
            line(overlap, 2)};
        libliui_agency_text_surface bad = make_surface(bad_lines, 1);
        std::uint32_t value_length = 0;
        std::uint32_t rect_count = 0;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects overlapping cells");

        libliui_agency_text_cell unsorted[] = {cell(kCellWide, 3, 2, 2),
                                               cell(kCellA, 1, 0, 1)};
        const libliui_agency_text_surface_line unsorted_lines[] = {
            line(unsorted, 2)};
        bad = make_surface(unsorted_lines, 1);
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects out-of-order cells");

        libliui_agency_text_cell zero_span[] = {cell(kCellA, 1, 0, 0)};
        const libliui_agency_text_surface_line span_lines[] = {
            line(zero_span, 1)};
        bad = make_surface(span_lines, 1);
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects a zero span");

        libliui_agency_text_cell invalid_utf8[] = {cell("\xFF", 1, 0, 1)};
        const libliui_agency_text_surface_line utf8_lines[] = {
            line(invalid_utf8, 1)};
        bad = make_surface(utf8_lines, 1);
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects invalid UTF-8 clusters");

        libliui_agency_text_cell control[] = {cell("\x01", 1, 0, 1)};
        const libliui_agency_text_surface_line control_lines[] = {
            line(control, 1)};
        bad = make_surface(control_lines, 1);
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects control characters in clusters");

        libliui_agency_text_cell past_limit[] = {cell(kCellA, 1, 1048576, 1)};
        const libliui_agency_text_surface_line limit_lines[] = {
            line(past_limit, 1)};
        bad = make_surface(limit_lines, 1);
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects cells past the column limit");

        libliui_agency_text_cell blank[] = {cell(nullptr, 0, 0, 2)};
        const libliui_agency_text_surface_line blank_lines[] = {
            line(blank, 1)};
        bad = make_surface(blank_lines, 1);
        bad.caret = 0;
        bad.anchor = 0;
        check(measure(bad, value_length, rect_count) == LIBLIUI_RESULT_OK &&
                  value_length == 2 && rect_count == 2,
              "empty cluster is a blank cell with span spaces");
        Projected blank_projected = project(bad);
        check(blank_projected.result == LIBLIUI_RESULT_OK &&
                  blank_projected.node.value != nullptr &&
                  std::strcmp(blank_projected.node.value, "  ") == 0 &&
                  rect_is(blank_projected, 0, 10.0, 20.0, 8.0, 16.0) &&
                  rect_is(blank_projected, 1, 18.0, 20.0, 8.0, 16.0),
              "blank cell projects per-column space rects");

        libliui_agency_text_surface_line short_line{};
        short_line.struct_size = sizeof(short_line) - 1;
        const libliui_agency_text_surface_line short_lines[] = {short_line};
        bad = make_surface(short_lines, 1);
        bad.caret = 0;
        bad.anchor = 0;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects undersized line descriptors");

        libliui_agency_text_cell short_cell = cell(kCellA, 1, 0, 1);
        short_cell.struct_size = sizeof(short_cell) - 1;
        const libliui_agency_text_surface_line short_cell_lines[] = {
            line(&short_cell, 1)};
        bad = make_surface(short_cell_lines, 1);
        bad.caret = 0;
        bad.anchor = 0;
        check(measure(bad, value_length, rect_count) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "surface rejects undersized cell descriptors");
    }

    {
        libliui_agency_text_surface empty = surface;
        empty.lines = nullptr;
        empty.line_count = 0;
        empty.caret = 0;
        empty.anchor = 0;
        std::uint32_t value_length = 1;
        std::uint32_t rect_count = 1;
        check(measure(empty, value_length, rect_count) == LIBLIUI_RESULT_OK &&
                  value_length == 0 && rect_count == 0,
              "empty surface measures an empty value and no rects");
        Projected projected = project(empty);
        check(projected.result == LIBLIUI_RESULT_OK &&
                  projected.value.size() == 1 &&
                  projected.value[0] == '\0' &&
                  projected.node.text_rect_count == 0 &&
                  projected.node.text_rects == nullptr,
              "empty surface projects an empty terminal node");
        std::uint32_t offset = 0;
        std::uint32_t line = 0;
        std::uint32_t column = 0;
        std::uint32_t span = 0;
        check(libliui_agency_text_surface_offset(&empty, 0, 0, &offset) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "offset requires at least one line");
        check(libliui_agency_text_surface_position(&empty, 0, &line, &column,
                                                   &span) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "position requires at least one line");
    }

    {
        libliui_agency_text_cell cells0[] = {cell(kCellA, 1, 0, 1),
                                             cell(kCellWide, 3, 2, 2)};
        libliui_agency_text_cell cells1[] = {cell(kCellCombining, 3, 0, 1)};
        libliui_agency_text_cell cells2[] = {cell(kCellEmoji, 25, 1, 2)};
        const libliui_agency_text_surface_line lines[] = {
            line(cells0, 2), line(cells1, 1), line(cells2, 1)};
        libliui_agency_text_surface full = make_surface(lines, 3);
        libliui_agency_node_desc node{};
        char value[37]{};
        double rects[15 * 4]{};
        check(libliui_agency_text_surface_project(&full, &node, value, 36,
                                                  rects, 15) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "project rejects a value buffer without room for the NUL");
        node.struct_size = sizeof(node);
        check(libliui_agency_text_surface_project(&full, &node, value, 37,
                                                  rects, 14) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "project rejects an undersized rect buffer");
        check(libliui_agency_text_surface_project(&full, &node, value, 37,
                                                  nullptr, 15) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "project rejects a missing rect buffer");
        libliui_agency_node_desc short_node{};
        short_node.struct_size = sizeof(short_node) - 1;
        check(libliui_agency_text_surface_project(&full, &short_node, value,
                                                  37, rects, 15) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "project requires a full node descriptor");
        check(libliui_agency_text_surface_project(&full, &node, nullptr, 37,
                                                  rects, 15) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "project requires a value buffer");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d agency text surface check(s) failed\n",
                     failures);
        return 1;
    }
    std::printf("Agency text surface test passed\n");
    return 0;
}
