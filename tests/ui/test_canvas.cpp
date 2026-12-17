#include <cmath>
#include <cstdio>

#include "libliui/ui/canvas.hpp"

int document_failures();
int splitter_failures();
int document_table_failures();
int list_failures();
int date_time_picker_failures();
int a11y_failures();

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool near(float a, float b) {
    return std::fabs(a - b) < 0.01f;
}

} // namespace

int main() {
    using namespace libliui::ui;

    auto light = Theme::create(ThemeKind::light);
    check(light.has_value(), "light theme creates");
    if (!light) {
        return 1;
    }
    auto display = text_style(*light, TextRole::display, ThemeColor::text);
    auto body = text_style(*light, TextRole::body, ThemeColor::text_dim);
    auto micro = text_style(*light, TextRole::micro, ThemeColor::text);
    check(display && near(display->size, 28.0f), "display text size");
    check(body && near(body->size, 14.0f), "body text size");
    check(micro && near(micro->size, 11.0f), "micro text size");
    auto theme_color = light->color(ThemeColor::text_dim);
    check(body && theme_color && near(body->color.r, theme_color->r) &&
              near(body->color.g, theme_color->g) &&
              near(body->color.b, theme_color->b) &&
              near(body->color.a, theme_color->a),
          "C++ text style uses theme color");
    check(!text_style(*light, static_cast<TextRole>(99), ThemeColor::text),
          "C++ rejects invalid text role");
    check(!text_style(*light, TextRole::body, static_cast<ThemeColor>(99)),
          "C++ rejects invalid theme color");
    failures += document_failures();
    failures += splitter_failures();
    failures += document_table_failures();
    failures += list_failures();
    failures += date_time_picker_failures();
    failures += a11y_failures();
    return failures == 0 ? 0 : 1;
}
