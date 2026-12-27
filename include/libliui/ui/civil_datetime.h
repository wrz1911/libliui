#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Civil (mixed Julian/Gregorian) date/time utilities. Independent of any
 * calendar backend, locale or time zone: 1582-10-15 and later use the
 * Gregorian calendar, earlier dates use the Julian calendar, and
 * 1582-10-05..1582-10-14 do not exist. Seconds may carry a fraction; this
 * module performs calendar arithmetic only and never converts time scales
 * (UTC/UT1/TT/TDB, leap seconds or Delta T are caller concerns).
 *
 * Parsing validates syntax only, formatting echoes the fields as given;
 * shift_hours validates the input and the supported year range 1..9999.
 */
typedef struct libliui_ui_civil_datetime {
    uint32_t struct_size; /* sizeof(libliui_ui_civil_datetime) */
    int32_t year;
    uint32_t month;
    uint32_t day;
    uint32_t hour;
    uint32_t minute;
    double second;
} libliui_ui_civil_datetime;

/*
 * Parse ASCII "YYYY-MM-DDTHH:MM:SS" or "YYYY-MM-DD HH:MM:SS". The separator
 * accepts 'T', 't' or a space; the second field may have a fractional part
 * after '.'. The whole text must be consumed, and out is reset to
 * struct_size = sizeof(libliui_ui_civil_datetime). Fields are not range
 * checked (for example month 13 parses), so callers validate the value
 * before converting it to a time scale.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_civil_datetime_parse(const char *text, uint32_t length,
                                libliui_ui_civil_datetime *out);

/*
 * Format as "YYYY-MM-DD HH:MM:SS"; seconds with a fractional part use three
 * fractional digits. No field validation is applied.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_civil_datetime_format(const libliui_ui_civil_datetime *value,
                                 char **out_utf8, uint32_t *out_length);

/* Format as "YYYY-MM-DD"; fields are echoed without validation. */
LIBLIUI_UI_API libliui_result
libliui_ui_civil_datetime_format_date(const libliui_ui_civil_datetime *value,
                                      char **out_utf8,
                                      uint32_t *out_length);

/*
 * Add whole hours to a civil date/time (calendar arithmetic only).
 * 1582-10-04 + 24 h = 1582-10-15 and 1582-10-15 - 24 h = 1582-10-04.
 * The input must be a real date in the mixed calendar with hour 0..23,
 * minute 0..59 and finite second 0..60; results crossing years 1..9999 fail
 * with LIBLIUI_RESULT_INVALID_ARGUMENT.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_civil_datetime_shift_hours(
    const libliui_ui_civil_datetime *value, int32_t hours,
    libliui_ui_civil_datetime *out);

/*
 * Current local civil date/time from the system's local time zone (C
 * library localtime_r; the calendar is the host's Gregorian calendar).
 */
LIBLIUI_UI_API libliui_result
libliui_ui_civil_datetime_current_local(libliui_ui_civil_datetime *out);

/*
 * Release a string returned by the format functions above. Accepts NULL.
 */
LIBLIUI_UI_API void
libliui_ui_civil_datetime_text_destroy(char *text);

#ifdef __cplusplus
}
#endif
