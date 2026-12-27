#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>

#include "libliui/ui/civil_datetime.hpp"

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

    check(offsetof(libliui_ui_civil_datetime, year) == 4 &&
              offsetof(libliui_ui_civil_datetime, second) == 24 &&
              sizeof(libliui_ui_civil_datetime) == 32,
          "public struct layout");

    auto parsed = parse_civil_datetime("2025-08-01T12:00:00.5");
    check(parsed && parsed->year == 2025 && parsed->month == 8 &&
              parsed->day == 1 && parsed->hour == 12 &&
              parsed->minute == 0 &&
              std::fabs(parsed->second - 0.5) < 1e-12,
          "parse fractional civil datetime");
    if (parsed) {
        auto formatted = format_civil_datetime(*parsed);
        check(formatted && *formatted == "2025-08-01 12:00:00.500",
              "format fractional civil datetime");
    }

    auto spaced = parse_civil_datetime("2000-01-01 12:00:00");
    check(spaced && format_civil_datetime(*spaced) &&
              *format_civil_datetime(*spaced) == "2000-01-01 12:00:00",
          "parse/format space separated civil datetime");
    auto date_only = parse_civil_datetime("2025-08-01T12:00:00");
    check(date_only && format_civil_date(*date_only) &&
              *format_civil_date(*date_only) == "2025-08-01",
          "format civil date");

    auto bad_syntax = parse_civil_datetime("2025-08-01T12:00:00x");
    check(!bad_syntax &&
              bad_syntax.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "reject trailing text");
    auto empty = parse_civil_datetime("");
    check(!empty && empty.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "reject empty text");
    auto out_of_range = parse_civil_datetime("2025-13-01T12:00:00");
    check(out_of_range && out_of_range->month == 13,
          "parse does not range check");
    if (out_of_range) {
        auto shifted = shift_civil_hours(*out_of_range, 1);
        check(!shifted &&
                  shifted.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT,
              "shift validates date");
    }

    auto leap_day = parse_civil_datetime("2024-02-28T12:00:00");
    if (leap_day) {
        auto next_day = shift_civil_hours(*leap_day, 24);
        check(next_day && format_civil_datetime(*next_day) &&
                  *format_civil_datetime(*next_day) ==
                      "2024-02-29 12:00:00",
              "shift into leap day");
    }

    auto cutover_before = parse_civil_datetime("1582-10-04T12:00:00");
    auto cutover_after = parse_civil_datetime("1582-10-15T12:00:00");
    if (cutover_before && cutover_after) {
        auto forward = shift_civil_hours(*cutover_before, 24);
        auto backward = shift_civil_hours(*cutover_after, -24);
        check(forward && format_civil_datetime(*forward) &&
                  *format_civil_datetime(*forward) ==
                      "1582-10-15 12:00:00",
              "shift across 1582 cutover forward");
        check(backward && format_civil_datetime(*backward) &&
                  *format_civil_datetime(*backward) ==
                      "1582-10-04 12:00:00",
              "shift across 1582 cutover backward");
    }

    auto years_start = parse_civil_datetime("0001-01-01T00:00:00");
    auto years_end = parse_civil_datetime("9999-12-31T23:00:00");
    check(years_start && years_end &&
              !shift_civil_hours(*years_start, -1) &&
              !shift_civil_hours(*years_end, 1),
          "shift year bounds 1..9999");

    auto invalid_second =
        shift_civil_hours(CivilDateTime{2025, 8, 1, 12, 0, 61.0}, 1);
    check(!invalid_second, "shift rejects second 61");
    auto nan_second = shift_civil_hours(
        CivilDateTime{2025, 8, 1, 12, 0,
                      std::numeric_limits<double>::quiet_NaN()},
        1);
    check(!nan_second, "shift rejects NaN second");

    auto now = current_local_civil();
    check(now && now->year >= 2000 && now->month >= 1 &&
              now->month <= 12 && now->hour < 24 &&
              now->minute < 60,
          "current local civil datetime");

    return failures == 0 ? 0 : 1;
}
