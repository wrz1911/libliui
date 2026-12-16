#include <cmath>
#include <cstdio>
#include <vector>

#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/measure.hpp"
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

    const Size chip = measure::chip(painter, theme, "已选中", true, false, 34.0f);
    const float chip_label = std::ceil(painter.measure("已选中", theme.style(type::label, theme.text)));
    check(near(chip.width, chip_label + 28.0f + 18.0f), "chip width");
    check(chip.height == 34.0f, "chip height");
    check(measure::icon_button(18.0f, 40.0f).width == 40.0f &&
              measure::icon_button(18.0f, 40.0f).height == 40.0f,
          "icon button default square");
    check(measure::icon_button(48.0f, 40.0f).width == 48.0f, "icon button fits icon");
    check(theme.area_line_ratio == 1.55f && theme.area_pad == 10.0f, "theme text metrics");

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

    if (failures != 0) {
        return 1;
    }
    std::printf("UI measure test passed\n");
    return 0;
}
