#include <cmath>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include "internal.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/ui/scaled_surface.hpp"
#include "libliui/ui/theme.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

struct DrawRecord {
    std::uint32_t kind = 0;
    libliui_rect bounds{};
};

struct ObserverState {
    std::vector<DrawRecord> records;
};

void LIBLIUI_CALL observe(void *userdata, std::uint32_t kind,
                          libliui_rect bounds) {
    static_cast<ObserverState *>(userdata)->records.push_back(
        DrawRecord{kind, bounds});
}

bool same_records(const std::vector<DrawRecord> &left,
                  const std::vector<DrawRecord> &right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (left[index].kind != right[index].kind ||
            left[index].bounds.x != right[index].bounds.x ||
            left[index].bounds.y != right[index].bounds.y ||
            left[index].bounds.width != right[index].bounds.width ||
            left[index].bounds.height != right[index].bounds.height) {
            return false;
        }
    }
    return true;
}

} // namespace

int main() {
    using namespace libliui;

    text::Fonts fonts;
    text::Shaper shaper(fonts);
    ui::Painter painter{shaper, fonts};
    libliui_core_canvas raw{};
    raw.painter = &painter;
    raw.width = 800.0f;
    raw.height = 600.0f;
    raw.scale = 1.0f;
    raw.active = true;
    painter.begin(1.0f, 0.0f, 0.0f);
    core::Canvas canvas = core::Canvas::from_native(&raw);
    auto theme = ui::Theme::create(ui::ThemeKind::light);
    check(theme.has_value(), "theme creation");
    if (!theme) {
        return 1;
    }
    check(canvas.push_clip(core::Rect{0.0f, 0.0f, 800.0f, 600.0f})
              .has_value(),
          "canvas clip");
    ObserverState observer;
    check(libliui_core_canvas_set_draw_observer(&raw, observe, &observer) ==
              LIBLIUI_RESULT_OK,
          "draw observer install");

    check(!ui::ScaledSurface::create(canvas, *theme, 0.0f, 0.0f, 0.0f),
          "create rejects zero scale");
    check(!ui::ScaledSurface::create(canvas, *theme, 0.0f, 0.0f, -1.0f),
          "create rejects negative scale");
    check(!ui::ScaledSurface::create(canvas, *theme, 0.0f, 0.0f,
                                     std::nan("")),
          "create rejects non-finite scale");
    check(!ui::ScaledSurface::create(canvas, *theme, std::nan(""), 0.0f,
                                     1.0f),
          "create rejects non-finite offset");
    auto surface =
        ui::ScaledSurface::create(canvas, *theme, 10.0f, 20.0f, 2.0f);
    check(surface.has_value(), "create valid surface");
    if (!surface) {
        return 1;
    }
    check(surface->offset_x() == 10.0f && surface->offset_y() == 20.0f &&
              surface->scale() == 2.0f,
          "accessors echo offset and scale");
    const core::Rect rect = surface->to_window_rect(5.0f, 6.0f, 20.0f, 10.0f);
    check(rect.x == 20.0f && rect.y == 32.0f && rect.width == 40.0f &&
              rect.height == 20.0f,
          "page rect maps to window rect");

    const auto theme_color = theme->color(ui::ThemeColor::text);
    const auto color = surface->color(ui::ThemeColor::text);
    check(theme_color && color && color->r == theme_color->r &&
              color->g == theme_color->g && color->b == theme_color->b &&
              color->a == theme_color->a,
          "color token matches theme");
    auto style = surface->text_style(ui::TextRole::body, ui::ThemeColor::text,
                                     12.0f, true);
    check(style && style->size == 24.0f && style->bold,
          "text style scales size and sets bold");
    check(!surface->text_style(ui::TextRole::body, ui::ThemeColor::text,
                               0.0f, false),
          "text style rejects zero page size");
    check(!surface->text_style(ui::TextRole::body, ui::ThemeColor::text,
                               std::nan(""), false),
          "text style rejects non-finite page size");
    if (!style) {
        return 1;
    }

    const char *sample = "ScaledSurface 123";
    const auto window_width = canvas.measure_text(sample, *style);
    const auto page_width = surface->measure_width(sample, *style);
    check(window_width && page_width &&
              *page_width == *window_width / 2.0f,
          "measure width returns page units");

    observer.records.clear();
    check(surface->fill(5.0f, 6.0f, 20.0f, 10.0f,
                        core::Color{0.1f, 0.2f, 0.3f, 1.0f})
              .has_value(),
          "fill succeeds");
    check(observer.records.size() == 1 &&
              observer.records[0].bounds.x == 20.0f &&
              observer.records[0].bounds.y == 32.0f &&
              observer.records[0].bounds.width == 40.0f &&
              observer.records[0].bounds.height == 20.0f,
          "fill emits scaled window rect");

    const float anchor_x = 30.0f;
    const float baseline = 50.0f;
    const float top = 40.0f;
    const float row_height = 30.0f;
    const float window_anchor_x = 10.0f + anchor_x * 2.0f;
    const float window_baseline = 20.0f + baseline * 2.0f;
    const auto check_text =
        [&](const char *label, const std::expected<void, core::Error> &via,
            float expected_x, float expected_baseline) {
            check(via.has_value(), label);
            const auto observed = observer.records;
            observer.records.clear();
            check(canvas.draw_text(expected_x, expected_baseline, sample,
                                   *style)
                      .has_value(),
                  label);
            check(same_records(observed, observer.records), label);
        };

    observer.records.clear();
    const auto start = surface->text_baseline(
        anchor_x, baseline, sample, *style, ui::TextAnchor::start);
    check_text("text_baseline start", start, window_anchor_x,
               window_baseline);
    observer.records.clear();
    const auto center = surface->text_baseline(
        anchor_x, baseline, sample, *style, ui::TextAnchor::center);
    check_text("text_baseline center", center,
               window_anchor_x - *window_width * 0.5f, window_baseline);
    observer.records.clear();
    const auto end = surface->text_baseline(
        anchor_x, baseline, sample, *style, ui::TextAnchor::end);
    check_text("text_baseline end", end, window_anchor_x - *window_width,
               window_baseline);

    const auto metrics = canvas.text_metrics(*style);
    check(metrics.has_value(), "text metrics");
    if (metrics) {
        observer.records.clear();
        const auto top_align =
            surface->text_top(anchor_x, top, sample, *style);
        check_text("text_top", top_align, window_anchor_x,
                   20.0f + top * 2.0f + metrics->ascent);
        observer.records.clear();
        const auto row_align = surface->text_row(
            anchor_x, top, row_height, sample, *style);
        check_text("text_row", row_align, window_anchor_x,
                   20.0f + top * 2.0f +
                       (row_height * 2.0f + metrics->ascent -
                        metrics->descent) *
                           0.5f);
    }

    check(libliui_core_canvas_set_draw_observer(&raw, nullptr, nullptr) ==
              LIBLIUI_RESULT_OK,
          "draw observer remove");

    return failures == 0 ? 0 : 1;
}
