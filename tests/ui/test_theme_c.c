#include <stdio.h>

#include "libliui/ui/theme.h"

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", message);
    }
}

int main(void) {
    libliui_ui_theme *light = NULL;
    libliui_ui_theme *dark = NULL;
    check(libliui_ui_theme_create(LIBLIUI_UI_THEME_LIGHT, &light) ==
              LIBLIUI_RESULT_OK,
          "create light theme");
    check(libliui_ui_theme_create(LIBLIUI_UI_THEME_DARK, &dark) ==
              LIBLIUI_RESULT_OK,
          "create dark theme");
    check(!libliui_ui_theme_is_dark(light), "light theme flag");
    check(libliui_ui_theme_is_dark(dark), "dark theme flag");
    check(!libliui_ui_theme_is_high_contrast(light),
          "light theme is not high contrast");

    libliui_color light_bg = {0};
    libliui_color dark_bg = {0};
    check(libliui_ui_theme_color(light, LIBLIUI_UI_THEME_COLOR_BG,
                                  &light_bg) == LIBLIUI_RESULT_OK,
          "light background color");
    check(libliui_ui_theme_color(dark, LIBLIUI_UI_THEME_COLOR_BG,
                                  &dark_bg) == LIBLIUI_RESULT_OK,
          "dark background color");
    check(light_bg.r > dark_bg.r, "light and dark backgrounds differ");

    float radius = 0.0f;
    float font_size = 0.0f;
    check(libliui_ui_theme_metric(light, LIBLIUI_UI_THEME_METRIC_RADIUS,
                                  &radius) == LIBLIUI_RESULT_OK &&
              radius > 9.99f && radius < 10.01f,
          "default radius");
    check(libliui_ui_theme_metric(light, LIBLIUI_UI_THEME_METRIC_FONT_SIZE,
                                  &font_size) == LIBLIUI_RESULT_OK &&
              font_size > 13.99f && font_size < 14.01f,
          "default font size");

    libliui_ui_theme *contrast = NULL;
    check(libliui_ui_theme_high_contrast(dark, &contrast) ==
              LIBLIUI_RESULT_OK &&
              contrast != NULL,
          "create high contrast theme");
    check(libliui_ui_theme_is_high_contrast(contrast),
          "high contrast flag");
    check(!libliui_ui_theme_is_high_contrast(dark),
          "source theme remains unchanged");
    float boost = 0.0f;
    check(libliui_ui_theme_metric(contrast,
                                  LIBLIUI_UI_THEME_METRIC_CONTRAST_BOOST,
                                  &boost) == LIBLIUI_RESULT_OK &&
              boost > 1.5f,
          "high contrast boosts contrast");

    libliui_color text_color = {0};
    check(libliui_ui_theme_color(dark, LIBLIUI_UI_THEME_COLOR_TEXT,
                                  &text_color) == LIBLIUI_RESULT_OK,
          "text color lookup");
    check(libliui_ui_theme_color(dark, (libliui_ui_theme_color_token)999,
                                  &text_color) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid color token");
    check(libliui_ui_theme_metric(dark, (libliui_ui_theme_metric_token)999,
                                  &radius) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid metric token");
    libliui_ui_theme *invalid = NULL;
    check(libliui_ui_theme_create((libliui_ui_theme_kind)999, &invalid) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid theme kind");
    libliui_ui_theme *null_contrast = NULL;
    check(libliui_ui_theme_high_contrast(NULL, &null_contrast) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "high contrast rejects null theme");

    libliui_color custom_accent = {0.92f, 0.25f, 0.10f, 1.0f};
    libliui_ui_theme *custom = NULL;
    check(libliui_ui_theme_with_color(
              dark, LIBLIUI_UI_THEME_COLOR_ACCENT, custom_accent,
              &custom) == LIBLIUI_RESULT_OK &&
              custom != NULL,
          "derive a custom color theme");
    libliui_color actual = {0};
    libliui_color source_accent = {0};
    check(libliui_ui_theme_color(
              custom, LIBLIUI_UI_THEME_COLOR_ACCENT, &actual) ==
                  LIBLIUI_RESULT_OK &&
              actual.r == custom_accent.r && actual.g == custom_accent.g &&
              actual.b == custom_accent.b && actual.a == custom_accent.a,
          "custom accent is applied");
    check(libliui_ui_theme_color(
              dark, LIBLIUI_UI_THEME_COLOR_ACCENT, &source_accent) ==
                  LIBLIUI_RESULT_OK &&
              (source_accent.r != custom_accent.r ||
               source_accent.g != custom_accent.g),
          "source theme remains unchanged after with_color");
    libliui_ui_theme *custom_faint = NULL;
    check(libliui_ui_theme_with_color(
              dark, LIBLIUI_UI_THEME_COLOR_FAINT, custom_accent,
              &custom_faint) == LIBLIUI_RESULT_OK,
          "derived color token is writable");
    check(libliui_ui_theme_color(
              custom_faint, LIBLIUI_UI_THEME_COLOR_FAINT, &actual) ==
                  LIBLIUI_RESULT_OK &&
              actual.r == custom_accent.r && actual.g == custom_accent.g &&
              actual.b == custom_accent.b,
          "custom faint is applied");
    libliui_ui_theme_destroy(custom_faint);
    libliui_color bad_color = {2.0f, 0.0f, 0.0f, 1.0f};
    check(libliui_ui_theme_with_color(
              dark, LIBLIUI_UI_THEME_COLOR_ACCENT, bad_color,
              &null_contrast) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "out-of-range color is rejected");
    check(libliui_ui_theme_with_color(
              NULL, LIBLIUI_UI_THEME_COLOR_ACCENT, custom_accent,
              &null_contrast) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "with_color rejects null theme");
    libliui_ui_theme *custom_metric = NULL;
    check(libliui_ui_theme_with_metric(
              dark, LIBLIUI_UI_THEME_METRIC_RADIUS, 14.0f,
              &custom_metric) == LIBLIUI_RESULT_OK,
          "derive a custom metric theme");
    float custom_radius = 0.0f;
    check(libliui_ui_theme_metric(
              custom_metric, LIBLIUI_UI_THEME_METRIC_RADIUS,
              &custom_radius) == LIBLIUI_RESULT_OK &&
              custom_radius == 14.0f,
          "custom radius is applied");
    check(libliui_ui_theme_metric(
              dark, LIBLIUI_UI_THEME_METRIC_RADIUS, &radius) ==
                  LIBLIUI_RESULT_OK &&
              radius > 9.99f && radius < 10.01f,
          "source metric remains unchanged");
    check(libliui_ui_theme_with_metric(
              dark, LIBLIUI_UI_THEME_METRIC_RADIUS, -1.0f,
              &null_contrast) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "negative metric is rejected");
    libliui_ui_theme_destroy(custom_metric);
    libliui_ui_theme *custom_color = NULL;
    const libliui_color brand = {0.25f, 0.5f, 0.75f, 1.0f};
    check(libliui_ui_theme_with_custom_color(
              dark, "brand", 5, brand, &custom_color) == LIBLIUI_RESULT_OK,
          "custom color theme");
    libliui_color actual_brand = {0};
    check(libliui_ui_theme_custom_color(
              custom_color, "brand", 5, &actual_brand) == LIBLIUI_RESULT_OK &&
              actual_brand.r == brand.r && actual_brand.g == brand.g &&
              actual_brand.b == brand.b,
          "custom color is readable");
    check(libliui_ui_theme_custom_color_count(custom_color) == 1,
          "custom color count");
    const char *custom_name = NULL;
    uint32_t custom_name_length = 0;
    check(libliui_ui_theme_custom_color_name(
              custom_color, 0, &custom_name, &custom_name_length) ==
              LIBLIUI_RESULT_OK &&
              custom_name_length == 5 &&
              custom_name != NULL && custom_name[0] == 'b',
          "custom color name is enumerated");
    check(libliui_ui_theme_custom_color(
              dark, "brand", 5, &actual_brand) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "source theme does not gain the custom color");
    libliui_ui_theme *cloned = NULL;
    check(libliui_ui_theme_clone(custom_color, &cloned) ==
              LIBLIUI_RESULT_OK &&
              libliui_ui_theme_custom_color(
                  cloned, "brand", 5, &actual_brand) ==
                  LIBLIUI_RESULT_OK &&
              actual_brand.b == brand.b,
          "theme clone keeps custom colors");
    libliui_ui_theme_destroy(cloned);
    libliui_ui_theme_destroy(custom_color);
    libliui_ui_theme_destroy(custom);

    libliui_ui_theme_destroy(contrast);
    libliui_ui_theme_destroy(light);
    libliui_ui_theme_destroy(dark);
    libliui_ui_theme_destroy(NULL);
    return failures == 0 ? 0 : 1;
}
