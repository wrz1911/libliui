#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "libliui/ui/civil_datetime.h"

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", message);
    }
}

static int text_is(const char *text, uint32_t length, const char *expected) {
    return text != NULL && length == strlen(expected) &&
           memcmp(text, expected, length) == 0;
}

static libliui_ui_civil_datetime make_value(int32_t year, uint32_t month,
                                            uint32_t day, uint32_t hour,
                                            uint32_t minute, double second) {
    libliui_ui_civil_datetime value = {0};
    value.struct_size = (uint32_t)sizeof(value);
    value.year = year;
    value.month = month;
    value.day = day;
    value.hour = hour;
    value.minute = minute;
    value.second = second;
    return value;
}

int main(void) {
    libliui_ui_civil_datetime value = {0};
    value.struct_size = 4;
    check(libliui_ui_civil_datetime_parse("2025-08-01T12:00:00", 19,
                                          &value) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "parse rejects short struct_size");
    value.struct_size = (uint32_t)sizeof(value);
    check(libliui_ui_civil_datetime_parse("2025-08-01T12:00:00.5", 21,
                                          &value) == LIBLIUI_RESULT_OK &&
              value.year == 2025 && value.month == 8 && value.day == 1 &&
              value.hour == 12 && value.minute == 0 &&
              fabs(value.second - 0.5) < 1e-12,
          "parse fractional seconds");
    check(libliui_ui_civil_datetime_parse("2000-01-01 12:00:00", 19,
                                          &value) == LIBLIUI_RESULT_OK &&
              value.year == 2000 && value.hour == 12,
          "parse space separator");
    check(libliui_ui_civil_datetime_parse("2025-13-01T12:00:00", 19,
                                          &value) == LIBLIUI_RESULT_OK &&
              value.month == 13,
          "parse keeps out-of-range fields for caller validation");
    check(libliui_ui_civil_datetime_parse("2025-08-01T12:00:00", 20,
                                          &value) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "parse rejects trailing character");
    check(libliui_ui_civil_datetime_parse("2025-08-01", 10, &value) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "parse rejects missing time");
    check(libliui_ui_civil_datetime_parse("", 0, &value) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "parse rejects empty text");
    check(libliui_ui_civil_datetime_parse(NULL, 19, &value) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "parse rejects null text");
    check(libliui_ui_civil_datetime_parse("2025-08-01T12:00:00", 19, NULL) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "parse rejects null output");

    {
        char *text = NULL;
        uint32_t length = 0;
        value = make_value(2025, 8, 1, 12, 0, 0.5);
        check(libliui_ui_civil_datetime_format(&value, &text, &length) ==
                      LIBLIUI_RESULT_OK &&
                  text_is(text, length, "2025-08-01 12:00:00.500"),
              "format fractional time");
        libliui_ui_civil_datetime_text_destroy(text);
        value = make_value(2000, 1, 1, 12, 0, 0.0);
        text = NULL;
        check(libliui_ui_civil_datetime_format(&value, &text, &length) ==
                      LIBLIUI_RESULT_OK &&
                  text_is(text, length, "2000-01-01 12:00:00"),
              "format whole second");
        libliui_ui_civil_datetime_text_destroy(text);
        text = NULL;
        check(libliui_ui_civil_datetime_format_date(&value, &text,
                                                    &length) ==
                      LIBLIUI_RESULT_OK &&
                  text_is(text, length, "2000-01-01"),
              "format date");
        libliui_ui_civil_datetime_text_destroy(text);
        libliui_ui_civil_datetime_text_destroy(NULL);
        check(libliui_ui_civil_datetime_format(NULL, &text, &length) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "format rejects null value");
        check(libliui_ui_civil_datetime_format(&value, NULL, &length) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "format rejects null output");
    }

    {
        libliui_ui_civil_datetime out = {0};
        out.struct_size = (uint32_t)sizeof(out);
        libliui_ui_civil_datetime base =
            make_value(2025, 8, 1, 12, 0, 0.5);
        check(libliui_ui_civil_datetime_shift_hours(&base, 1, &out) ==
                      LIBLIUI_RESULT_OK &&
                  out.hour == 13 && out.minute == 0 &&
                  fabs(out.second - 0.5) < 1e-12,
              "shift keeps fraction and hour");
        check(libliui_ui_civil_datetime_shift_hours(&base, 24, &out) ==
                      LIBLIUI_RESULT_OK &&
                  out.year == 2025 && out.month == 8 && out.day == 2 &&
                  out.hour == 12,
              "shift one day");
        check(libliui_ui_civil_datetime_shift_hours(&base, -1, &out) ==
                      LIBLIUI_RESULT_OK &&
                  out.hour == 11,
              "shift backward hour");
        base = make_value(2024, 2, 28, 12, 0, 0.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, 24, &out) ==
                      LIBLIUI_RESULT_OK &&
                  out.year == 2024 && out.month == 2 && out.day == 29,
              "shift into leap day");
        base = make_value(1582, 10, 4, 12, 0, 0.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, 24, &out) ==
                      LIBLIUI_RESULT_OK &&
                  out.year == 1582 && out.month == 10 && out.day == 15,
              "shift across Julian/Gregorian cutover forward");
        base = make_value(1582, 10, 15, 12, 0, 0.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, -24, &out) ==
                      LIBLIUI_RESULT_OK &&
                  out.year == 1582 && out.month == 10 && out.day == 4,
              "shift across Julian/Gregorian cutover backward");
        base = make_value(1582, 10, 5, 12, 0, 0.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, 1, &out) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "shift rejects nonexistent 1582 gap date");
        base = make_value(1, 1, 1, 0, 0, 0.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, -1, &out) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "shift rejects below year 1");
        base = make_value(9999, 12, 31, 23, 0, 0.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, 1, &out) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "shift rejects above year 9999");
        base = make_value(2025, 8, 1, 24, 0, 0.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, 1, &out) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "shift rejects hour 24");
        base = make_value(2025, 8, 1, 12, 60, 0.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, 1, &out) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "shift rejects minute 60");
        base = make_value(2025, 8, 1, 12, 0, 61.0);
        check(libliui_ui_civil_datetime_shift_hours(&base, 1, &out) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "shift rejects second 61");
        base = make_value(2025, 8, 1, 12, 0, 0.0);
        out.struct_size = 4;
        check(libliui_ui_civil_datetime_shift_hours(&base, 1, &out) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "shift rejects short output struct_size");
    }

    {
        libliui_ui_civil_datetime now = {0};
        now.struct_size = (uint32_t)sizeof(now);
        check(libliui_ui_civil_datetime_current_local(&now) ==
                      LIBLIUI_RESULT_OK &&
                  now.year >= 2000 && now.month >= 1 && now.month <= 12 &&
                  now.day >= 1 && now.day <= 31 && now.hour < 24 &&
                  now.minute < 60 && now.second >= 0.0 &&
                  now.second < 61.0,
              "current local civil time");
        now.struct_size = 4;
        check(libliui_ui_civil_datetime_current_local(&now) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "current local rejects short struct_size");
        check(libliui_ui_civil_datetime_current_local(NULL) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "current local rejects null output");
    }

    return failures == 0 ? 0 : 1;
}
