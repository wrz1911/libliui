#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "internal.hpp"
#include "libliui/core/text.h"
#include "libliui/core/font.hpp"
#include "libliui/core/text_layout.h"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL text_layout: %s\n", message);
        ++failures;
    }
}

libliui_text_style style(float size, libliui_color color,
                         std::uint32_t flags = 0) {
    libliui_text_style result{};
    result.struct_size = sizeof(result);
    result.flags = flags;
    result.size = size;
    result.color = color;
    return result;
}

libliui_core_text_run run(const char *text, libliui_text_style text_style,
                          std::uint32_t tag = 0) {
    libliui_core_text_run result{};
    result.struct_size = sizeof(result);
    result.utf8 = text;
    result.utf8_length = static_cast<std::uint32_t>(std::strlen(text));
    result.style = text_style;
    result.tag = tag;
    return result;
}

struct RectCollector {
    std::vector<libliui_rect> rects;
};

struct LineCollector {
    std::vector<libliui_core_text_line> lines;
};

void collect_rect(void *userdata, libliui_rect rect) {
    static_cast<RectCollector *>(userdata)->rects.push_back(rect);
}

void collect_line(void *userdata, const libliui_core_text_line *line) {
    if (line != nullptr) {
        static_cast<LineCollector *>(userdata)->lines.push_back(*line);
    }
}

} // namespace

int text_layout_failures() {
    libliui::text::Fonts fonts;
    libliui::text::Shaper shaper(fonts);
    libliui::ui::Painter painter{shaper, fonts};
    libliui_core_canvas canvas{};
    canvas.painter = &painter;
    canvas.active = true;
    canvas.width = 600.0f;
    canvas.height = 400.0f;
    canvas.scale = 1.0f;

    const std::uint16_t family_regular =
        fonts.family_face("Noto Sans", 0);
    check(family_regular != libliui::text::no_face,
          "run-level family resolves Noto Sans");
    const std::uint16_t family_italic =
        fonts.family_face("Noto Sans", libliui::text::italic);
    check(family_italic != libliui::text::no_face &&
              family_italic != family_regular,
          "run-level italic resolves the family's italic face");

    const libliui_text_style body =
        style(14.0f, libliui_color{1.0f, 1.0f, 1.0f, 1.0f});
    const libliui_text_style bold =
        style(14.0f, libliui_color{1.0f, 0.5f, 0.2f, 1.0f},
              LIBLIUI_TEXT_STYLE_BOLD);
    const libliui_text_style underline =
        style(14.0f, libliui_color{0.4f, 0.8f, 1.0f, 1.0f},
              LIBLIUI_TEXT_STYLE_UNDERLINE);
    const libliui_text_style decorated =
        style(16.0f, libliui_color{1.0f, 0.5f, 0.2f, 1.0f},
              LIBLIUI_TEXT_STYLE_STRIKETHROUGH |
                  LIBLIUI_TEXT_STYLE_OVERLINE);

    libliui_core_text_run simple[] = {
        run("Hello ", body, 11),
        run("world", bold, 22),
    };
    libliui_core_text_layout layout{};
    layout.struct_size = sizeof(layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, simple, 2, 400.0f, &layout) == LIBLIUI_RESULT_OK,
          "measure simple");
    check(layout.width > 0.0f && layout.height > 0.0f,
          "simple has extent");
    check(layout.line_count == 1, "simple is one line");
    libliui_core_text_layout repeated{};
    repeated.struct_size = sizeof(repeated);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, simple, 2, 400.0f, &repeated) == LIBLIUI_RESULT_OK,
          "measure repeated simple layout");
    check(repeated.width == layout.width &&
              repeated.height == layout.height &&
              repeated.line_count == layout.line_count,
          "repeated layout resolves through the cache consistently");

    libliui_core_text_run decorated_run[] = {
        run("decorated text", decorated, 41),
    };
    libliui_core_text_layout decorated_layout{};
    decorated_layout.struct_size = sizeof(decorated_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, decorated_run, 1, 400.0f, &decorated_layout) ==
              LIBLIUI_RESULT_OK &&
              decorated_layout.width > 0.0f,
          "measure accepts strikethrough and overline styles");

    libliui_text_style tall_style = body;
    tall_style.line_height = 40.0f;
    libliui_core_text_run tall_run[] = {
        run("a\nb", tall_style, 42),
    };
    libliui_core_text_layout tall_layout{};
    tall_layout.struct_size = sizeof(tall_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, tall_run, 1, 400.0f, &tall_layout) ==
              LIBLIUI_RESULT_OK,
          "measure line-height style");
    check(tall_layout.line_count == 2 &&
              tall_layout.height >= 80.0f - 0.01f,
          "line height enlarges every line box and total height");

    libliui_text_style spaced_style = body;
    spaced_style.letter_spacing = 10.0f;
    libliui_core_text_run plain_pair[] = {run("ab", body, 43)};
    libliui_core_text_run spaced_pair[] = {run("ab", spaced_style, 43)};
    libliui_core_text_layout plain_pair_layout{};
    plain_pair_layout.struct_size = sizeof(plain_pair_layout);
    libliui_core_text_layout spaced_pair_layout{};
    spaced_pair_layout.struct_size = sizeof(spaced_pair_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, plain_pair, 1, 400.0f, &plain_pair_layout) ==
              LIBLIUI_RESULT_OK &&
              libliui_core_canvas_measure_text_runs(
                  &canvas, spaced_pair, 1, 400.0f,
                  &spaced_pair_layout) == LIBLIUI_RESULT_OK,
          "measure letter-spacing style");
    check(std::fabs((spaced_pair_layout.width -
                     plain_pair_layout.width) - 10.0f) < 0.1f,
          "letter spacing adds one gap between two clusters");
    libliui_core_text_caret_info plain_caret{};
    plain_caret.struct_size = sizeof(plain_caret);
    libliui_core_text_caret_info spaced_caret{};
    spaced_caret.struct_size = sizeof(spaced_caret);
    check(libliui_core_canvas_text_runs_caret(
              &canvas, plain_pair, 1, 400.0f, 1,
              LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &plain_caret) ==
              LIBLIUI_RESULT_OK &&
              libliui_core_canvas_text_runs_caret(
                  &canvas, spaced_pair, 1, 400.0f, 1,
                  LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &spaced_caret) ==
                  LIBLIUI_RESULT_OK &&
              std::fabs((spaced_caret.rect.x - plain_caret.rect.x) -
                        10.0f) < 0.1f,
          "caret uses the same letter-spacing advance");

    libliui_text_style italic_style = body;
    italic_style.flags |= LIBLIUI_TEXT_STYLE_ITALIC;
    libliui_core_text_run italic_run[] = {run("Italic", italic_style, 44)};
    libliui_core_text_layout italic_layout{};
    italic_layout.struct_size = sizeof(italic_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, italic_run, 1, 400.0f, &italic_layout) ==
              LIBLIUI_RESULT_OK &&
              italic_layout.width > 0.0f,
          "italic flag is accepted by the text layout");
    libliui_text_style family_style = body;
    family_style.family = "Noto Sans";
    family_style.family_length =
        static_cast<std::uint32_t>(std::strlen(family_style.family));
    family_style.weight = 600;
    libliui_core_text_run family_run[] = {
        run("Family 字体", family_style, 45),
    };
    libliui_core_text_layout family_layout{};
    family_layout.struct_size = sizeof(family_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, family_run, 1, 400.0f, &family_layout) ==
              LIBLIUI_RESULT_OK &&
              family_layout.width > 0.0f,
          "run-level family and weight reach the layout");
    libliui_text_style legacy_style = body;
    legacy_style.struct_size =
        static_cast<std::uint32_t>(offsetof(libliui_text_style, weight));
    libliui_core_text_run legacy_style_run[] = {
        run("legacy", legacy_style, 46),
    };
    libliui_core_text_layout legacy_style_layout{};
    legacy_style_layout.struct_size = sizeof(legacy_style_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, legacy_style_run, 1, 400.0f,
              &legacy_style_layout) == LIBLIUI_RESULT_OK,
          "older text-style struct_size remains accepted");

    libliui_core_text_run wrapped[] = {
        run("one two three four five six seven eight", body, 3),
    };
    libliui_core_text_layout wrapped_wide{};
    wrapped_wide.struct_size = sizeof(wrapped_wide);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, wrapped, 1, 400.0f, &wrapped_wide) ==
              LIBLIUI_RESULT_OK &&
              wrapped_wide.line_count == 1,
          "measure same run at a wider width");
    libliui_core_text_layout wrapped_layout{};
    wrapped_layout.struct_size = sizeof(wrapped_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, wrapped, 1, 60.0f, &wrapped_layout) ==
              LIBLIUI_RESULT_OK,
          "measure wrapped");
    check(wrapped_layout.line_count > 1, "long text wraps");
    check(wrapped_layout.height > layout.height, "wrapped is taller");
    LineCollector wrapped_lines;
    check(libliui_core_canvas_text_runs_lines(
              &canvas, wrapped, 1, 60.0f, collect_line, &wrapped_lines) ==
              LIBLIUI_RESULT_OK &&
              wrapped_lines.lines.size() == wrapped_layout.line_count,
          "wrapped line boxes match the measured line count");
    if (wrapped_lines.lines.size() > 1) {
        check(wrapped_lines.lines[0].begin_byte == 0 &&
                  wrapped_lines.lines[0].end_byte ==
                      wrapped_lines.lines[1].begin_byte &&
                  wrapped_lines.lines[1].rect.y >
                      wrapped_lines.lines[0].rect.y,
              "soft wrap ranges meet and line boxes stack");
    }

    std::string long_single_style;
    for (int i = 0; i < 120; ++i) {
        long_single_style += "alpha beta gamma delta ";
    }
    libliui_core_text_run long_single_run[] = {
        run(long_single_style.c_str(), body, 31),
    };
    libliui_core_text_layout long_single_layout{};
    long_single_layout.struct_size = sizeof(long_single_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, long_single_run, 1, 180.0f,
              &long_single_layout) == LIBLIUI_RESULT_OK,
          "measure long single-style paragraph");
    check(long_single_layout.line_count > 20,
          "long single-style paragraph wraps into many lines");
    check(long_single_layout.width <= 180.0f + 1e-3f,
          "long single-style lines respect width");

    std::string huge_spaced;
    while (huge_spaced.size() < 4000) {
        huge_spaced += "alpha beta gamma delta ";
    }
    libliui_core_text_run huge_spaced_run[] = {
        run(huge_spaced.c_str(), body, 34),
    };
    libliui_core_text_layout huge_spaced_layout{};
    huge_spaced_layout.struct_size = sizeof(huge_spaced_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, huge_spaced_run, 1, 180.0f,
              &huge_spaced_layout) == LIBLIUI_RESULT_OK,
          "measure spaced paragraph over 4000 bytes");
    check(huge_spaced_layout.line_count > 20,
          "spaced paragraph over 4000 bytes wraps");
    check(huge_spaced_layout.width <= 180.0f + 1e-3f,
          "spaced paragraph over 4000 bytes respects width");

    std::string huge_unbroken(4000, 'a');
    libliui_core_text_run huge_unbroken_run[] = {
        run(huge_unbroken.c_str(), body, 35),
    };
    libliui_core_text_layout huge_unbroken_layout{};
    huge_unbroken_layout.struct_size = sizeof(huge_unbroken_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, huge_unbroken_run, 1, 180.0f,
              &huge_unbroken_layout) == LIBLIUI_RESULT_OK,
          "measure unbroken paragraph over 4000 bytes");
    check(huge_unbroken_layout.line_count > 1,
          "unbroken paragraph over 4000 bytes wraps");
    check(huge_unbroken_layout.width <= 180.0f + 1e-3f,
          "unbroken paragraph over 4000 bytes respects width");

    std::string long_mixed_left;
    std::string long_mixed_right;
    for (int i = 0; i < 80; ++i) {
        long_mixed_left += "first part ";
        long_mixed_right += "second part ";
    }
    libliui_core_text_run long_mixed[] = {
        run(long_mixed_left.c_str(), body, 32),
        run(long_mixed_right.c_str(), underline, 33),
    };
    libliui_core_text_layout long_mixed_layout{};
    long_mixed_layout.struct_size = sizeof(long_mixed_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, long_mixed, 2, 200.0f,
              &long_mixed_layout) == LIBLIUI_RESULT_OK,
          "measure long mixed-style paragraph");
    check(long_mixed_layout.line_count > 20,
          "long mixed-style paragraph wraps");
    check(long_mixed_layout.width <= 200.0f + 1e-3f,
          "long mixed-style lines respect width");

    libliui_core_text_run hard_break[] = {
        run("first\nsecond", body, 4),
    };
    libliui_core_text_layout hard_layout{};
    hard_layout.struct_size = sizeof(hard_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, hard_break, 1, 400.0f, &hard_layout) ==
              LIBLIUI_RESULT_OK,
          "measure hard break");
    check(hard_layout.line_count == 2, "explicit newline creates a line");
    LineCollector hard_lines;
    check(libliui_core_canvas_text_runs_lines(
              &canvas, hard_break, 1, 400.0f, collect_line, &hard_lines) ==
              LIBLIUI_RESULT_OK &&
              hard_lines.lines.size() == 2,
          "canvas line boxes are emitted");
    if (hard_lines.lines.size() == 2) {
        const libliui_core_text_line &first = hard_lines.lines[0];
        const libliui_core_text_line &second = hard_lines.lines[1];
        check(first.struct_size == sizeof(first) &&
                  first.rect.x == 0.0f && first.rect.y == 0.0f &&
                  first.rect.width > 0.0f && first.rect.height > 0.0f &&
                  first.baseline > first.rect.y &&
                  first.baseline <= first.rect.y + first.rect.height,
              "first line box and baseline");
        check(first.begin_byte == 0 && first.end_byte == 5,
              "hard newline is excluded from the preceding line range");
        check(second.begin_byte == 6 && second.end_byte == 12 &&
                  second.rect.y > first.rect.y &&
                  second.rect.height > 0.0f,
              "second line follows the hard newline");
    }
    check(libliui_core_canvas_text_runs_lines(
              &canvas, hard_break, 1, 400.0f, nullptr, &hard_lines) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "line callback is required");

    const char *hello = "Hello";
    libliui_core_text_run regular_run[] = {
        run(hello, body, 5),
    };
    libliui_core_text_run bold_run[] = {
        run(hello, bold, 6),
    };
    libliui_core_text_layout regular_layout{};
    regular_layout.struct_size = sizeof(regular_layout);
    libliui_core_text_layout bold_layout{};
    bold_layout.struct_size = sizeof(bold_layout);
    check(libliui_core_canvas_measure_text_runs(
              &canvas, regular_run, 1, 400.0f, &regular_layout) ==
              LIBLIUI_RESULT_OK,
          "measure regular");
    check(libliui_core_canvas_measure_text_runs(
              &canvas, bold_run, 1, 400.0f, &bold_layout) ==
              LIBLIUI_RESULT_OK,
          "measure bold");
    check(bold_layout.width >= regular_layout.width,
          "bold is not narrower");

    libliui_core_text_run mixed[] = {
        run("first ", body, 7),
        run("second", underline, 8),
    };
    bool hit = false;
    std::uint32_t tag = 0;
    check(libliui_core_canvas_hit_test_text_runs(
              &canvas, mixed, 2, 400.0f, 1.0f, layout.height * 0.5f, &hit,
              &tag) == LIBLIUI_RESULT_OK,
          "hit test call");
    check(hit && tag == 7, "hit first glyph run");
    check(libliui_core_canvas_hit_test_text_runs(
              &canvas, mixed, 2, 400.0f, 1.0f, 10000.0f, &hit, &tag) ==
              LIBLIUI_RESULT_OK &&
              !hit && tag == 0,
          "miss below layout");

    libliui_text_style bad = body;
    bad.flags = 0x80u;
    libliui_core_text_run invalid_run[] = {
        run("bad", bad, 9),
    };
    check(libliui_core_canvas_measure_text_runs(
              &canvas, invalid_run, 1, 400.0f, &layout) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "unknown style flag rejected");
    check(libliui_core_canvas_measure_text_runs(
              &canvas, simple, 2, 0.0f, &layout) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "zero width rejected");
    check(libliui_core_canvas_measure_text_runs(
              nullptr, simple, 2, 400.0f, &layout) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "inactive canvas rejected");

    std::uint32_t byte_offset = 99;
    check(libliui_core_canvas_text_runs_position(
              &canvas, simple, 2, 400.0f, 0.0f, layout.height * 0.5f, &hit,
              &byte_offset) == LIBLIUI_RESULT_OK &&
              hit && byte_offset == 0,
          "position at line start");
    check(libliui_core_canvas_text_runs_position(
              &canvas, simple, 2, 400.0f, 1000.0f, layout.height * 0.5f,
              &hit, &byte_offset) == LIBLIUI_RESULT_OK &&
              hit && byte_offset == 11,
          "position at line end");
    check(libliui_core_canvas_text_runs_position(
              &canvas, simple, 2, 400.0f, 0.0f, 1000.0f, &hit,
              &byte_offset) == LIBLIUI_RESULT_OK &&
              !hit,
          "position miss below");

    RectCollector collector;
    check(libliui_core_canvas_text_runs_selection(
              &canvas, simple, 2, 400.0f, 0, 5, collect_rect,
              &collector) == LIBLIUI_RESULT_OK,
          "selection call");
    check(!collector.rects.empty(), "selection has rects");
    for (const libliui_rect &rect : collector.rects) {
        check(rect.width > 0.0f && rect.height > 0.0f,
              "selection rect positive");
    }
    collector.rects.clear();
    check(libliui_core_canvas_text_runs_selection(
              &canvas, simple, 2, 400.0f, 3, 3, collect_rect,
              &collector) == LIBLIUI_RESULT_OK &&
              collector.rects.empty(),
          "empty selection emits no rects");
    check(libliui_core_canvas_text_runs_selection(
              &canvas, simple, 2, 400.0f, 0, 99, collect_rect,
              &collector) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "selection out of range rejected");

    libliui_core_text_caret_info caret{};
    caret.struct_size = sizeof(caret);
    check(libliui_core_canvas_text_runs_caret(
              &canvas, simple, 2, 400.0f, 0,
              LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &caret) ==
              LIBLIUI_RESULT_OK,
          "caret at paragraph start");
    check(caret.line == 0 && std::fabs(caret.rect.y) < 0.001f &&
              caret.rect.height > 0.0f && caret.rect.width == 1.0f,
          "caret reports its line box");
    check(libliui_core_canvas_text_runs_caret(
              &canvas, simple, 2, 400.0f, 11,
              LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &caret) ==
              LIBLIUI_RESULT_OK &&
              caret.rect.x > 0.0f,
          "caret at paragraph end moves past glyphs");
    check(libliui_core_canvas_text_runs_caret(
              &canvas, hard_break, 1, 400.0f, 5,
              LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &caret) ==
              LIBLIUI_RESULT_OK &&
              caret.line == 0,
          "caret before hard newline stays on the preceding line");
    check(libliui_core_canvas_text_runs_caret(
              &canvas, hard_break, 1, 400.0f, 6,
              LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &caret) ==
              LIBLIUI_RESULT_OK &&
              caret.line == 1 && caret.rect.y > 0.0f,
          "caret after hard newline moves to the next line");

    const std::uint32_t wrapped_length = static_cast<std::uint32_t>(
        std::strlen("one two three four five six seven eight"));
    std::uint32_t soft_boundary = 0;
    for (std::uint32_t byte = 0; byte <= wrapped_length; ++byte) {
        if (libliui_core_canvas_text_runs_caret(
                &canvas, wrapped, 1, 60.0f, byte,
                LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &caret) ==
                LIBLIUI_RESULT_OK &&
            caret.line > 0) {
            soft_boundary = byte;
            break;
        }
    }
    libliui_core_text_caret_info soft_previous{};
    soft_previous.struct_size = sizeof(soft_previous);
    libliui_core_text_caret_info soft_next{};
    soft_next.struct_size = sizeof(soft_next);
    check(soft_boundary > 0 &&
              libliui_core_canvas_text_runs_caret(
                  &canvas, wrapped, 1, 60.0f, soft_boundary,
                  LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &soft_next) ==
                  LIBLIUI_RESULT_OK &&
              libliui_core_canvas_text_runs_caret(
                  &canvas, wrapped, 1, 60.0f, soft_boundary,
                  LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS, &soft_previous) ==
                  LIBLIUI_RESULT_OK &&
              soft_next.line == 1 && soft_previous.line == 0,
          "soft wrap affinity selects the adjacent line");

    const char *rtl_text = "\xD7\x90 123 \xD7\x91";
    libliui_core_text_run rtl[] = {
        run(rtl_text, body, 9),
    };
    libliui_core_text_caret_info rtl_next{};
    rtl_next.struct_size = sizeof(rtl_next);
    libliui_core_text_caret_info rtl_previous{};
    rtl_previous.struct_size = sizeof(rtl_previous);
    check(libliui_core_canvas_text_runs_caret(
              &canvas, rtl, 1, 400.0f, 3,
              LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &rtl_next) ==
              LIBLIUI_RESULT_OK &&
              libliui_core_canvas_text_runs_caret(
                  &canvas, rtl, 1, 400.0f, 3,
                  LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS, &rtl_previous) ==
                  LIBLIUI_RESULT_OK &&
              rtl_previous.rect.x > rtl_next.rect.x,
          "bidi affinity distinguishes visual sides in RTL text");
    check(libliui_core_canvas_text_runs_caret(
              &canvas, simple, 2, 400.0f, 0, 2, &caret) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid caret affinity rejected");
    check(libliui_core_canvas_text_runs_caret(
              &canvas, simple, 2, 400.0f, 0,
              LIBLIUI_CORE_TEXT_AFFINITY_NEXT, nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null caret output rejected");

    libliui_core_text_context *context = nullptr;
    check(libliui_core_text_context_create(&context) ==
              LIBLIUI_RESULT_OK &&
              context != nullptr,
          "create offscreen text context");
    if (context != nullptr) {
        libliui_core_text_layout context_layout{};
        context_layout.struct_size = sizeof(context_layout);
        check(libliui_core_text_context_measure(
                  context, simple, 2, 400.0f, &context_layout) ==
                  LIBLIUI_RESULT_OK,
              "context measure");
        check(context_layout.line_count == layout.line_count &&
                  context_layout.height == layout.height &&
                  context_layout.width == layout.width,
              "context measure matches canvas");
        LineCollector context_lines;
        check(libliui_core_text_context_text_runs_lines(
                  context, simple, 2, 400.0f, collect_line,
                  &context_lines) == LIBLIUI_RESULT_OK &&
                  context_lines.lines.size() == layout.line_count,
              "context line boxes match the measured line count");
        check(libliui_core_text_context_text_runs_lines(
                  context, simple, 2, 400.0f, nullptr,
                  &context_lines) == LIBLIUI_RESULT_INVALID_ARGUMENT,
              "context line callback is required");
        check(libliui_core_text_context_text_runs_lines(
                  nullptr, simple, 2, 400.0f, collect_line,
                  &context_lines) == LIBLIUI_RESULT_INVALID_ARGUMENT,
              "context line boxes reject a null context");
        check(libliui_core_text_context_hit_test(
                  context, mixed, 2, 400.0f, 1.0f, layout.height * 0.5f,
                  &hit, &tag) == LIBLIUI_RESULT_OK &&
                  hit && tag == 7,
              "context hit test");
        check(libliui_core_text_context_text_runs_position(
                  context, simple, 2, 400.0f, 1000.0f,
                  layout.height * 0.5f, &hit, &byte_offset) ==
                  LIBLIUI_RESULT_OK &&
                  hit && byte_offset == 11,
              "context position");
        collector.rects.clear();
        check(libliui_core_text_context_text_runs_selection(
                  context, simple, 2, 400.0f, 0, 5, collect_rect,
                  &collector) == LIBLIUI_RESULT_OK &&
                  !collector.rects.empty(),
              "context selection");
        libliui_core_text_caret_info context_caret{};
        context_caret.struct_size = sizeof(context_caret);
        check(libliui_core_text_context_text_runs_caret(
                  context, simple, 2, 400.0f, 5,
                  LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &context_caret) ==
                  LIBLIUI_RESULT_OK &&
                  context_caret.line == 0 &&
                  context_caret.rect.height > 0.0f,
              "context caret geometry");
        check(libliui_core_text_context_measure(
                  nullptr, simple, 2, 400.0f, &context_layout) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "context null rejected");
        libliui_core_text_context_destroy(context);
    }
    libliui_core_text_context *font_context = nullptr;
    libliui_core_font_desc font_desc{};
    font_desc.struct_size = sizeof(font_desc);
    check(libliui_core_text_context_create_with_fonts(
              &font_desc, &font_context) == LIBLIUI_RESULT_OK &&
              font_context != nullptr,
          "create context with font descriptor");
    if (font_context != nullptr) {
        libliui_core_text_layout font_layout{};
        font_layout.struct_size = sizeof(font_layout);
        check(libliui_core_text_context_measure(
                  font_context, simple, 2, 400.0f, &font_layout) ==
                  LIBLIUI_RESULT_OK &&
                  font_layout.width == layout.width &&
                  font_layout.height == layout.height,
              "font descriptor context measures like the default");
        libliui_core_text_context_destroy(font_context);
    }
    libliui_core_font_desc bad_font_desc{};
    check(libliui_core_text_context_create_with_fonts(
              &bad_font_desc, &font_context) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "font descriptor size is validated");
    libliui_core_font_desc alternate_font_desc{};
    alternate_font_desc.struct_size = sizeof(alternate_font_desc);
    const char alternate[] = "MiSans";
    alternate_font_desc.alternate = alternate;
    alternate_font_desc.alternate_length =
        static_cast<std::uint32_t>(sizeof(alternate) - 1);
    check(libliui_core_text_context_create_with_fonts(
              &alternate_font_desc, &font_context) ==
              LIBLIUI_RESULT_OK &&
              font_context != nullptr,
          "create context with an alternate family");
    if (font_context != nullptr) {
        libliui_core_text_context_destroy(font_context);
    }

    libliui_core_text *stored = nullptr;
    check(libliui_core_text_create(simple, 2, 400.0f, &stored) ==
              LIBLIUI_RESULT_OK &&
              stored != nullptr,
          "create stored text");
    if (stored != nullptr) {
        libliui_core_text_caret_info stored_caret{};
        stored_caret.struct_size = sizeof(stored_caret);
        check(libliui_core_text_caret(
                  stored, &canvas, 5,
                  LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &stored_caret) ==
                  LIBLIUI_RESULT_OK &&
                  stored_caret.line == 0 &&
                  stored_caret.rect.height > 0.0f,
              "stored text caret geometry");
        libliui_core_text_destroy(stored);
    }

    // Live font switching: same Fonts address, fresh instance id and caches.
    libliui::text::Fonts live_fonts;
    const std::uint64_t stale_instance = live_fonts.instance_id();
    libliui::text::Shaper live_shaper{live_fonts};
    const auto &before_shape = live_shaper.shape("字体切换", 0,
                                                  libliui::text::no_face);
    check(!before_shape.glyphs.empty(), "shape before live reconfigure");
    live_fonts.reconfigure(
        libliui::text::FontSpec{.latin = "Noto Sans"});
    live_shaper.clear_cache();
    const auto &after_shape = live_shaper.shape("字体切换", 0,
                                                 libliui::text::no_face);
    check(live_fonts.instance_id() != stale_instance &&
              !after_shape.glyphs.empty(),
          "live reconfigure refreshes fonts and text cache");

    auto families = libliui::core::list_system_fonts();
    check(families.has_value() && !families->empty(),
          "list_system_fonts returns families");
    bool has_cjk = false;
    bool has_path = false;
    if (families) {
        for (const libliui::core::FontFamilyInfo &family : *families) {
            has_cjk = has_cjk || family.cjk;
            has_path = has_path || !family.path.empty();
        }
    }
    check(has_cjk, "font family list marks CJK families");
    check(has_path, "font family list carries a representative path");
    check(libliui_core_list_system_fonts(nullptr, nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "font family enumeration requires a callback");

    {
        libliui_core_text_cell cell{};
        cell.struct_size = sizeof(cell);
        cell.utf8 = "A";
        cell.utf8_length = 1;
        cell.column = 1;
        cell.row = 1;
        cell.span = 1;
        cell.style = body;
        check(libliui_core_canvas_draw_text_cells(
                  nullptr, 0.0f, 0.0f, 10.0f, 10.0f, &cell, 1) ==
                  LIBLIUI_RESULT_INVALID_STATE,
              "text cells require a canvas");
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 0.0f, 10.0f, &cell, 1) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "text cells reject a zero cell width");
        cell.span = 0;
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 10.0f, 10.0f, &cell, 1) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "text cells reject a zero span");
        cell.span = 1;
        cell.struct_size = 0;
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 10.0f, 10.0f, &cell, 1) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "text cells reject an undersized cell descriptor");
        cell.struct_size = sizeof(cell);
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 10.0f, 10.0f, nullptr, 1) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "text cells reject null cells with a nonzero count");
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 10.0f, 10.0f, nullptr, 0) ==
                  LIBLIUI_RESULT_OK,
              "empty text cells are a no-op");
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 10.0f, 10.0f, &cell, 1) ==
                  LIBLIUI_RESULT_OK,
              "a fixed-grid cell shapes and draws");
        cell.utf8 = nullptr;
        cell.utf8_length = 0;
        cell.style = underline;
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 10.0f, 10.0f, &cell, 1) ==
                  LIBLIUI_RESULT_OK,
              "an underlined blank cell draws decorations");
        cell.utf8_length = 1;
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 10.0f, 10.0f, &cell, 1) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "text cells reject a null cluster with nonzero length");
    }

    {
        libliui_text_style dotted = underline;
        dotted.underline_style = LIBLIUI_TEXT_UNDERLINE_DOTTED;
        libliui_core_text_run dotted_run = run("dotted", dotted, 0);
        libliui_core_text_layout dotted_layout{};
        dotted_layout.struct_size = sizeof(dotted_layout);
        check(libliui_core_canvas_measure_text_runs(
                  &canvas, &dotted_run, 1, 400.0f, &dotted_layout) ==
                  LIBLIUI_RESULT_OK,
              "dotted underline style is accepted");
        libliui_text_style invalid_underline = dotted;
        invalid_underline.underline_style = 6;
        libliui_core_text_run invalid_run =
            run("dotted", invalid_underline, 0);
        check(libliui_core_canvas_measure_text_runs(
                  &canvas, &invalid_run, 1, 400.0f, &dotted_layout) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "unknown underline style is rejected");
        libliui_text_style legacy_underline = dotted;
        legacy_underline.struct_size =
            static_cast<std::uint32_t>(
                offsetof(libliui_text_style, underline_style));
        libliui_core_text_run legacy_run =
            run("dotted", legacy_underline, 0);
        check(libliui_core_canvas_measure_text_runs(
                  &canvas, &legacy_run, 1, 400.0f, &dotted_layout) ==
                  LIBLIUI_RESULT_OK,
              "older style descriptor without underline_style stays valid");
        libliui_core_text_cell style_cell{};
        style_cell.struct_size = sizeof(style_cell);
        style_cell.utf8 = "x";
        style_cell.utf8_length = 1;
        style_cell.span = 1;
        style_cell.style = invalid_underline;
        check(libliui_core_canvas_draw_text_cells(
                  &canvas, 0.0f, 0.0f, 10.0f, 10.0f, &style_cell, 1) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "fixed-grid cells reject an unknown underline style");
    }
    {
        libliui::text::FontSpec spec;
        spec.latin = "JetBrains Mono";
        spec.cjk = "Noto Sans Mono CJK SC";
        libliui::text::Fonts terminal_fonts{spec};
        const std::uint16_t latin_regular =
            terminal_fonts.face_for(U'A', 0);
        const std::uint16_t latin_italic =
            terminal_fonts.face_for(U'A', libliui::text::italic);
        const std::uint16_t latin_bold =
            terminal_fonts.face_for(U'A', libliui::text::semibold);
        check(latin_regular != libliui::text::no_face &&
                  latin_italic != libliui::text::no_face &&
                  latin_bold != libliui::text::no_face,
              "terminal font faces resolve");
        check(terminal_fonts.synthetic_style(
                  latin_regular, libliui::text::italic) ==
                  libliui::text::synthetic_italic,
              "a regular face overridden as italic requests synthetic slant");
        check(terminal_fonts.synthetic_style(
                  latin_italic, libliui::text::italic) ==
                  libliui::text::synthetic_none,
              "JetBrains Mono italic is a real face");
        check(terminal_fonts.synthetic_style(
                  latin_regular, libliui::text::semibold) ==
                  libliui::text::synthetic_bold,
              "a regular face under a semibold request requests synthetic bold");
        check(terminal_fonts.synthetic_style(
                  latin_bold, libliui::text::semibold) ==
                  libliui::text::synthetic_none,
              "JetBrains Mono semibold is a real face");
        const std::uint16_t cjk_regular =
            terminal_fonts.face_for(U'界', 0);
        const std::uint16_t cjk_italic =
            terminal_fonts.face_for(U'界', libliui::text::italic);
        check(cjk_regular != libliui::text::no_face &&
                  cjk_italic != libliui::text::no_face &&
                  (terminal_fonts.synthetic_style(
                       cjk_italic, libliui::text::italic) &
                   libliui::text::synthetic_italic) != 0,
              "CJK fallback without an italic face requests synthetic italic");
        const std::uint16_t cjk_bold = terminal_fonts.face_for(
            U'界', libliui::text::semibold);
        check(cjk_bold != libliui::text::no_face &&
                  (terminal_fonts.synthetic_style(
                       cjk_bold, libliui::text::semibold) &
                   libliui::text::synthetic_bold) == 0,
              "Noto CJK bold face satisfies a semibold request");
    }

    return failures;
}
