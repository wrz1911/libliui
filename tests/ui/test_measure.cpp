#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include <harfbuzz/hb-ot.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "text/fonts.hpp"
#include "text/bidi.hpp"
#include "text/grapheme.hpp"
#include "text/shaper.hpp"
#include "ui/measure.hpp"
#include "ui/text_caret.hpp"
#include "ui/ui.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool near(float a, float b, float epsilon = 0.05f) {
    return std::abs(a - b) <= epsilon;
}

std::vector<float> ligature_carets(libliui::text::Fonts &fonts,
                                   const libliui::text::Glyph &glyph,
                                   hb_direction_t direction) {
    std::vector<float> carets;
    libliui::text::Face &face = fonts.face(glyph.face);
    unsigned capacity = 0;
    const unsigned total = hb_ot_layout_get_ligature_carets(
        face.hb, direction, glyph.gid, 0, &capacity, nullptr);
    if (total == 0) {
        return carets;
    }
    std::vector<hb_position_t> raw(total);
    capacity = total;
    hb_ot_layout_get_ligature_carets(face.hb, direction, glyph.gid, 0, &capacity,
                                     raw.data());
    carets.reserve(capacity);
    for (unsigned i = 0; i < capacity; ++i) {
        carets.push_back(static_cast<float>(raw[i]) / face.upem);
    }
    return carets;
}

} // namespace

int main() {
    using namespace libliui::ui;

    libliui::text::Fonts fonts{};
    libliui::text::Shaper shaper{fonts};
    Painter painter{shaper, fonts};
    const Theme theme = Theme::light();
    const TextStyle body = theme.style(type::body, theme.text);

    const Size empty = measure::text(painter, "", body);
    check(empty.width == 0 && empty.height == 0, "empty text has zero size");
    const Size line = measure::text(painter, "Hello", body);
    check(line.width > 0 && line.width == painter.measure("Hello", body), "single line width");
    check(near(line.height, painter.ascent(body.size) + painter.descent(body.size)),
          "single line font box");

    TextStyle doubled = body;
    doubled.size = body.size * 2.0f;
    const Size large = measure::text(painter, "Hello", doubled);
    check(near(large.width, line.width * 2.0f, 0.1f), "text width scales with size");
    check(near(large.height, line.height * 2.0f, 0.1f), "text height scales with size");
    check(measure::text(painter, "天地玄黄", body).width > 0, "cjk text measurable");

    auto shaper_run_order = [&](std::string_view text) {
        const auto analyzed = libliui::text::bidi::analyze_line(text);
        std::vector<std::size_t> order;
        if (!analyzed) {
            return order;
        }
        const auto &shaped = shaper.shape(text);
        for (const auto &glyph : shaped.glyphs) {
            std::size_t run = analyzed->runs.size();
            for (std::size_t i = 0; i < analyzed->runs.size(); ++i) {
                if (glyph.cluster >= analyzed->runs[i].begin &&
                    glyph.cluster < analyzed->runs[i].end) {
                    run = i;
                    break;
                }
            }
            if (run != analyzed->runs.size() && (order.empty() || order.back() != run)) {
                order.push_back(run);
            }
        }
        return order;
    };
    const std::string bidi_mixed = "abc \xD7\x90\xD7\x91\xD7\x92 123";
    const auto bidi_mixed_order = shaper_run_order(bidi_mixed);
    const auto bidi_mixed_expected = libliui::text::bidi::analyze_line(bidi_mixed);
    check(bidi_mixed_expected && bidi_mixed_order == bidi_mixed_expected->visual_order,
          "shaper follows ltr bidi visual run order");
    const std::string bidi_rtl = "\xD7\x90 123 \xD7\x91";
    const auto bidi_rtl_order = shaper_run_order(bidi_rtl);
    const auto bidi_rtl_expected = libliui::text::bidi::analyze_line(bidi_rtl);
    check(bidi_rtl_expected && bidi_rtl_order == bidi_rtl_expected->visual_order,
          "shaper follows rtl bidi visual run order");
    auto caret_roundtrips = [&](std::string_view text) {
        const auto &shaped = shaper.shape(text);
        std::vector<std::size_t> boundaries{0};
        for (std::size_t at = 0; at < text.size();) {
            at = libliui::text::grapheme::next(text, at);
            boundaries.push_back(at);
        }
        bool okay = true;
        for (const std::size_t boundary : boundaries) {
            for (const auto affinity : {libliui::ui::CaretAffinity::next,
                                        libliui::ui::CaretAffinity::previous}) {
                if (affinity == libliui::ui::CaretAffinity::previous && boundary == 0) {
                    continue;
                }
                const float x =
                    libliui::ui::text_caret::x_at(shaped, text, boundary, affinity);
                libliui::ui::CaretAffinity hit_affinity = libliui::ui::CaretAffinity::next;
                const std::size_t hit =
                    libliui::ui::text_caret::offset_at(shaped, text, x, &hit_affinity);
                if (!near(libliui::ui::text_caret::x_at(shaped, text, hit, hit_affinity), x,
                          0.001f)) {
                    okay = false;
                }
            }
        }
        return okay;
    };
    check(caret_roundtrips("abc") && caret_roundtrips("\xD7\x90\xD7\x91\xD7\x92") &&
              caret_roundtrips(bidi_mixed) && caret_roundtrips(bidi_rtl),
          "bidi caret visual boundary roundtrip");
    const auto &bidi_rtl_shaped = shaper.shape(bidi_rtl);
    const float rtl_previous =
        libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl, 3,
                                      libliui::ui::CaretAffinity::previous);
    const float rtl_next =
        libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl, 3,
                                      libliui::ui::CaretAffinity::next);
    const float rtl_previous_end =
        libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl, 6,
                                      libliui::ui::CaretAffinity::previous);
    const float rtl_next_end =
        libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl, 6,
                                      libliui::ui::CaretAffinity::next);
    check(rtl_previous > rtl_next && near(rtl_previous, rtl_previous_end, 0.001f) &&
              near(rtl_next, rtl_next_end, 0.001f),
          "bidi caret affinity selects previous or next visual run");
    check(near(libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl, 3,
                                             libliui::ui::CaretAffinity::previous,
                                             &fonts),
               rtl_previous, 0.001f),
          "font-aware caret path leaves non-ligature text unchanged");
    libliui::ui::CaretAffinity rtl_hit_affinity = libliui::ui::CaretAffinity::next;
    const std::size_t rtl_hit_previous =
        libliui::ui::text_caret::offset_at(bidi_rtl_shaped, bidi_rtl, rtl_previous,
                                           &rtl_hit_affinity);
    check(rtl_hit_previous == 3 &&
              rtl_hit_affinity == libliui::ui::CaretAffinity::previous,
          "bidi caret hit reports previous-run affinity");
    rtl_hit_affinity = libliui::ui::CaretAffinity::previous;
    const std::size_t rtl_hit_next =
        libliui::ui::text_caret::offset_at(bidi_rtl_shaped, bidi_rtl, rtl_next,
                                           &rtl_hit_affinity);
    check(rtl_hit_next == 3 && rtl_hit_affinity == libliui::ui::CaretAffinity::next,
          "bidi caret hit reports next-run affinity");
    check(near(libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl, 0,
                                             libliui::ui::CaretAffinity::previous),
               libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl, 0,
                                             libliui::ui::CaretAffinity::next),
               0.001f) &&
              near(libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl,
                                                 bidi_rtl.size(),
                                                 libliui::ui::CaretAffinity::previous),
                   libliui::ui::text_caret::x_at(bidi_rtl_shaped, bidi_rtl,
                                                 bidi_rtl.size(),
                                                 libliui::ui::CaretAffinity::next),
                   0.001f),
          "bidi caret affinity falls back at text edges");
    const auto ltr_right =
        libliui::ui::text_caret::step_visual("abc", 0, libliui::ui::CaretAffinity::next,
                                             libliui::ui::CaretMove::right);
    check(ltr_right && ltr_right->byte == 1 &&
              ltr_right->affinity == libliui::ui::CaretAffinity::previous,
          "visual right movement crosses ltr grapheme");
    const auto ltr_left =
        libliui::ui::text_caret::step_visual("abc", 1, libliui::ui::CaretAffinity::previous,
                                             libliui::ui::CaretMove::left);
    check(ltr_left && ltr_left->byte == 0 &&
              ltr_left->affinity == libliui::ui::CaretAffinity::next,
          "visual left movement crosses ltr grapheme");
    check(!libliui::ui::text_caret::step_visual("abc", 0, libliui::ui::CaretAffinity::next,
                                                libliui::ui::CaretMove::left) &&
              !libliui::ui::text_caret::step_visual("abc", 3,
                                                   libliui::ui::CaretAffinity::previous,
                                                   libliui::ui::CaretMove::right),
          "visual movement stops at ltr text edges");
    const std::string rtl_three_letters = "\xD7\x90\xD7\x91\xD7\x92";
    const auto rtl_left =
        libliui::ui::text_caret::step_visual(rtl_three_letters, 0,
                                             libliui::ui::CaretAffinity::next,
                                             libliui::ui::CaretMove::left);
    check(rtl_left && rtl_left->byte == 2 &&
              rtl_left->affinity == libliui::ui::CaretAffinity::previous,
          "visual left movement crosses rtl grapheme");
    const auto rtl_right =
        libliui::ui::text_caret::step_visual(rtl_three_letters, rtl_three_letters.size(),
                                             libliui::ui::CaretAffinity::previous,
                                             libliui::ui::CaretMove::right);
    check(rtl_right && rtl_right->byte == 4 &&
              rtl_right->affinity == libliui::ui::CaretAffinity::next,
          "visual right movement crosses rtl grapheme");
    std::optional<libliui::ui::text_caret::VisualStep> visual_step =
        libliui::ui::text_caret::step_visual(bidi_rtl, 0, libliui::ui::CaretAffinity::next,
                                             libliui::ui::CaretMove::left);
    check(visual_step && visual_step->byte == 2 &&
              visual_step->affinity == libliui::ui::CaretAffinity::previous,
          "mixed bidi visual left enters rtl run");
    visual_step = libliui::ui::text_caret::step_visual(
        bidi_rtl, visual_step->byte, visual_step->affinity, libliui::ui::CaretMove::left);
    check(visual_step && visual_step->byte == 3 &&
              visual_step->affinity == libliui::ui::CaretAffinity::previous,
          "mixed bidi visual left crosses rtl space");
    visual_step = libliui::ui::text_caret::step_visual(
        bidi_rtl, visual_step->byte, visual_step->affinity, libliui::ui::CaretMove::left);
    check(visual_step && visual_step->byte == 5 &&
              visual_step->affinity == libliui::ui::CaretAffinity::next,
          "mixed bidi visual left enters ltr digits");
    for (const std::size_t expected : {std::size_t{4}, std::size_t{3}}) {
        visual_step = libliui::ui::text_caret::step_visual(
            bidi_rtl, visual_step->byte, visual_step->affinity,
            libliui::ui::CaretMove::left);
        check(visual_step && visual_step->byte == expected,
              "mixed bidi visual left crosses ltr digit run");
    }
    visual_step = libliui::ui::text_caret::step_visual(
        bidi_rtl, visual_step->byte, visual_step->affinity, libliui::ui::CaretMove::left);
    check(visual_step && visual_step->byte == 7 &&
              visual_step->affinity == libliui::ui::CaretAffinity::previous,
          "mixed bidi visual left returns to trailing rtl run");
    visual_step = libliui::ui::text_caret::step_visual(
        bidi_rtl, visual_step->byte, visual_step->affinity, libliui::ui::CaretMove::left);
    check(visual_step && visual_step->byte == 9 &&
              visual_step->affinity == libliui::ui::CaretAffinity::previous,
          "mixed bidi visual left crosses trailing rtl grapheme");
    check(!libliui::ui::text_caret::step_visual(bidi_rtl, 9,
                                                libliui::ui::CaretAffinity::previous,
                                                libliui::ui::CaretMove::left),
          "mixed bidi visual movement stops at rtl edge");
    const auto mixed_right =
        libliui::ui::text_caret::step_visual(rtl_three_letters, 2,
                                             libliui::ui::CaretAffinity::previous,
                                             libliui::ui::CaretMove::right);
    check(mixed_right && mixed_right->byte == 0 &&
              mixed_right->affinity == libliui::ui::CaretAffinity::next,
          "visual right movement across rtl returns to logical start");
    const auto ltr_left_edge =
        libliui::ui::text_caret::visual_edge("abc", libliui::ui::CaretMove::left);
    const auto ltr_right_edge =
        libliui::ui::text_caret::visual_edge("abc", libliui::ui::CaretMove::right);
    check(ltr_left_edge.byte == 0 &&
              ltr_left_edge.affinity == libliui::ui::CaretAffinity::next &&
              ltr_right_edge.byte == 3 &&
              ltr_right_edge.affinity == libliui::ui::CaretAffinity::previous,
          "visual edges of ltr text");
    const auto rtl_left_edge = libliui::ui::text_caret::visual_edge(
        rtl_three_letters, libliui::ui::CaretMove::left);
    const auto rtl_right_edge = libliui::ui::text_caret::visual_edge(
        rtl_three_letters, libliui::ui::CaretMove::right);
    check(rtl_left_edge.byte == 6 &&
              rtl_left_edge.affinity == libliui::ui::CaretAffinity::previous &&
              rtl_right_edge.byte == 0 &&
              rtl_right_edge.affinity == libliui::ui::CaretAffinity::next,
          "visual edges of rtl text");
    const auto mixed_left_edge = libliui::ui::text_caret::visual_edge(
        bidi_rtl, libliui::ui::CaretMove::left);
    const auto mixed_right_edge = libliui::ui::text_caret::visual_edge(
        bidi_rtl, libliui::ui::CaretMove::right);
    check(mixed_left_edge.byte == 9 &&
              mixed_left_edge.affinity == libliui::ui::CaretAffinity::previous &&
              mixed_right_edge.byte == 0 &&
              mixed_right_edge.affinity == libliui::ui::CaretAffinity::next,
          "visual edges of mixed bidi text");
    const auto empty_edge =
        libliui::ui::text_caret::visual_edge("", libliui::ui::CaretMove::left);
    check(empty_edge.byte == 0 &&
              empty_edge.affinity == libliui::ui::CaretAffinity::next,
          "visual edge of empty text");
    check(caret_roundtrips("a\xCC\x81") &&
              caret_roundtrips(
                  "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D"
                  "\xF0\x9F\x91\xA7"),
          "complex grapheme caret boundary roundtrip");
    const auto &bidi_mixed_shaped = shaper.shape(bidi_mixed);
    const float caret_start =
        libliui::ui::text_caret::x_at(bidi_mixed_shaped, bidi_mixed, 0);
    const float caret_digits =
        libliui::ui::text_caret::x_at(bidi_mixed_shaped, bidi_mixed, 11);
    const float caret_hebrew =
        libliui::ui::text_caret::x_at(bidi_mixed_shaped, bidi_mixed, 4);
    check(caret_start < caret_digits && caret_digits < caret_hebrew,
          "bidi caret follows visual run order");
    const auto full_selection =
        libliui::ui::text_caret::selection_ranges(bidi_mixed_shaped, bidi_mixed, 0,
                                                  bidi_mixed.size());
    check(full_selection.size() == 1 && near(full_selection.front().first, 0.0f, 0.01f) &&
              near(full_selection.front().second, bidi_mixed_shaped.width, 0.01f),
          "bidi full selection covers the line");
    const auto split_selection =
        libliui::ui::text_caret::selection_ranges(bidi_mixed_shaped, bidi_mixed, 0, 5);
    check(split_selection.size() == 2, "bidi selection splits across visual runs");
    libliui::text::Shaped ltr_ligature;
    ltr_ligature.width = 1.0f;
    ltr_ligature.glyphs.push_back({0.0f, 0.0f, 0, 0, 0});
    check(near(libliui::ui::text_caret::x_at(ltr_ligature, "fi", 1), 0.5f, 0.001f) &&
              libliui::ui::text_caret::offset_at(ltr_ligature, "fi", 0.5f) == 1,
          "ltr shaping cluster caret interpolates grapheme boundary");
    libliui::text::Shaped rtl_ligature;
    rtl_ligature.width = 2.0f;
    rtl_ligature.glyphs.push_back({0.0f, 0.0f, 0, 0, 0});
    const std::string rtl_letters = "\xD7\x90\xD7\x91";
    check(near(libliui::ui::text_caret::x_at(rtl_ligature, rtl_letters, 2), 1.0f,
               0.001f) &&
              near(libliui::ui::text_caret::x_at(rtl_ligature, rtl_letters, 0), 2.0f,
                   0.001f) &&
              libliui::ui::text_caret::offset_at(rtl_ligature, rtl_letters, 1.0f) == 2,
          "rtl shaping cluster caret interpolates grapheme boundary");

    libliui::text::Fonts latin_fonts{libliui::text::FontSpec{.latin = "Noto Sans"}};
    libliui::text::Shaper latin_shaper{latin_fonts};
    const std::string ffi = "ffi";
    const auto &ffi_shaped = latin_shaper.shape(ffi);
    check(ffi_shaped.glyphs.size() == 1, "Noto Sans shapes ffi as one ligature glyph");
    if (ffi_shaped.glyphs.size() == 1) {
        const std::vector<float> carets =
            ligature_carets(latin_fonts, ffi_shaped.glyphs[0], HB_DIRECTION_LTR);
        check(carets.size() == 2, "Noto Sans ffi exposes two ligature carets");
        if (carets.size() == 2) {
            const float x = ffi_shaped.glyphs[0].x;
            check(near(libliui::ui::text_caret::x_at(ffi_shaped, ffi, 1,
                                                     libliui::ui::CaretAffinity::next,
                                                     &latin_fonts),
                       x + carets[0], 0.0001f) &&
                      near(libliui::ui::text_caret::x_at(ffi_shaped, ffi, 2,
                                                         libliui::ui::CaretAffinity::next,
                                                         &latin_fonts),
                           x + carets[1], 0.0001f),
                  "ltr ligature carets use font GDEF positions");
            check(libliui::ui::text_caret::offset_at(
                      ffi_shaped, ffi, x + carets[0], nullptr, &latin_fonts) == 1,
                  "ltr ligature hit testing uses font carets");
        }
    }

    libliui::text::Fonts arabic_fonts{
        libliui::text::FontSpec{.latin = "Noto Sans Arabic UI"}};
    libliui::text::Shaper arabic_shaper{arabic_fonts};
    const std::string arabic = "\xD8\xA8\xD9\x84\xD8\xAD\xD9\x89";
    const auto &arabic_shaped = arabic_shaper.shape(arabic);
    check(arabic_shaped.glyphs.size() == 2 && arabic_shaped.glyphs[0].cluster == 2,
          "Noto Sans Arabic UI shapes the test word as a ligature plus one glyph");
    if (arabic_shaped.glyphs.size() == 2 && arabic_shaped.glyphs[0].cluster == 2) {
        const std::vector<float> carets =
            ligature_carets(arabic_fonts, arabic_shaped.glyphs[0],
                            HB_DIRECTION_RTL);
        check(carets.size() == 2, "Arabic ligature exposes two font carets");
        if (carets.size() == 2) {
            const float x = arabic_shaped.glyphs[0].x;
            const float right_caret = x + carets[1];
            const float left_caret = x + carets[0];
            check(near(libliui::ui::text_caret::x_at(
                           arabic_shaped, arabic, 4,
                           libliui::ui::CaretAffinity::next, &arabic_fonts),
                       right_caret, 0.0001f) &&
                      near(libliui::ui::text_caret::x_at(
                               arabic_shaped, arabic, 6,
                               libliui::ui::CaretAffinity::next, &arabic_fonts),
                           left_caret, 0.0001f),
                  "rtl ligature carets follow the font's visual list order");
            check(libliui::ui::text_caret::offset_at(
                      arabic_shaped, arabic, right_caret, nullptr, &arabic_fonts) == 4,
                  "rtl ligature hit testing uses font carets");
            check(std::abs(libliui::ui::text_caret::x_at(
                               arabic_shaped, arabic, 4,
                               libliui::ui::CaretAffinity::next) -
                           right_caret) > 0.1f,
                  "rtl font carets differ from proportional interpolation");
        }
    }

    const Size button = measure::button(painter, theme, "保存", false, 40.0f);
    const TextStyle label = theme.style(type::label, theme.text, libliui::text::medium);
    check(button.height == 40.0f, "button keeps requested height");
    check(near(button.width, std::round(painter.measure("保存", label) + 36.0f)), "button label width");
    const Size button_icon = measure::button(painter, theme, "保存", true, 40.0f);
    check(button_icon.width > button.width, "button icon adds allowance");
    check(measure::button(painter, theme, "", true).width == 40.0f, "icon-only button width");
    check(measure::button(painter, theme, "保存").height == control::large, "button default height");

    const std::string_view words = "alpha beta gamma delta epsilon zeta eta theta";
    std::vector<std::string_view> word_lines = painter.wrap_lines(words, body, 80.0f);
    const Size wrapped = measure::wrapped_text(painter, words, body, 80.0f, 20.0f);
    check(word_lines.size() > 1, "wrapped test text has multiple lines");
    check(near(wrapped.height, static_cast<float>(word_lines.size()) * 20.0f), "wrapped height");
    check(wrapped.width > 0 && wrapped.width <= 80.0f, "wrapped width fits");

    const std::string_view cjk = "天地玄黄，宇宙洪荒。日月盈昃，辰宿列张。";
    std::vector<std::string_view> cjk_lines = painter.wrap_lines(cjk, body, 70.0f);
    const Size wrapped_cjk = measure::wrapped_text(painter, cjk, body, 70.0f);
    check(cjk_lines.size() > 1, "cjk wrapped text has multiple lines");
    check(near(wrapped_cjk.height,
               static_cast<float>(cjk_lines.size()) * (painter.ascent(body.size) + painter.descent(body.size))),
          "cjk wrapped height uses line box");

    const Size lines3 = measure::wrapped_text(painter, "a\nb\nc", body, 0.0f, 18.0f);
    check(near(lines3.height, 54.0f), "explicit newlines");
    check(measure::wrapped_text(painter, "", body, 80.0f).height == 0, "empty wrapped text");

    const std::string_view hyphenated = "alpha-beta";
    const float hyphen_width = painter.measure("alpha-", body) + 0.5f;
    const std::vector<std::string_view> hyphen_lines = painter.wrap_lines(hyphenated, body, hyphen_width);
    check(hyphen_lines.size() == 2 && hyphen_lines[0] == "alpha-" && hyphen_lines[1] == "beta",
          "UAX #14 breaks after a hyphen");

    const Size chip = measure::chip(painter, theme, "已选中", true, false, 34.0f);
    const float chip_label = std::ceil(painter.measure("已选中", theme.style(type::label, theme.text)));
    check(near(chip.width, chip_label + 28.0f + 18.0f), "chip width");
    check(chip.height == 34.0f, "chip height");
    check(measure::icon_button(18.0f, 40.0f).width == 40.0f &&
              measure::icon_button(18.0f, 40.0f).height == 40.0f,
          "icon button default square");
    check(measure::icon_button(48.0f, 40.0f).width == 48.0f, "icon button fits icon");
    check(theme.area_line_ratio == 1.55f && theme.area_pad == 10.0f, "theme text metrics");

    const Size toggle_default = measure::toggle();
    check(toggle_default.height == control::small &&
              near(toggle_default.width, std::round(control::small * 1.75f)),
          "toggle default size");
    check(near(measure::toggle(40.0f).width, 70.0f), "toggle width follows height");
    const Size slider_default = measure::slider();
    check(slider_default.width == control::large * 4.0f && slider_default.height == control::small,
          "slider default size");

    constexpr std::array<std::string_view, 3> tab_labels{"概览", "动画", "输入"};
    const TextStyle tab_style = theme.style(type::lead, theme.text, libliui::text::medium);
    float tab_width = 28.0f * 2.0f;
    for (std::string_view label : tab_labels) {
        tab_width += painter.measure(label, tab_style);
    }
    const Size tabs_size = measure::tabs(painter, theme, tab_labels, 38.0f);
    check(near(tabs_size.width, tab_width) && tabs_size.height == 38.0f, "tabs preferred size");

    const TextStyle segment_style = theme.style(type::label, theme.text, libliui::text::medium);
    float widest_segment = 0.0f;
    float proportional_segments = 0.0f;
    for (std::string_view label : tab_labels) {
        const float width = painter.measure(label, segment_style);
        widest_segment = std::max(widest_segment, width);
        proportional_segments += std::ceil(width) + 24.0f;
    }
    const Size equal_segments = measure::segmented(painter, theme, tab_labels, 34.0f, false);
    const Size proportional = measure::segmented(painter, theme, tab_labels, 34.0f, true);
    check(near(equal_segments.width, (std::ceil(widest_segment) + 24.0f) * 3.0f) &&
              equal_segments.height == 34.0f,
          "equal segmented preferred size");
    check(near(proportional.width, proportional_segments) && proportional.height == 34.0f,
          "proportional segmented preferred size");

    const Size empty_field = measure::text_box(painter, theme, "", "", "", "", false, 40.0f);
    check(near(empty_field.width, theme.field_pad_x * 2.0f) && empty_field.height == 40.0f,
          "empty text box preferred size");
    const Size text_field = measure::text_box(painter, theme, "Hello", "", "", "", false, 40.0f);
    const float field_style = painter.measure("Hello", theme.style(type::label, theme.text));
    check(near(text_field.width, theme.field_pad_x + field_style + 40.0f),
          "text box content and clear allowance");
    const Size icon_field =
        measure::text_box(painter, theme, "Hello", "", "search", "", false, 40.0f);
    check(near(icon_field.width, text_field.width + 24.0f), "text box icon allowance");
    const Size secret_field =
        measure::text_box(painter, theme, "Hello", "", "", "", true, 40.0f);
    const float masked_width = painter.measure("•••••", theme.style(type::label, theme.text));
    check(near(secret_field.width, theme.field_pad_x + masked_width + 40.0f),
          "secret text box measured as bullets");
    const TextStyle key_style = theme.style(type::micro, theme.faint(), libliui::text::medium);
    const float key_width = std::max(18.0f, std::ceil(painter.measure("Ctrl K", key_style)) + 10.0f);
    const Size shortcut_field =
        measure::text_box(painter, theme, "", "", "", "Ctrl K", false, 40.0f);
    check(near(shortcut_field.width, theme.field_pad_x * 2.0f + key_width),
          "empty text box includes shortcut allowance");

    Ui ui;
    FrameInput input;
    ui.begin(painter, theme, 400.0f, 300.0f, 0.0, input);
    const float area_line = std::round(body.size * theme.area_line_ratio);
    const float area_pad = theme.area_pad;
    const Size area_lines = ui.measure_text_area("a\nb\nc", 200.0f, true);
    check(near(area_lines.height, 3.0f * area_line + 2.0f * area_pad), "text area explicit lines");
    check(near(area_lines.width, 200.0f), "text area measured width");
    const Size area_unframed = ui.measure_text_area("a\nb", 200.0f, false);
    check(near(area_unframed.height, 2.0f * area_line), "unframed text area height");
    const Size area_cjk = ui.measure_text_area("天地玄黄，宇宙洪荒。日月盈昃，辰宿列张。", 90.0f, true);
    check(area_cjk.height > 1.0f * area_line + 2.0f * area_pad, "wrapped text area height");
    check(near(ui.measure_chip("已选中", true, false, 34.0f).width, chip.width), "ui chip measurement");
    check(near(ui.measure_toggle().height, toggle_default.height) &&
              near(ui.measure_slider().width, slider_default.width) &&
              near(ui.measure_tabs(tab_labels, 38.0f).width, tabs_size.width) &&
              near(ui.measure_segmented(tab_labels, 34.0f, true).width, proportional.width) &&
              near(ui.measure_text_box("Hello", "", "", "", false, 40.0f).width, text_field.width),
          "ui control measurement wrappers");

    painter.begin(1.0f, 0.0f, 0.0f);
    painter.record(true);
    Ui text_block_ui;
    FrameInput text_block_input;
    text_block_ui.begin(painter, theme, 400.0f, 300.0f, 0.2, text_block_input);
    const std::string long_text =
        "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu";
    const TextBlockResult block =
        text_block_ui.label_block(Rect{0, 0, 120, 60}, long_text, body,
                                  {.max_lines = 2, .line_height = 20.0f});
    check(block.lines == 2 && block.truncated, "label block reports truncation");
    check(painter.runs().size() == 2, "label block draws only visible lines");
    check(painter.runs().back().text.ends_with("…"), "label block ellipsizes last line");
    const TextBlockResult height_block =
        text_block_ui.label_block(Rect{0, 0, 120, 41}, long_text, body, {.line_height = 20.0f});
    check(height_block.lines == 2 && height_block.truncated, "label block clamps to height");

    for (float scale : {1.0f, 1.25f, 1.5f, 2.0f}) {
        painter.begin(scale, 0.0f, 0.0f);
        painter.hairline(Rect{0.0f, 0.0f, 100.0f, 4.0f}, theme.text);
        check(painter.prims().size() == 1 &&
                  near(painter.prims()[0].rect[3], 1.0f),
              "horizontal hairline is one physical pixel");
        painter.begin(scale, 0.0f, 0.0f);
        painter.hairline(Rect{0.0f, 0.0f, 4.0f, 100.0f}, theme.text);
        check(painter.prims().size() == 1 &&
                  near(painter.prims()[0].rect[2], 1.0f),
              "vertical hairline is one physical pixel");
    }

    Ui visual_text_ui;
    FrameInput visual_text_input;
    std::string visual_text = bidi_rtl;
    const Id visual_text_id = visual_text_ui.id("bidi-visual-textbox");
    visual_text_ui.focus = visual_text_id;
    auto visual_text_frame = [&] {
        painter.begin(1.0f, 0.0f, 0.0f);
        visual_text_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, visual_text_input);
        (void)visual_text_ui.text_box(visual_text_id, Rect{0, 0, 400, 40}, visual_text,
                                      "", "", "", false);
        visual_text_ui.end();
        visual_text_input.keys.clear();
    };
    visual_text_frame();
    check(visual_text_ui.text_input.cursor == 0,
          "focused bidi text box starts at logical start");
    auto visual_left = [&] {
        visual_text_input.keys.push_back(libliui::wl::KeyEvent{
            .keysym = XKB_KEY_Left, .mods = 0, .pressed = true});
        visual_text_frame();
    };
    for (const std::size_t expected : {std::size_t{2}, std::size_t{3}, std::size_t{5},
                                       std::size_t{4}, std::size_t{3}, std::size_t{7},
                                       std::size_t{9}, std::size_t{9}}) {
        visual_left();
        check(static_cast<std::size_t>(visual_text_ui.text_input.cursor) == expected,
              "text box visual left key follows bidi visual order");
    }
    visual_text_input.keys.push_back(libliui::wl::KeyEvent{
        .keysym = XKB_KEY_Home, .mods = 0, .pressed = true});
    visual_text_frame();
    check(visual_text_ui.text_input.cursor == 0,
          "home returns bidi text box to logical start");
    visual_text_input.keys.push_back(libliui::wl::KeyEvent{
        .keysym = XKB_KEY_Left, .mods = libliui::wl::mod_shift, .pressed = true});
    visual_text_frame();
    check(visual_text_ui.text_input.cursor == 2 &&
              visual_text_ui.text_input.anchor == 0,
          "shift-visual left extends selection without moving the anchor");

    Ui area_ui;
    FrameInput area_input;
    std::string area_text = "ab\ncd";
    const Id area_id = area_ui.id("ltr-lines-area");
    area_ui.focus = area_id;
    auto area_frame = [&] {
        painter.begin(1.0f, 0.0f, 0.0f);
        area_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, area_input);
        (void)area_ui.text_area(area_id, Rect{0, 0, 400, 100}, area_text, "", false);
        area_ui.end();
        area_input.keys.clear();
    };
    auto area_key = [&](std::uint32_t keysym, std::uint32_t mods = 0) {
        area_input.keys.push_back(libliui::wl::KeyEvent{
            .keysym = keysym, .mods = mods, .pressed = true});
        area_frame();
    };
    area_frame();
    area_key(XKB_KEY_End);
    check(area_ui.text_input.cursor == 2, "end reaches ltr line end");
    area_key(XKB_KEY_Right);
    check(area_ui.text_input.cursor == 3,
          "ltr multiline visual right falls back to next line");
    area_key(XKB_KEY_Left);
    check(area_ui.text_input.cursor == 2,
          "ltr multiline visual left falls back to previous line end");

    Ui bidi_area_ui;
    FrameInput bidi_area_input;
    std::string bidi_area_text = bidi_rtl + "\n" + rtl_three_letters;
    const Id bidi_area_id = bidi_area_ui.id("bidi-lines-area");
    bidi_area_ui.focus = bidi_area_id;
    auto bidi_area_frame = [&] {
        painter.begin(1.0f, 0.0f, 0.0f);
        bidi_area_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, bidi_area_input);
        (void)bidi_area_ui.text_area(bidi_area_id, Rect{0, 0, 400, 100}, bidi_area_text,
                                     "", false);
        bidi_area_ui.end();
        bidi_area_input.keys.clear();
    };
    auto bidi_area_key = [&](std::uint32_t keysym) {
        bidi_area_input.keys.push_back(libliui::wl::KeyEvent{
            .keysym = keysym, .mods = 0, .pressed = true});
        bidi_area_frame();
    };
    bidi_area_frame();
    bidi_area_key(XKB_KEY_Right);
    check(bidi_area_ui.text_input.cursor == 16,
          "bidi multiline visual right crosses to next line visual left edge");
    bidi_area_key(XKB_KEY_Left);
    check(bidi_area_ui.text_input.cursor == 0,
          "bidi multiline visual left crosses to previous line visual right edge");

    if (failures != 0) {
        return 1;
    }
    std::printf("UI measure test passed\n");
    return 0;
}
