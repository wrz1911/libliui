#include <cstdio>

#include "libliui/ui/theme.hpp"
#include "libliui/ui/theme_file.hpp"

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

    auto custom = dark->with_color(ThemeColor::accent,
                                   libliui::core::Color{0.92f, 0.25f,
                                                         0.10f, 1.0f});
    check(custom.has_value(), "custom accent theme");
    if (custom) {
        const auto accent = custom->color(ThemeColor::accent);
        check(accent && accent->r == 0.92f && accent->g == 0.25f &&
                  accent->b == 0.10f,
              "custom accent applied");
        check(dark->color(ThemeColor::accent) &&
                  dark->color(ThemeColor::accent)->r != 0.92f,
              "source theme unchanged by with_color");
        auto faint = custom->with_color(
            ThemeColor::faint,
            libliui::core::Color{0.0f, 0.0f, 0.0f, 1.0f});
        check(faint.has_value() && faint->color(ThemeColor::faint) &&
                  faint->color(ThemeColor::faint)->r == 0.0f,
              "derived color token is writable");
        auto metric = dark->with_metric(ThemeMetric::radius, 14.0f);
        check(metric.has_value() && metric->metric(ThemeMetric::radius) &&
                  *metric->metric(ThemeMetric::radius) == 14.0f,
              "custom metric theme");
        check(!dark->with_metric(ThemeMetric::radius, -1.0f).has_value(),
              "negative metric is rejected");
    }
    auto custom_color = dark->with_custom_color(
        "brand", libliui::core::Color{0.25f, 0.5f, 0.75f, 1.0f});
    check(custom_color.has_value() &&
              custom_color->custom_color("brand") &&
              custom_color->custom_color("brand")->b == 0.75f &&
              !dark->custom_color("brand"),
          "custom color token");
    if (custom_color) {
        const std::string serialized = theme_to_text(*custom_color);
        check(serialized.find("custom.brand=#4080bf") != std::string::npos,
              "theme serialization keeps custom colors");
        auto loaded = apply_theme_text(
            *dark, "accent = #112233\nradius = 12\ncustom.brand = #010203\n");
        check(loaded.has_value() && loaded->color(ThemeColor::accent) &&
                  loaded->color(ThemeColor::accent)->r < 0.1f &&
                  loaded->metric(ThemeMetric::radius) &&
                  *loaded->metric(ThemeMetric::radius) == 12.0f &&
                  loaded->custom_color("brand") &&
                  loaded->custom_color("brand")->r < 0.01f,
              "theme text overrides colors, metrics and custom tokens");
        auto invalid = apply_theme_text(*dark, "unknown=1\n");
        check(!invalid.has_value() && invalid.error().line == 1,
              "theme text reports line of unknown key");
    }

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
