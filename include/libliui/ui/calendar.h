#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/calendar_grid.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Traditional calendar bridge backed by tyme. The module is optional and
 * targets the public UI types: month cells feed CalendarGrid and the bazi
 * pillars feed PillarStrip (four pillars, or five with include_ke).
 */
typedef struct libliui_ui_calendar_datetime {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_datetime) */
    int32_t year;
    uint32_t month;
    uint32_t day;
    uint32_t hour;
    uint32_t minute;
    uint32_t second;
} libliui_ui_calendar_datetime;

typedef struct libliui_ui_calendar_lunar {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_lunar) */
    int32_t year;
    uint32_t month; /* 1..12 */
    uint32_t day;   /* 1..30 */
    bool leap;
    char month_name[16];
    char day_name[16];
} libliui_ui_calendar_lunar;

typedef struct libliui_ui_calendar_pillar {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_pillar) */
    char label[16];       /* 年柱 / 月柱 / 日柱 / 时柱 / 刻柱 */
    char ganzhi[16];      /* 甲子 */
    char stem[8];         /* 甲 */
    char branch[8];       /* 子 */
} libliui_ui_calendar_pillar;

/*
 * Four pillars, optionally plus the fifth ke pillar. The three candidate
 * tables express the intrinsic rules:
 *   year_month_candidates: 年上取月 (五虎遁, 寅..丑 order)
 *   day_hour_candidates:   日上取时 (五鼠遁, 子..亥 order)
 *   hour_ke_candidates:    时上取刻 (12 ten-minute buckets, 0..11)
 */
typedef struct libliui_ui_calendar_bazi_chart {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_bazi_chart) */
    uint32_t pillar_count;
    bool has_ke;
    libliui_ui_calendar_pillar pillars[5];
    char lunar_text[64];
    char solar_text[64];
    char ke_pillar[16];
    char year_month_candidates[12][16];
    char day_hour_candidates[12][16];
    char hour_ke_candidates[12][16];
} libliui_ui_calendar_bazi_chart;

LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_solar_to_lunar(
    const libliui_ui_calendar_datetime *datetime,
    libliui_ui_calendar_lunar *out_lunar);

LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_lunar_to_solar(
    const libliui_ui_calendar_lunar *lunar,
    libliui_ui_calendar_datetime *out_datetime);

/*
 * Fills 42 month-grid cells (6 rows) starting from the week containing the
 * first day of the month. week_start is 0 for Sunday or 1 for Monday; cells
 * outside the month carry the IN_MONTH flag clear. secondary prefers lunar
 * festivals, solar festivals, exact solar terms, lunar month names on the
 * first day, then the lunar day name.
 */
LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_month_cells(int32_t year, uint32_t month,
                                uint32_t week_start,
                                libliui_ui_calendar_cell *out_cells,
                                uint32_t cell_capacity,
                                uint32_t *out_count);

/*
 * Fills 42 cells for a lunar month. primary is the lunar day name
 * (初一..三十) and secondary is the solar date (YYYY-MM-DD); cells outside
 * the requested lunar year/month/leap flag carry IN_MONTH clear. The month
 * must exist (leap must match a real leap month); invalid months return
 * INVALID_ARGUMENT.
 */
LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_lunar_month_cells(
    int32_t lunar_year, uint32_t lunar_month, bool leap,
    uint32_t week_start, libliui_ui_calendar_cell *out_cells,
    uint32_t cell_capacity, uint32_t *out_count);

LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_bazi(const libliui_ui_calendar_datetime *datetime,
                         bool include_ke,
                         libliui_ui_calendar_bazi_chart *out_bazi);

/*
 * Day-level almanac data for the date in datetime (time is used only for
 * hour_ganzhi). Lists are capped at their fixed capacities; lists_truncated
 * reports when a source list was longer. This is data, not a complete
 * almanac application: 建除/黄黑道/九星/胎神/宜忌/彭祖等 are exposed for
 * composition with the public UI controls.
 */
typedef struct libliui_ui_calendar_almanac_day {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_almanac_day) */
    libliui_ui_calendar_datetime datetime;
    char solar_text[64];
    char lunar_text[64];
    char weekday[16];
    char year_ganzhi[16];
    char month_ganzhi[16];
    char day_ganzhi[16];
    char hour_ganzhi[16];
    char zodiac[16];
    char day_zodiac[16];
    char constellation[16];
    char solar_term[32];
    bool solar_term_day;
    char lunar_festival[32];
    char solar_festival[32];
    char dog_day[32];
    char nine_day[32];
    char duty[16];
    char twelve_star[16];
    char ecliptic[16];
    char nine_star[16];
    char nine_star_color[16];
    char nine_star_element[16];
    char jupiter_direction[16];
    char fetus[64];
    char six_star[16];
    char twenty_eight_star[32];
    char phase[32];
    char minor_ren[16];
    char clash[64];
    char pengzu[128];
    uint32_t good_god_count;
    char good_gods[16][32];
    uint32_t bad_god_count;
    char bad_gods[16][32];
    uint32_t recommend_count;
    char recommends[32][32];
    uint32_t avoid_count;
    char avoids[32][32];
    bool lists_truncated;
} libliui_ui_calendar_almanac_day;

LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_almanac(const libliui_ui_calendar_datetime *datetime,
                            libliui_ui_calendar_almanac_day *out_almanac);

/*
 * Optional ready-made day card built from the almanac data above and the
 * public UI label/canvas controls. It is a composition aid, not a separate
 * calendar application; callers may instead render the data themselves.
 */
LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_almanac_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_calendar_datetime *datetime,
    float *out_width,
    float *out_height);

LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_almanac_draw(
    const libliui_ui_canvas *canvas,
    const libliui_ui_calendar_datetime *datetime,
    libliui_rect rect);

/*
 * Serialize one day's almanac as UTF-8 JSON. out_json is allocated by the
 * module and must be released with libliui_ui_calendar_almanac_json_destroy.
 * Field names are stable ASCII keys (solar, lunar, weekday, pillars, lists,
 * lists_truncated); no locale or printing layer is implied.
 */
LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_almanac_json(
    const libliui_ui_calendar_datetime *datetime,
    char **out_json, uint32_t *out_length);

LIBLIUI_UI_CALENDAR_API void
libliui_ui_calendar_almanac_json_destroy(char *json);

/*
 * Serialize one day's almanac as printable UTF-8 text with Chinese labels.
 * out_text is allocated by the module and must be released with
 * libliui_ui_calendar_almanac_text_destroy.
 */
LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_almanac_text(
    const libliui_ui_calendar_datetime *datetime,
    char **out_text, uint32_t *out_length);

LIBLIUI_UI_CALENDAR_API void
libliui_ui_calendar_almanac_text_destroy(char *text);

/*
 * Search inclusive [start, end] calendar dates at 00:00:00. query is a
 * non-empty UTF-8 substring matched ASCII-case-insensitively against the
 * almanac's calendar fields, stars, gods and recommend/avoid lists. The
 * callback receives a borrowed almanac valid for the callback duration;
 * out_matches may be NULL and is otherwise set to the number of callbacks.
 * Ranges wider than 36600 days are rejected.
 */
typedef struct libliui_ui_calendar_search_query {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_search_query) */
    libliui_ui_calendar_datetime start;
    libliui_ui_calendar_datetime end;
    const char *query;
    uint32_t query_length;
} libliui_ui_calendar_search_query;

typedef void (LIBLIUI_CALL *libliui_ui_calendar_search_fn)(
    void *userdata, const libliui_ui_calendar_almanac_day *almanac);

LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_search(
    const libliui_ui_calendar_search_query *query,
    libliui_ui_calendar_search_fn callback, void *userdata,
    uint32_t *out_matches);

/*
 * Reserved extension hook for traditional calculations that are not part of
 * the core calendar bridge (for example 九宫/八卦). A provider is supplied by
 * the caller; when no provider is present, compute_extra returns UNSUPPORTED.
 * The module does not define a built-in bagua algorithm yet.
 */
typedef enum libliui_ui_calendar_extra_kind {
    LIBLIUI_UI_CALENDAR_EXTRA_BAGUA = 0,
    LIBLIUI_UI_CALENDAR_EXTRA_NINE_PALACE = 1
} libliui_ui_calendar_extra_kind;

typedef struct libliui_ui_calendar_extra_request {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_extra_request) */
    uint32_t kind;        /* libliui_ui_calendar_extra_kind */
    libliui_ui_calendar_datetime datetime;
    bool include_ke;
} libliui_ui_calendar_extra_request;

typedef struct libliui_ui_calendar_extra_result {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_extra_result) */
    uint32_t kind;
    char title[64];
    char detail[256];
} libliui_ui_calendar_extra_result;

typedef libliui_result (*libliui_ui_calendar_extra_fn)(
    void *userdata,
    const libliui_ui_calendar_extra_request *request,
    libliui_ui_calendar_extra_result *result);

typedef struct libliui_ui_calendar_extra_provider {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_extra_provider) */
    void *userdata;
    libliui_ui_calendar_extra_fn compute;
} libliui_ui_calendar_extra_provider;

LIBLIUI_UI_CALENDAR_API libliui_result
libliui_ui_calendar_compute_extra(
    const libliui_ui_calendar_extra_provider *provider,
    const libliui_ui_calendar_extra_request *request,
    libliui_ui_calendar_extra_result *result);

#ifdef __cplusplus
}
#endif
