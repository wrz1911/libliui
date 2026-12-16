#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/calendar.h"
#include "libliui/ui/calendar_grid.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct SolarDateTime {
    std::int32_t year = 0;
    std::uint32_t month = 1;
    std::uint32_t day = 1;
    std::uint32_t hour = 0;
    std::uint32_t minute = 0;
    std::uint32_t second = 0;
};

struct LunarDate {
    std::int32_t year = 0;
    std::uint32_t month = 1;
    std::uint32_t day = 1;
    bool leap = false;
    std::string month_name;
    std::string day_name;
};

struct BaziPillar {
    std::string label;
    std::string ganzhi;
    std::string stem;
    std::string branch;
};

struct BaziChart {
    std::uint32_t pillar_count = 0;
    bool has_ke = false;
    std::array<BaziPillar, 5> pillars;
    std::string lunar_text;
    std::string solar_text;
    std::string ke_pillar;
    std::array<std::string, 12> year_month_candidates;
    std::array<std::string, 12> day_hour_candidates;
    std::array<std::string, 12> hour_ke_candidates;
};

struct AlmanacCardSize {
    float width = 0.0f;
    float height = 0.0f;
};

struct AlmanacDay {
    SolarDateTime datetime;
    std::string solar_text;
    std::string lunar_text;
    std::string weekday;
    std::string year_ganzhi;
    std::string month_ganzhi;
    std::string day_ganzhi;
    std::string hour_ganzhi;
    std::string zodiac;
    std::string day_zodiac;
    std::string constellation;
    std::string solar_term;
    bool solar_term_day = false;
    std::string lunar_festival;
    std::string solar_festival;
    std::string dog_day;
    std::string nine_day;
    std::string duty;
    std::string twelve_star;
    std::string ecliptic;
    std::string nine_star;
    std::string nine_star_color;
    std::string nine_star_element;
    std::string jupiter_direction;
    std::string fetus;
    std::string six_star;
    std::string twenty_eight_star;
    std::string phase;
    std::string minor_ren;
    std::string clash;
    std::string pengzu;
    std::vector<std::string> good_gods;
    std::vector<std::string> bad_gods;
    std::vector<std::string> recommends;
    std::vector<std::string> avoids;
    bool lists_truncated = false;
};

enum class ExtraKind : std::uint32_t {
    bagua = LIBLIUI_UI_CALENDAR_EXTRA_BAGUA,
    nine_palace = LIBLIUI_UI_CALENDAR_EXTRA_NINE_PALACE,
};

struct ExtraRequest {
    ExtraKind kind = ExtraKind::bagua;
    SolarDateTime datetime;
    bool include_ke = false;
};

struct ExtraResult {
    ExtraKind kind = ExtraKind::bagua;
    std::string title;
    std::string detail;
};

struct ExtraProvider {
    void *userdata = nullptr;
    libliui_ui_calendar_extra_fn compute = nullptr;
};

namespace detail {
inline libliui_ui_calendar_datetime
make_calendar_datetime(const SolarDateTime &datetime) {
    libliui_ui_calendar_datetime public_datetime{};
    public_datetime.struct_size = sizeof(public_datetime);
    public_datetime.year = datetime.year;
    public_datetime.month = datetime.month;
    public_datetime.day = datetime.day;
    public_datetime.hour = datetime.hour;
    public_datetime.minute = datetime.minute;
    public_datetime.second = datetime.second;
    return public_datetime;
}

inline AlmanacDay almanac_from_public(
    const libliui_ui_calendar_almanac_day &public_almanac) {
    AlmanacDay day;
    day.datetime = SolarDateTime{
        .year = public_almanac.datetime.year,
        .month = public_almanac.datetime.month,
        .day = public_almanac.datetime.day,
        .hour = public_almanac.datetime.hour,
        .minute = public_almanac.datetime.minute,
        .second = public_almanac.datetime.second,
    };
    day.solar_text = public_almanac.solar_text;
    day.lunar_text = public_almanac.lunar_text;
    day.weekday = public_almanac.weekday;
    day.year_ganzhi = public_almanac.year_ganzhi;
    day.month_ganzhi = public_almanac.month_ganzhi;
    day.day_ganzhi = public_almanac.day_ganzhi;
    day.hour_ganzhi = public_almanac.hour_ganzhi;
    day.zodiac = public_almanac.zodiac;
    day.day_zodiac = public_almanac.day_zodiac;
    day.constellation = public_almanac.constellation;
    day.solar_term = public_almanac.solar_term;
    day.solar_term_day = public_almanac.solar_term_day;
    day.lunar_festival = public_almanac.lunar_festival;
    day.solar_festival = public_almanac.solar_festival;
    day.dog_day = public_almanac.dog_day;
    day.nine_day = public_almanac.nine_day;
    day.duty = public_almanac.duty;
    day.twelve_star = public_almanac.twelve_star;
    day.ecliptic = public_almanac.ecliptic;
    day.nine_star = public_almanac.nine_star;
    day.nine_star_color = public_almanac.nine_star_color;
    day.nine_star_element = public_almanac.nine_star_element;
    day.jupiter_direction = public_almanac.jupiter_direction;
    day.fetus = public_almanac.fetus;
    day.six_star = public_almanac.six_star;
    day.twenty_eight_star = public_almanac.twenty_eight_star;
    day.phase = public_almanac.phase;
    day.minor_ren = public_almanac.minor_ren;
    day.clash = public_almanac.clash;
    day.pengzu = public_almanac.pengzu;
    for (std::uint32_t i = 0; i < public_almanac.good_god_count; ++i) {
        day.good_gods.emplace_back(public_almanac.good_gods[i]);
    }
    for (std::uint32_t i = 0; i < public_almanac.bad_god_count; ++i) {
        day.bad_gods.emplace_back(public_almanac.bad_gods[i]);
    }
    for (std::uint32_t i = 0; i < public_almanac.recommend_count; ++i) {
        day.recommends.emplace_back(public_almanac.recommends[i]);
    }
    for (std::uint32_t i = 0; i < public_almanac.avoid_count; ++i) {
        day.avoids.emplace_back(public_almanac.avoids[i]);
    }
    day.lists_truncated = public_almanac.lists_truncated;
    return day;
}

struct AlmanacSearchState {
    const std::function<void(const AlmanacDay &)> *callback = nullptr;
};

inline void LIBLIUI_CALL almanac_search_bridge(
    void *userdata, const libliui_ui_calendar_almanac_day *almanac) {
    auto *state = static_cast<AlmanacSearchState *>(userdata);
    if (state == nullptr || state->callback == nullptr ||
        almanac == nullptr) {
        return;
    }
    (*state->callback)(almanac_from_public(*almanac));
}
} // namespace detail

inline std::expected<LunarDate, Error>
solar_to_lunar(const SolarDateTime &datetime) {
    const libliui_ui_calendar_datetime public_datetime =
        detail::make_calendar_datetime(datetime);
    libliui_ui_calendar_lunar lunar{};
    lunar.struct_size = sizeof(lunar);
    const libliui_result result = libliui_ui_calendar_solar_to_lunar(
        &public_datetime, &lunar);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return LunarDate{.year = lunar.year,
                     .month = lunar.month,
                     .day = lunar.day,
                     .leap = lunar.leap,
                     .month_name = lunar.month_name,
                     .day_name = lunar.day_name};
}

inline std::expected<SolarDateTime, Error>
lunar_to_solar(const LunarDate &lunar) {
    libliui_ui_calendar_lunar public_lunar{};
    public_lunar.struct_size = sizeof(public_lunar);
    public_lunar.year = lunar.year;
    public_lunar.month = lunar.month;
    public_lunar.day = lunar.day;
    public_lunar.leap = lunar.leap;
    libliui_ui_calendar_datetime datetime{};
    datetime.struct_size = sizeof(datetime);
    const libliui_result result =
        libliui_ui_calendar_lunar_to_solar(&public_lunar, &datetime);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return SolarDateTime{.year = datetime.year,
                         .month = datetime.month,
                         .day = datetime.day,
                         .hour = datetime.hour,
                         .minute = datetime.minute,
                         .second = datetime.second};
}

inline std::expected<std::vector<CalendarCell>, Error>
month_cells(std::int32_t year, std::uint32_t month,
            std::uint32_t week_start = 0) {
    std::array<libliui_ui_calendar_cell, 42> public_cells{};
    for (auto &cell : public_cells) {
        cell.struct_size = sizeof(cell);
    }
    std::uint32_t count = 0;
    const libliui_result result = libliui_ui_calendar_month_cells(
        year, month, week_start, public_cells.data(),
        static_cast<std::uint32_t>(public_cells.size()), &count);
    if (result != LIBLIUI_RESULT_OK || count > public_cells.size()) {
        return std::unexpected(
            result == LIBLIUI_RESULT_OK
                ? make_error(LIBLIUI_RESULT_INVALID_STATE)
                : make_error(result));
    }
    std::vector<CalendarCell> cells;
    cells.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const libliui_ui_calendar_cell &cell = public_cells[i];
        cells.push_back(CalendarCell{
            .flags = static_cast<CalendarCellFlag>(cell.flags),
            .year = cell.year,
            .month = cell.month,
            .day = cell.day,
            .primary = cell.primary,
            .secondary = cell.secondary});
    }
    return cells;
}

inline std::expected<std::vector<CalendarCell>, Error>
lunar_month_cells(std::int32_t year, std::uint32_t month, bool leap,
                  std::uint32_t week_start = 0) {
    std::array<libliui_ui_calendar_cell, 42> public_cells{};
    for (auto &cell : public_cells) {
        cell.struct_size = sizeof(cell);
    }
    std::uint32_t count = 0;
    const libliui_result result =
        libliui_ui_calendar_lunar_month_cells(
            year, month, leap, week_start, public_cells.data(),
            static_cast<std::uint32_t>(public_cells.size()), &count);
    if (result != LIBLIUI_RESULT_OK || count > public_cells.size()) {
        return std::unexpected(
            result == LIBLIUI_RESULT_OK
                ? make_error(LIBLIUI_RESULT_INVALID_STATE)
                : make_error(result));
    }
    std::vector<CalendarCell> cells;
    cells.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const libliui_ui_calendar_cell &cell = public_cells[i];
        cells.push_back(CalendarCell{
            .flags = static_cast<CalendarCellFlag>(cell.flags),
            .year = cell.year,
            .month = cell.month,
            .day = cell.day,
            .primary = cell.primary,
            .secondary = cell.secondary});
    }
    return cells;
}

inline std::expected<BaziChart, Error>
bazi(const SolarDateTime &datetime, bool include_ke) {
    const libliui_ui_calendar_datetime public_datetime =
        detail::make_calendar_datetime(datetime);
    libliui_ui_calendar_bazi_chart public_bazi{};
    public_bazi.struct_size = sizeof(public_bazi);
    const libliui_result result = libliui_ui_calendar_bazi(
        &public_datetime, include_ke, &public_bazi);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    BaziChart chart;
    chart.pillar_count = public_bazi.pillar_count;
    chart.has_ke = public_bazi.has_ke;
    for (std::uint32_t i = 0; i < 5; ++i) {
        const libliui_ui_calendar_pillar &pillar = public_bazi.pillars[i];
        chart.pillars[i] = BaziPillar{.label = pillar.label,
                                      .ganzhi = pillar.ganzhi,
                                      .stem = pillar.stem,
                                      .branch = pillar.branch};
    }
    chart.lunar_text = public_bazi.lunar_text;
    chart.solar_text = public_bazi.solar_text;
    chart.ke_pillar = public_bazi.ke_pillar;
    for (std::size_t i = 0; i < 12; ++i) {
        chart.year_month_candidates[i] =
            public_bazi.year_month_candidates[i];
        chart.day_hour_candidates[i] =
            public_bazi.day_hour_candidates[i];
        chart.hour_ke_candidates[i] =
            public_bazi.hour_ke_candidates[i];
    }
    return chart;
}

inline std::expected<AlmanacDay, Error>
almanac(const SolarDateTime &datetime) {
    const libliui_ui_calendar_datetime public_datetime =
        detail::make_calendar_datetime(datetime);
    libliui_ui_calendar_almanac_day public_almanac{};
    public_almanac.struct_size = sizeof(public_almanac);
    const libliui_result result = libliui_ui_calendar_almanac(
        &public_datetime, &public_almanac);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    AlmanacDay day;
    day.datetime = datetime;
    day.solar_text = public_almanac.solar_text;
    day.lunar_text = public_almanac.lunar_text;
    day.weekday = public_almanac.weekday;
    day.year_ganzhi = public_almanac.year_ganzhi;
    day.month_ganzhi = public_almanac.month_ganzhi;
    day.day_ganzhi = public_almanac.day_ganzhi;
    day.hour_ganzhi = public_almanac.hour_ganzhi;
    day.zodiac = public_almanac.zodiac;
    day.day_zodiac = public_almanac.day_zodiac;
    day.constellation = public_almanac.constellation;
    day.solar_term = public_almanac.solar_term;
    day.solar_term_day = public_almanac.solar_term_day;
    day.lunar_festival = public_almanac.lunar_festival;
    day.solar_festival = public_almanac.solar_festival;
    day.dog_day = public_almanac.dog_day;
    day.nine_day = public_almanac.nine_day;
    day.duty = public_almanac.duty;
    day.twelve_star = public_almanac.twelve_star;
    day.ecliptic = public_almanac.ecliptic;
    day.nine_star = public_almanac.nine_star;
    day.nine_star_color = public_almanac.nine_star_color;
    day.nine_star_element = public_almanac.nine_star_element;
    day.jupiter_direction = public_almanac.jupiter_direction;
    day.fetus = public_almanac.fetus;
    day.six_star = public_almanac.six_star;
    day.twenty_eight_star = public_almanac.twenty_eight_star;
    day.phase = public_almanac.phase;
    day.minor_ren = public_almanac.minor_ren;
    day.clash = public_almanac.clash;
    day.pengzu = public_almanac.pengzu;
    for (std::uint32_t i = 0; i < public_almanac.good_god_count; ++i) {
        day.good_gods.emplace_back(public_almanac.good_gods[i]);
    }
    for (std::uint32_t i = 0; i < public_almanac.bad_god_count; ++i) {
        day.bad_gods.emplace_back(public_almanac.bad_gods[i]);
    }
    for (std::uint32_t i = 0; i < public_almanac.recommend_count; ++i) {
        day.recommends.emplace_back(public_almanac.recommends[i]);
    }
    for (std::uint32_t i = 0; i < public_almanac.avoid_count; ++i) {
        day.avoids.emplace_back(public_almanac.avoids[i]);
    }
    day.lists_truncated = public_almanac.lists_truncated;
    return day;
}

inline std::expected<AlmanacCardSize, Error>
measure_almanac_card(const Canvas &canvas, const SolarDateTime &datetime) {
    const libliui_ui_calendar_datetime public_datetime =
        detail::make_calendar_datetime(datetime);
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_ui_calendar_almanac_measure(
        canvas.native_handle(), &public_datetime, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return AlmanacCardSize{width, height};
}

inline std::expected<void, Error>
draw_almanac_card(const Canvas &canvas, core::Rect rect,
                  const SolarDateTime &datetime) {
    const libliui_ui_calendar_datetime public_datetime =
        detail::make_calendar_datetime(datetime);
    return to_expected(libliui_ui_calendar_almanac_draw(
        canvas.native_handle(), &public_datetime,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

inline std::expected<std::string, Error>
almanac_json(const SolarDateTime &datetime) {
    const libliui_ui_calendar_datetime public_datetime =
        detail::make_calendar_datetime(datetime);
    char *json = nullptr;
    std::uint32_t length = 0;
    const libliui_result result = libliui_ui_calendar_almanac_json(
        &public_datetime, &json, &length);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_ui_calendar_almanac_json_destroy(json);
        return std::unexpected(make_error(result));
    }
    std::string text;
    if (json != nullptr && length != 0) {
        text.assign(json, length);
    }
    libliui_ui_calendar_almanac_json_destroy(json);
    return text;
}

inline std::expected<std::string, Error>
almanac_text(const SolarDateTime &datetime) {
    const libliui_ui_calendar_datetime public_datetime =
        detail::make_calendar_datetime(datetime);
    char *text = nullptr;
    std::uint32_t length = 0;
    const libliui_result result = libliui_ui_calendar_almanac_text(
        &public_datetime, &text, &length);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_ui_calendar_almanac_text_destroy(text);
        return std::unexpected(make_error(result));
    }
    std::string output;
    if (text != nullptr && length != 0) {
        output.assign(text, length);
    }
    libliui_ui_calendar_almanac_text_destroy(text);
    return output;
}

struct SearchQuery {
    SolarDateTime start;
    SolarDateTime end;
    std::string_view query;
};

inline std::expected<std::uint32_t, Error>
search_almanac(const SearchQuery &query,
               std::function<void(const AlmanacDay &)> callback) {
    if (query.query.empty() || !callback ||
        query.query.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_calendar_search_query public_query{};
    public_query.struct_size = sizeof(public_query);
    public_query.start = detail::make_calendar_datetime(query.start);
    public_query.end = detail::make_calendar_datetime(query.end);
    public_query.query = query.query.data();
    public_query.query_length =
        static_cast<std::uint32_t>(query.query.size());
    detail::AlmanacSearchState state{.callback = &callback};
    std::uint32_t matches = 0;
    const libliui_result result = libliui_ui_calendar_search(
        &public_query, &detail::almanac_search_bridge, &state, &matches);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return matches;
}

inline std::expected<ExtraResult, Error>
compute_extra(const ExtraProvider &provider, const ExtraRequest &request) {
    libliui_ui_calendar_extra_provider public_provider{};
    public_provider.struct_size = sizeof(public_provider);
    public_provider.userdata = provider.userdata;
    public_provider.compute = provider.compute;
    libliui_ui_calendar_extra_request public_request{};
    public_request.struct_size = sizeof(public_request);
    public_request.kind = static_cast<std::uint32_t>(request.kind);
    public_request.datetime =
        detail::make_calendar_datetime(request.datetime);
    public_request.include_ke = request.include_ke;
    libliui_ui_calendar_extra_result public_result{};
    public_result.struct_size = sizeof(public_result);
    const libliui_result result = libliui_ui_calendar_compute_extra(
        &public_provider, &public_request, &public_result);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return ExtraResult{
        .kind = static_cast<ExtraKind>(public_result.kind),
        .title = public_result.title,
        .detail = public_result.detail,
    };
}

} // namespace libliui::ui
