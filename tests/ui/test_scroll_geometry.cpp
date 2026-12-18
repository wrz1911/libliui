#include <cmath>
#include <cstdio>

#include "libliui/ui/scroll_area.hpp"
#include "libliui/ui/scrollbar.hpp"

namespace {

using libliui::core::Rect;
using libliui::ui::ScrollAreaAxis;
using libliui::ui::ScrollAreaDesc;
using libliui::ui::ScrollbarDesc;
using libliui::ui::ScrollbarOrientation;
using libliui::ui::ScrollbarPart;

bool near(float actual, float expected) {
    return std::fabs(actual - expected) < 0.001f;
}

bool check(bool value, const char *message) {
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
    return value;
}

bool check_rect(const Rect &actual, Rect expected, const char *message) {
    return check(near(actual.x, expected.x) &&
                     near(actual.y, expected.y) &&
                     near(actual.width, expected.width) &&
                     near(actual.height, expected.height),
                 message);
}

} // namespace

int main() {
    bool ok = true;
    ScrollbarDesc vertical;
    vertical.orientation = ScrollbarOrientation::vertical;
    vertical.value = 0.5f;
    vertical.extent = 0.25f;
    const Rect vertical_track{10.0f, 20.0f, 12.0f, 200.0f};
    const auto vertical_layout =
        libliui::ui::scrollbar_layout(vertical, vertical_track);
    ok &= check(vertical_layout.has_value(), "vertical layout succeeds");
    if (vertical_layout) {
        const auto &geometry = *vertical_layout;
        ok &= check_rect(geometry.track, vertical_track,
                         "vertical track");
        ok &= check_rect(geometry.thumb, {12.0f, 95.0f, 8.0f, 50.0f},
                         "vertical thumb");
        ok &= check(near(geometry.value, 0.5f) &&
                         near(geometry.extent, 0.25f) &&
                         near(geometry.thumb_size, 50.0f) &&
                         near(geometry.travel, 150.0f),
                     "vertical metrics");
    }

    const auto thumb_hit =
        libliui::ui::hit_scrollbar(vertical, vertical_track, 16.0f, 100.0f);
    ok &= check(thumb_hit.has_value() &&
                     thumb_hit->part == ScrollbarPart::thumb &&
                     near(thumb_hit->grab, 5.0f) &&
                     near(thumb_hit->value, 0.5f),
                 "vertical thumb hit");
    const auto track_hit =
        libliui::ui::hit_scrollbar(vertical, vertical_track, 16.0f, 25.0f);
    ok &= check(track_hit.has_value() &&
                     track_hit->part == ScrollbarPart::track &&
                     near(track_hit->grab, 25.0f) &&
                     near(track_hit->value, 0.0f),
                 "vertical track hit clamps at the start");
    const auto miss_hit =
        libliui::ui::hit_scrollbar(vertical, vertical_track, 1.0f, 25.0f);
    ok &= check(miss_hit.has_value() &&
                     miss_hit->part == ScrollbarPart::none,
                 "scrollbar miss");
    const auto drag_value = libliui::ui::scrollbar_drag_value(
        vertical, vertical_track, 5.0f, 16.0f, 110.0f);
    ok &= check(drag_value.has_value() &&
                     near(*drag_value, (110.0f - 20.0f - 5.0f) / 150.0f),
                 "vertical drag value");

    ScrollbarDesc horizontal;
    horizontal.orientation = ScrollbarOrientation::horizontal;
    horizontal.value = 0.5f;
    horizontal.extent = 0.25f;
    const Rect horizontal_track{0.0f, 0.0f, 200.0f, 12.0f};
    const auto horizontal_layout =
        libliui::ui::scrollbar_layout(horizontal, horizontal_track);
    ok &= check(horizontal_layout.has_value(), "horizontal layout succeeds");
    if (horizontal_layout) {
        ok &= check_rect(horizontal_layout->thumb,
                         {75.0f, 2.0f, 50.0f, 8.0f},
                         "horizontal thumb");
    }
    const auto horizontal_hit =
        libliui::ui::hit_scrollbar(horizontal, horizontal_track, 90.0f, 6.0f);
    ok &= check(horizontal_hit.has_value() &&
                     horizontal_hit->part == ScrollbarPart::thumb,
                 "horizontal thumb hit");

    ScrollbarDesc no_travel;
    no_travel.orientation = ScrollbarOrientation::vertical;
    no_travel.value = 0.4f;
    no_travel.extent = 1.0f;
    const auto no_travel_value = libliui::ui::scrollbar_drag_value(
        no_travel, vertical_track, 0.0f, 16.0f, 20.0f);
    ok &= check(no_travel_value.has_value() &&
                     near(*no_travel_value, 0.4f),
                 "no-travel drag keeps the value");

    ScrollAreaDesc area;
    area.content_width = 300.0f;
    area.content_height = 400.0f;
    area.offset_x = 200.0f;
    area.offset_y = 300.0f;
    area.width = 200.0f;
    area.height = 150.0f;
    const auto area_layout =
        libliui::ui::scroll_area_layout(area, {0.0f, 0.0f, 200.0f, 150.0f});
    ok &= check(area_layout.has_value(), "scroll area layout succeeds");
    if (area_layout) {
        const auto &geometry = *area_layout;
        ok &= check(geometry.axes ==
                        (ScrollAreaAxis::vertical |
                         ScrollAreaAxis::horizontal),
                    "both axes detected");
        ok &= check_rect(geometry.viewport, {0.0f, 0.0f, 188.0f, 138.0f},
                         "scroll area viewport");
        ok &= check_rect(geometry.vertical_bar,
                         {188.0f, 0.0f, 12.0f, 138.0f},
                         "vertical bar track");
        ok &= check_rect(geometry.horizontal_bar,
                         {0.0f, 138.0f, 188.0f, 12.0f},
                         "horizontal bar track");
        ok &= check(near(geometry.offset_x, 112.0f) &&
                         near(geometry.offset_y, 262.0f) &&
                         near(geometry.max_offset_x, 112.0f) &&
                         near(geometry.max_offset_y, 262.0f),
                     "scroll area offsets are clamped");
    }

    ScrollAreaDesc fitted;
    fitted.content_width = 50.0f;
    fitted.content_height = 50.0f;
    fitted.offset_x = 100.0f;
    fitted.offset_y = 100.0f;
    fitted.width = 200.0f;
    fitted.height = 150.0f;
    const auto fitted_layout = libliui::ui::scroll_area_layout(
        fitted, {0.0f, 0.0f, 200.0f, 150.0f});
    ok &= check(fitted_layout.has_value() &&
                     fitted_layout->axes == ScrollAreaAxis::none &&
                     near(fitted_layout->offset_x, 0.0f) &&
                     near(fitted_layout->offset_y, 0.0f) &&
                     near(fitted_layout->max_offset_x, 0.0f) &&
                     near(fitted_layout->max_offset_y, 0.0f),
                 "fitted scroll area has no overflow");

    ScrollAreaDesc narrow;
    narrow.content_width = 180.0f;
    narrow.content_height = 400.0f;
    narrow.offset_y = 100.0f;
    narrow.width = 200.0f;
    narrow.height = 150.0f;
    const auto narrow_layout = libliui::ui::scroll_area_layout(
        narrow, {0.0f, 0.0f, 200.0f, 150.0f});
    ok &= check(narrow_layout.has_value() &&
                     narrow_layout->axes == ScrollAreaAxis::vertical &&
                     near(narrow_layout->viewport.width, 188.0f) &&
                     near(narrow_layout->viewport.height, 150.0f) &&
                     near(narrow_layout->offset_y, 100.0f) &&
                     near(narrow_layout->max_offset_y, 250.0f),
                 "narrow scroll area stays vertical");

    return ok ? 0 : 1;
}
