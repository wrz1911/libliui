#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/ui/motion.hpp"
#include "ui/shortcuts.hpp"
#include "ui/text_edit.hpp"
#include "ui/theme.hpp"
#include "text/bidi.hpp"
#include "text/icons.hpp"
#include "text/grapheme.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool near(float a, float b, float epsilon = 0.001f) {
    return std::abs(a - b) <= epsilon;
}

} // namespace

int main() {
    using namespace libliui::ui;

    check(ease::linear(0.25f) > 0.24f && ease::linear(0.25f) < 0.26f, "linear easing");
    check(ease::standard(0.0f) == 0.0f && ease::standard(1.0f) == 1.0f, "easing endpoints");

    Spring spring;
    for (int i = 0; i < 1000; ++i) {
        spring.advance(1.0, 0.01, 0.28, 0.0);
    }
    check(spring.value > 0.99 && spring.value <= 1.0, "spring settles at target");
    check(spring.settled(1.0), "public spring exposes settled query");
    AnimatedValue animated;
    animated.snap(0.0);
    animated.set_target(1.0);
    for (int i = 0; i < 1000; ++i) {
        animated.advance(0.01, 0.28, 0.0);
    }
    check(animated.value() > 0.99 && animated.settled(),
          "animated value channel tracks target");

    const Theme light = Theme::light();
    const Theme dark = Theme::dark_theme();
    check(!light.dark && dark.dark, "theme modes");
    check(light.accent.r > light.accent.b, "Paper accent colour");
    check(dark.accent.luminance() > 0.5f, "Obsidian accent colour");
    check(light.radius_s() < light.radius && light.radius_l() > light.radius, "theme radius hierarchy");
    check(light.style(type::body, light.text).size == light.fs(type::body), "theme text scale");
    check(near(light.mix(dark, 0.0f).bg.r, light.bg.r), "theme mix at start");
    check(light.focus_ring.a > 0.0f && light.focus_ring_width > 0.0f && light.focus_ring_offset >= 0.0f,
          "theme focus ring tokens");
    const Theme high_contrast = high_contrast_theme(dark);
    check(high_contrast.high_contrast && high_contrast.contrast_boost > dark.contrast_boost,
          "high contrast theme flag");
    check(high_contrast.faint().a > dark.faint().a &&
              high_contrast.line(1.0f).a > dark.line(1.0f).a &&
              high_contrast.surface_edge(1.0f).a > dark.surface_edge(1.0f).a,
          "high contrast strengthens quiet structure");
    check(high_contrast.focus_ring.a > dark.focus_ring.a &&
              high_contrast.focus_ring_width > dark.focus_ring_width,
          "high contrast strengthens focus ring");
    check(high_contrast.text_dim.luminance() > dark.text_dim.luminance(),
          "high contrast strengthens secondary text");
    const Theme high_contrast_again = high_contrast_theme(high_contrast);
    check(high_contrast_again.high_contrast &&
              near(high_contrast_again.contrast_boost, high_contrast.contrast_boost) &&
              near(high_contrast_again.faint().a, high_contrast.faint().a),
          "high contrast theme is idempotent");

    std::string text = "abc def";
    TextEdit edit;
    edit.cursor = 3;
    edit.anchor = 3;
    edit.insert(text, ",");
    check(text == "abc, def", "text edit insert");
    edit.anchor = 0;
    edit.cursor = 4;
    check(edit.selection(text) == "abc,", "text edit selection");
    edit.erase(text, edit.lo(), edit.hi());
    check(text == " def", "text edit erase");
    TextEdit affinity_edit;
    affinity_edit.move(3, false, CaretAffinity::previous);
    check(affinity_edit.cursor == 3 &&
              affinity_edit.cursor_affinity == CaretAffinity::previous &&
              affinity_edit.anchor_affinity == CaretAffinity::previous,
          "text edit move stores caret affinity");
    affinity_edit.move(4, true, CaretAffinity::next);
    check(affinity_edit.anchor == 3 && affinity_edit.anchor_affinity == CaretAffinity::previous &&
              affinity_edit.cursor == 4 && affinity_edit.cursor_affinity == CaretAffinity::next,
          "text edit extend keeps anchor affinity");
    std::string affinity_text = "abc";
    affinity_edit.move(1, false, CaretAffinity::next);
    affinity_edit.insert(affinity_text, "X");
    check(affinity_text == "aXbc" && affinity_edit.cursor == 2 &&
              affinity_edit.cursor_affinity == CaretAffinity::previous &&
              affinity_edit.anchor_affinity == CaretAffinity::previous,
          "insert anchors caret to previous text");
    affinity_edit.select_all(affinity_text);
    check(affinity_edit.anchor == 0 && affinity_edit.cursor == affinity_text.size() &&
              affinity_edit.anchor_affinity == CaretAffinity::next &&
              affinity_edit.cursor_affinity == CaretAffinity::previous,
          "select all uses edge affinities");
    check(word_left("abc def", 4) == 0, "word boundary left");
    check(word_right("abc def", 1) == 4, "word boundary right");
    check(char_boundary("a\xE4\xB8\xAD", 2) == 1, "utf8 char boundary");

    std::string cjk = "天地玄黄";
    TextEdit cjk_edit;
    cjk_edit.cursor = cjk_edit.anchor = 3;
    cjk_edit.insert(cjk, "测");
    check(cjk == "天测地玄黄", "cjk text insert");
    check(cjk_edit.cursor == 6 && cjk_edit.anchor == 6, "cjk cursor after insert");
    cjk_edit.anchor = 3;
    cjk_edit.cursor = 6;
    check(cjk_edit.selection(cjk) == "测", "cjk selection by code point");
    cjk_edit.erase(cjk, cjk_edit.lo(), cjk_edit.hi());
    check(cjk == "天地玄黄", "cjk text erase");
    check(char_boundary("天地", 1) == 0, "cjk continuation byte boundary");
    check(word_right("天地玄黄", 0) == 12, "cjk word right");
    check(word_left("天地玄黄", 12) == 0, "cjk word left");

    const std::string_view combining = "a\xCC\x81" "b";
    check(libliui::text::grapheme::next(combining, 0) == 3, "grapheme next combining");
    check(libliui::text::grapheme::next(combining, 3) == 4, "grapheme next after combining");
    check(libliui::text::grapheme::prev(combining, 4) == 3, "grapheme prev");
    check(libliui::text::grapheme::prev(combining, 3) == 0, "grapheme prev combining");
    const std::string_view family =
        "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
    check(libliui::text::grapheme::next(family, 0) == family.size(), "grapheme zwj family");
    check(libliui::text::grapheme::prev(family, family.size()) == 0, "grapheme zwj prev");
    const std::string_view flag = "\xF0\x9F\x87\xA8\xF0\x9F\x87\xB3";
    check(libliui::text::grapheme::next(flag, 0) == flag.size(), "grapheme regional indicator");
    const std::string_view crlf = "\r\nx";
    check(libliui::text::grapheme::next(crlf, 0) == 2, "grapheme crlf");
    check(libliui::text::grapheme::prev(crlf, 3) == 2, "grapheme crlf prev");
    check(libliui::text::grapheme::floor(combining, 1) == 0 &&
              libliui::text::grapheme::ceil(combining, 1) == 3,
          "grapheme floor/ceil combining");
    check(libliui::text::grapheme::floor(family, 7) == 0 &&
              libliui::text::grapheme::ceil(family, 7) == family.size(),
          "grapheme floor/ceil zwj");
    const std::string cache_combining = "a\xCC\x81";
    const std::string cache_plain = "abc";
    check(libliui::text::grapheme::next(cache_combining, 0) == cache_combining.size(),
          "grapheme cache combining boundaries");
    check(libliui::text::grapheme::next(cache_plain, 0) == 1 &&
              libliui::text::grapheme::next(cache_plain, 1) == 2,
          "grapheme cache invalidates on same-length content change");
    check(libliui::text::grapheme::next(cache_combining, 0) == cache_combining.size(),
          "grapheme cache handles switching text content");
    std::string large_cache(70 * 1024, 'a');
    check(libliui::text::grapheme::next(large_cache, 0) == 1,
          "large text grapheme cache boundaries");
    large_cache[100] = '\r';
    large_cache[101] = '\n';
    check(libliui::text::grapheme::next(large_cache, 100) == 102 &&
              libliui::text::grapheme::prev(large_cache, 102) == 100,
          "large text grapheme cache invalidates on same-length change");
    std::string huge_cache(300 * 1024, 'b');
    check(libliui::text::grapheme::next(huge_cache, 0) == 1 &&
              libliui::text::grapheme::prev(huge_cache, huge_cache.size()) == huge_cache.size() - 1,
          "uncached huge text grapheme boundaries stay correct");
    const auto ascii_bidi = libliui::text::bidi::analyze_line("abc");
    check(ascii_bidi && ascii_bidi->base == libliui::text::bidi::Direction::ltr &&
              ascii_bidi->runs.size() == 1 && ascii_bidi->runs[0].level == 0 &&
              ascii_bidi->visual_order == std::vector<std::size_t>{0},
          "bidi ascii line");
    const auto hebrew_bidi =
        libliui::text::bidi::analyze_line("\xD7\x90\xD7\x91\xD7\x92");
    check(hebrew_bidi && hebrew_bidi->base == libliui::text::bidi::Direction::rtl &&
              hebrew_bidi->runs.size() == 1 && hebrew_bidi->runs[0].level == 1 &&
              hebrew_bidi->runs[0].begin == 0 && hebrew_bidi->runs[0].end == 6,
          "bidi rtl line");
    const std::string mixed_bidi = "abc \xD7\x90\xD7\x91\xD7\x92 123";
    const auto mixed = libliui::text::bidi::analyze_line(mixed_bidi);
    check(mixed && mixed->base == libliui::text::bidi::Direction::ltr &&
              mixed->runs.size() == 3 && mixed->runs[0].begin == 0 &&
              mixed->runs[0].end == 4 && mixed->runs[0].level == 0 &&
              mixed->runs[1].begin == 4 && mixed->runs[1].end == 11 &&
              mixed->runs[1].level == 1 && mixed->runs[2].begin == 11 &&
              mixed->runs[2].end == 14 && mixed->runs[2].level == 2 &&
              mixed->visual_order == std::vector<std::size_t>{0, 2, 1},
          "bidi mixed ltr runs and visual order");
    const std::string rtl_mixed = "\xD7\x90 123 \xD7\x91";
    const auto rtl = libliui::text::bidi::analyze_line(rtl_mixed);
    check(rtl && rtl->base == libliui::text::bidi::Direction::rtl &&
              rtl->runs.size() == 3 && rtl->runs[0].begin == 0 &&
              rtl->runs[0].end == 3 && rtl->runs[1].begin == 3 &&
              rtl->runs[1].end == 6 && rtl->runs[1].level == 2 &&
              rtl->runs[2].begin == 6 && rtl->runs[2].end == 9 &&
              rtl->visual_order == std::vector<std::size_t>{2, 1, 0},
          "bidi mixed rtl runs and visual order");
    const auto neutral = libliui::text::bidi::analyze_line("123");
    check(neutral && neutral->base == libliui::text::bidi::Direction::ltr &&
              neutral->runs.size() == 1 && neutral->runs[0].level == 0,
          "bidi neutral base direction defaults to ltr");
    const auto forced_rtl =
        libliui::text::bidi::analyze_line("abc", libliui::text::bidi::BaseDirection::rtl);
    check(forced_rtl && forced_rtl->base == libliui::text::bidi::Direction::rtl &&
              forced_rtl->runs.size() == 1 && forced_rtl->runs[0].level == 2,
          "bidi forced base direction");
    const auto empty_bidi = libliui::text::bidi::analyze_line("");
    check(empty_bidi && empty_bidi->base == libliui::text::bidi::Direction::ltr &&
              empty_bidi->runs.empty() && empty_bidi->visual_order.empty(),
          "bidi empty line");
    std::string word_text = "a\xCC\x81" " b";
    TextEdit word_edit;
    word_edit.select_word(word_text, 0);
    check(word_edit.selection(word_text) == "a\xCC\x81", "select word keeps combining grapheme");
    const std::string paragraph_text = "alpha beta\nsecond line\nthird";
    TextEdit paragraph_edit;
    paragraph_edit.select_paragraph(paragraph_text, paragraph_text.find("second") + 3);
    check(paragraph_edit.selection(paragraph_text) == "second line",
          "paragraph selection keeps the logical line");
    std::string family_text{family};
    TextEdit family_edit;
    family_edit.select_word(family_text, 7);
    check(family_edit.selection(family_text) == family_text, "select word keeps zwj grapheme");

    auto key = [](std::uint32_t keysym) {
        return libliui::wl::KeyEvent{
            .keysym = keysym,
            .text = {},
            .mods = 0,
            .pressed = true,
            .repeat = false,
            .serial = 0,
        };
    };
    std::string grapheme_edit_text = "a\xCC\x81" "b";
    TextEdit grapheme_edit;
    std::string copied_edit;
    check(grapheme_edit.apply(grapheme_edit_text, key(XKB_KEY_Right), copied_edit) == TextEdit::Key::moved,
          "text edit grapheme right result");
    check(grapheme_edit.cursor == 3, "text edit right moves a grapheme");
    check(grapheme_edit.apply(grapheme_edit_text, key(XKB_KEY_Left), copied_edit) == TextEdit::Key::moved,
          "text edit grapheme left result");
    check(grapheme_edit.cursor == 0, "text edit left moves a grapheme");
    grapheme_edit.cursor = 3;
    grapheme_edit.anchor = 3;
    check(grapheme_edit.apply(grapheme_edit_text, key(XKB_KEY_BackSpace), copied_edit) == TextEdit::Key::edited,
          "text edit grapheme backspace result");
    check(grapheme_edit_text == "b" && grapheme_edit.cursor == 0, "backspace deletes a grapheme");
    std::string emoji_edit_text{family};
    TextEdit emoji_edit;
    check(emoji_edit.apply(emoji_edit_text, key(XKB_KEY_Right), copied_edit) == TextEdit::Key::moved,
          "emoji right result");
    check(emoji_edit.cursor == family.size(), "emoji right moves one grapheme");
    std::string delete_text{combining};
    TextEdit delete_edit;
    check(delete_edit.apply(delete_text, key(XKB_KEY_Delete), copied_edit) == TextEdit::Key::edited,
          "grapheme delete result");
    check(delete_text == "b", "delete removes first grapheme");

    const auto ctrl_left = parse_shortcut("Ctrl+Left");
    check(ctrl_left.has_value(), "parse shortcut");
    if (ctrl_left) {
        check(format_shortcut(*ctrl_left) == "Ctrl+Left", "format shortcut");
        check(format_shortcut(*ctrl_left, true) == "Ctrl+←", "format shortcut display");
        check(is_reserved_shortcut(*ctrl_left) == false, "plain shortcut not reserved");
        check(is_single_key(Shortcut{.keysym = XKB_KEY_slash, .mods = 0}), "single key");
        const libliui::wl::KeyEvent key{
            .keysym = XKB_KEY_Left,
            .text = {},
            .mods = libliui::wl::mod_ctrl,
            .pressed = true,
            .repeat = false,
            .serial = 0,
        };
        check(matches_shortcut(*ctrl_left, key, true), "match shortcut");
        check(capture_shortcut(key) == ctrl_left, "capture shortcut");
    }
    check(is_reserved_shortcut(Shortcut{.keysym = XKB_KEY_a, .mods = libliui::wl::mod_ctrl}), "reserved shortcut");
    const auto question = parse_shortcut("?");
    check(question.has_value() && format_shortcut(*question) == "?", "symbol shortcut");
    check(!parse_shortcut("Ctrl+Shift"), "modifier-only shortcut rejected");

    constexpr std::string_view icon_svg =
        R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24"><rect x="4" y="4" width="16" height="16" fill="#000000"/></svg>)";
    const std::uint64_t icon_revision =
        libliui::text::icon_registry_revision();
    check(libliui::text::register_icon("libliui-test-icon", icon_svg), "register runtime icon");
    check(libliui::text::icon_registry_revision() > icon_revision,
          "runtime icon registration advances the raster revision");
    std::vector<std::uint8_t> coverage;
    check(libliui::text::rasterize_icon("libliui-test-icon", 8, coverage), "rasterize runtime icon");
    check(coverage.size() == 64, "runtime icon size");
    check(std::any_of(coverage.begin(), coverage.end(), [](std::uint8_t value) {
              return value != 0;
          }),
          "runtime icon coverage");
    check(libliui::text::unregister_icon("libliui-test-icon"), "unregister runtime icon");
    check(libliui::text::icon_registry_revision() >
              icon_revision + 1,
          "runtime icon unregistration advances the raster revision");
    check(!libliui::text::rasterize_icon("libliui-test-icon", 8, coverage), "unregistered icon absent");

    if (failures != 0) {
        return 1;
    }
    std::printf("UI core state test passed\n");
    return 0;
}
