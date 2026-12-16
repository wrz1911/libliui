#include <math.h>
#include <stdio.h>

#include "libliui/ui/canvas.h"
#include "libliui/ui/theme.h"

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", message);
    }
}

static int near(float a, float b) {
    return fabsf(a - b) < 0.01f;
}

int main(void) {
    libliui_ui_theme *light = NULL;
    check(libliui_ui_theme_create(LIBLIUI_UI_THEME_LIGHT, &light) ==
              LIBLIUI_RESULT_OK &&
              light != NULL,
          "light theme creates");
    if (light == NULL) {
        return 1;
    }

    libliui_text_style style = {0};
    check(libliui_ui_canvas_text_style(
              light, LIBLIUI_UI_TEXT_DISPLAY, LIBLIUI_UI_THEME_COLOR_TEXT,
              &style) == LIBLIUI_RESULT_OK &&
              near(style.size, 28.0f) && style.struct_size == sizeof(style),
          "display role resolves to 28px");
    check(libliui_ui_canvas_text_style(
              light, LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
              &style) == LIBLIUI_RESULT_OK &&
              near(style.size, 14.0f),
          "body role resolves to 14px");
    check(libliui_ui_canvas_text_style(
              light, LIBLIUI_UI_TEXT_MICRO, LIBLIUI_UI_THEME_COLOR_TEXT,
              &style) == LIBLIUI_RESULT_OK &&
              near(style.size, 11.0f),
          "micro role resolves to 11px");
    libliui_color theme_color = {0};
    check(libliui_ui_theme_color(light, LIBLIUI_UI_THEME_COLOR_TEXT,
                                 &theme_color) == LIBLIUI_RESULT_OK &&
              libliui_ui_canvas_text_style(
                  light, LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT,
                  &style) == LIBLIUI_RESULT_OK &&
              near(style.color.r, theme_color.r) &&
              near(style.color.g, theme_color.g) &&
              near(style.color.b, theme_color.b) &&
              near(style.color.a, theme_color.a),
          "text style uses the theme color token");
    check(libliui_ui_canvas_text_style(
              light, (libliui_ui_text_role)99, LIBLIUI_UI_THEME_COLOR_TEXT,
              &style) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid role is rejected");
    check(libliui_ui_canvas_text_style(
              light, LIBLIUI_UI_TEXT_BODY,
              (libliui_ui_theme_color_token)99, &style) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid color is rejected");
    check(libliui_ui_canvas_text_style(
              NULL, LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT,
              &style) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null theme is rejected");
    check(libliui_ui_canvas_text_style(
              light, LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT,
              NULL) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null output is rejected");

    libliui_ui_canvas canvas = {0};
    libliui_ui_canvas_init(&canvas, NULL, light);
    check(canvas.struct_size == sizeof(canvas) && canvas.core == NULL &&
              canvas.theme == light,
          "canvas view initializes as non-owning");
    libliui_ui_canvas_init(NULL, NULL, light);
    const libliui_rect rect = {0.0f, 0.0f, 100.0f, 40.0f};
    float width = 0.0f;
    check(libliui_ui_canvas_fill(&canvas, rect, 0.0f,
                                 LIBLIUI_UI_THEME_COLOR_SURFACE) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "fill rejects a view without a core canvas");
    check(libliui_ui_canvas_stroke(&canvas, rect, 0.0f, 1.0f,
                                   LIBLIUI_UI_THEME_COLOR_BORDER) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "stroke rejects a view without a core canvas");
    check(libliui_ui_canvas_draw_text(&canvas, 0.0f, 12.0f, "x", 1,
                                      LIBLIUI_UI_TEXT_BODY,
                                      LIBLIUI_UI_THEME_COLOR_TEXT) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "draw_text rejects a view without a core canvas");
    check(libliui_ui_canvas_measure_text(&canvas, "x", 1,
                                         LIBLIUI_UI_TEXT_BODY,
                                         LIBLIUI_UI_THEME_COLOR_TEXT,
                                         &width) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "measure_text rejects a view without a core canvas");
    check(libliui_ui_canvas_draw_focus_ring(&canvas, rect) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "focus ring rejects a view without a core canvas");
    check(libliui_ui_canvas_draw_separator(&canvas, rect) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "separator rejects a view without a core canvas");
    check(libliui_ui_canvas_draw_icon(&canvas, "save", 4, rect,
                                      LIBLIUI_UI_THEME_COLOR_TEXT) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "icon rejects a view without a core canvas");

    libliui_ui_theme_destroy(light);
    return failures == 0 ? 0 : 1;
}
