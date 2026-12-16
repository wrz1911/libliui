#include <cstdio>

#include "libliui/ui/theme.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    using namespace libliui::ui;

    auto light = Theme::create(ThemeKind::light);
    auto dark = Theme::create(ThemeKind::dark);
    check(light.has_value() && dark.has_value(), "create themes");
    if (!light || !dark) {
        return 1;
    }
    check(!light->is_dark() && dark->is_dark(), "theme dark flags");
    const auto light_bg = light->color(ThemeColor::bg);
    const auto dark_bg = dark->color(ThemeColor::bg);
    check(light_bg && dark_bg && light_bg->r > dark_bg->r,
          "theme background colors");
    const auto radius = light->metric(ThemeMetric::radius);
    check(radius && *radius == 10.0f, "theme radius");
    const auto on_accent = dark->color(ThemeColor::on_accent);
    check(on_accent.has_value(), "derived on-accent color");
    const auto wood = light->color(ThemeColor::wood);
    const auto fire = dark->color(ThemeColor::fire);
    check(wood && fire && wood->g > wood->r && fire->r > fire->g,
          "five-element colors");

    auto contrast = dark->high_contrast();
    check(contrast.has_value() && contrast->is_high_contrast(),
          "high contrast theme");
    check(!dark->is_high_contrast(), "source theme remains untouched");
    if (contrast) {
        const auto boost = contrast->metric(ThemeMetric::contrast_boost);
        check(boost && *boost > 1.5f, "contrast boost metric");
        check(contrast->color(ThemeColor::wood).has_value(),
              "high-contrast five-element color");
    }

    check(!light->color(static_cast<ThemeColor>(999)).has_value(),
          "invalid color token");
    check(!Theme::create(static_cast<ThemeKind>(999)).has_value(),
          "invalid theme kind");

    Theme moved = std::move(*dark);
    check(moved.is_dark(), "theme move");
    return failures == 0 ? 0 : 1;
}
