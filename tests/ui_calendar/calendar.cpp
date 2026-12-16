#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "libliui/ui/calendar.hpp"

namespace {

int failures = 0;

void expect(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

struct ExtraState {
    bool called = false;
    std::uint32_t kind = 0;
    int year = 0;
};

libliui_result fake_extra(
    void *userdata, const libliui_ui_calendar_extra_request *request,
    libliui_ui_calendar_extra_result *result) {
    auto *state = static_cast<ExtraState *>(userdata);
    state->called = true;
    state->kind = request->kind;
    state->year = request->datetime.year;
    std::snprintf(result->title, sizeof(result->title), "九宫");
    std::snprintf(result->detail, sizeof(result->detail), "预留接口测试");
    return LIBLIUI_RESULT_OK;
}

} // namespace

int main() {
    using namespace libliui::ui;

    const SolarDateTime spring_day{
        .year = 1986, .month = 5, .day = 29,
        .hour = 12, .minute = 0, .second = 0};
    const auto lunar = solar_to_lunar(spring_day);
    expect(lunar.has_value(), "solar to lunar succeeds");
    if (lunar) {
        expect(lunar->year == 1986, "lunar year");
        expect(lunar->month == 4, "lunar month");
        expect(lunar->day == 21, "lunar day");
        expect(!lunar->leap, "lunar not leap");
        expect(lunar->month_name == "四月", "lunar month name");
        expect(lunar->day_name == "廿一", "lunar day name");
    }

    const auto solar = lunar_to_solar(
        LunarDate{.year = 1986, .month = 4, .day = 21, .leap = false});
    expect(solar.has_value(), "lunar to solar succeeds");
    if (solar) {
        expect(solar->year == 1986 && solar->month == 5 &&
                   solar->day == 29,
               "lunar to solar date");
    }

    const auto cells_sunday = month_cells(2024, 2, 0);
    expect(cells_sunday.has_value() && cells_sunday->size() == 42,
           "month cells count");
    if (cells_sunday) {
        expect((*cells_sunday)[0].year == 2024 &&
                   (*cells_sunday)[0].month == 1 &&
                   (*cells_sunday)[0].day == 28,
               "sunday-start leading date");
        expect((static_cast<std::uint32_t>((*cells_sunday)[0].flags) &
                static_cast<std::uint32_t>(
                    CalendarCellFlag::in_month)) == 0,
               "leading cell out of month");
        for (const auto &cell : *cells_sunday) {
            if (cell.year == 2024 && cell.month == 2 && cell.day == 4) {
                expect(cell.secondary == "立春", "exact solar term label");
            }
            if (cell.year == 2024 && cell.month == 2 && cell.day == 10) {
                expect(cell.secondary == "春节", "lunar festival label");
            }
            if (cell.year == 2024 && cell.month == 2 && cell.day == 24) {
                expect(cell.secondary == "元宵节", "lunar festival label 2");
            }
        }
    }
    const auto cells_monday = month_cells(2024, 2, 1);
    expect(cells_monday.has_value() && cells_monday->size() == 42,
           "monday-start month cells count");
    if (cells_monday) {
        expect((*cells_monday)[0].year == 2024 &&
                   (*cells_monday)[0].month == 1 &&
                   (*cells_monday)[0].day == 29,
               "monday-start leading date");
    }

    const auto lunar_cells = lunar_month_cells(2024, 1, false, 0);
    expect(lunar_cells.has_value() && lunar_cells->size() == 42,
           "lunar month cells count");
    if (lunar_cells) {
        expect((*lunar_cells)[6].primary == "初一" &&
                   (*lunar_cells)[6].secondary == "2024-02-10" &&
                   (*lunar_cells)[6].year == 2024 &&
                   (*lunar_cells)[6].month == 2 &&
                   (*lunar_cells)[6].day == 10,
               "lunar month first day cell");
        expect((static_cast<std::uint32_t>((*lunar_cells)[6].flags) &
                static_cast<std::uint32_t>(
                    CalendarCellFlag::in_month)) != 0,
               "lunar month first day in month");
        expect((*lunar_cells)[34].primary == "廿九" &&
                   (*lunar_cells)[34].secondary == "2024-03-09",
               "lunar month last day cell");
        expect((*lunar_cells)[35].primary == "初一" &&
                   (*lunar_cells)[35].secondary == "2024-03-10" &&
                   (static_cast<std::uint32_t>((*lunar_cells)[35].flags) &
                    static_cast<std::uint32_t>(
                        CalendarCellFlag::in_month)) == 0,
               "lunar month trailing cell");
    }
    const auto lunar_cells_monday = lunar_month_cells(2024, 1, false, 1);
    expect(lunar_cells_monday.has_value() &&
               lunar_cells_monday->size() == 42,
           "lunar month monday cells count");
    if (lunar_cells_monday) {
        expect((*lunar_cells_monday)[5].primary == "初一" &&
                   (*lunar_cells_monday)[5].secondary == "2024-02-10",
               "lunar month monday first day cell");
    }
    const auto leap_cells = lunar_month_cells(2023, 2, true, 0);
    expect(leap_cells.has_value() && leap_cells->size() == 42,
           "lunar leap month cells");
    if (leap_cells) {
        bool found_leap_first = false;
        for (const auto &cell : *leap_cells) {
            if (cell.year == 2023 && cell.month == 3 && cell.day == 22) {
                found_leap_first =
                    cell.primary == "初一" &&
                    cell.secondary == "2023-03-22";
            }
        }
        expect(found_leap_first, "lunar leap month first day");
    }
    expect(!lunar_month_cells(2024, 1, true, 0).has_value(),
           "invalid lunar leap month rejected");

    const auto chart = bazi(spring_day, true);
    expect(chart.has_value(), "bazi succeeds");
    if (chart) {
        expect(chart->pillar_count == 5, "five pillars");
        expect(chart->has_ke, "has ke pillar");
        expect(chart->pillars[0].ganzhi == "丙寅", "year pillar");
        expect(chart->pillars[1].ganzhi == "癸巳", "month pillar");
        expect(chart->pillars[2].ganzhi == "癸酉", "day pillar");
        expect(chart->pillars[3].ganzhi == "戊午", "hour pillar");
        expect(chart->pillars[4].ganzhi == "戊午", "ke pillar");
        expect(chart->pillars[4].label == "刻柱", "ke label");
        expect(chart->ke_pillar == "戊午", "ke field");
        expect(chart->year_month_candidates[0] == "庚寅",
               "year-on-month first candidate");
        expect(chart->year_month_candidates[11] == "辛丑",
               "year-on-month last candidate");
        expect(chart->day_hour_candidates[0] == "壬子",
               "day-on-hour first candidate");
        expect(chart->day_hour_candidates[11] == "癸亥",
               "day-on-hour last candidate");
        expect(chart->hour_ke_candidates[0] == "壬子",
               "hour-on-ke first candidate");
        expect(chart->hour_ke_candidates[6] == "戊午",
               "hour-on-ke actual bucket");
        expect(chart->lunar_text == "四月廿一", "bazi lunar text");
    }

    const auto four = bazi(spring_day, false);
    expect(four.has_value() && four->pillar_count == 4 &&
               !four->has_ke,
           "four pillars without ke");

    const auto midnight = bazi(
        SolarDateTime{.year = 2024, .month = 2, .day = 10,
                      .hour = 0, .minute = 0, .second = 0},
        true);
    expect(midnight.has_value(), "midnight bazi succeeds");
    if (midnight) {
        expect(midnight->pillars[0].ganzhi == "甲辰",
               "2024 year pillar");
        expect(midnight->pillars[1].ganzhi == "丙寅",
               "2024 month pillar");
        expect(midnight->pillars[2].ganzhi == "甲辰",
               "2024 day pillar");
        expect(midnight->pillars[3].ganzhi == "甲子",
               "2024 hour pillar");
        expect(midnight->pillars[4].ganzhi == "庚午",
               "2024 ke pillar");
    }

    const auto almanac_day = almanac(
        SolarDateTime{.year = 2024, .month = 2, .day = 10,
                      .hour = 0, .minute = 0, .second = 0});
    expect(almanac_day.has_value(), "almanac succeeds");
    if (almanac_day) {
        expect(almanac_day->lunar_text == "正月初一", "almanac lunar");
        expect(almanac_day->weekday == "星期六", "almanac weekday");
        expect(almanac_day->year_ganzhi == "甲辰", "almanac year");
        expect(almanac_day->month_ganzhi == "丙寅", "almanac month");
        expect(almanac_day->day_ganzhi == "甲辰", "almanac day");
        expect(almanac_day->hour_ganzhi == "甲子", "almanac hour");
        expect(almanac_day->zodiac == "龙", "almanac zodiac");
        expect(almanac_day->day_zodiac == "龙", "almanac day zodiac");
        expect(almanac_day->solar_term == "立春", "almanac term");
        expect(!almanac_day->solar_term_day, "almanac term day flag");
        expect(almanac_day->lunar_festival == "春节",
               "almanac lunar festival");
        expect(almanac_day->duty == "满", "almanac duty");
        expect(almanac_day->twelve_star == "金匮",
               "almanac twelve star");
        expect(almanac_day->ecliptic == "黄道", "almanac ecliptic");
        expect(almanac_day->nine_star == "五", "almanac nine star");
        expect(!almanac_day->nine_star_color.empty(),
               "almanac nine star color");
        expect(!almanac_day->nine_star_element.empty(),
               "almanac nine star element");
        expect(!almanac_day->jupiter_direction.empty(),
               "almanac jupiter direction");
        expect(!almanac_day->fetus.empty(), "almanac fetus");
        expect(almanac_day->six_star == "先胜", "almanac six star");
        expect(!almanac_day->twenty_eight_star.empty(),
               "almanac twenty eight star");
        expect(almanac_day->phase == "新月", "almanac phase");
        expect(almanac_day->minor_ren == "大安", "almanac minor ren");
        expect(almanac_day->clash == "冲狗煞南", "almanac clash");
        expect(almanac_day->pengzu ==
                   "甲不开仓财物耗散 辰不哭泣必主重丧",
               "almanac pengzu");
        expect(!almanac_day->good_gods.empty(), "almanac good gods");
        expect(!almanac_day->bad_gods.empty(), "almanac bad gods");
        expect(!almanac_day->recommends.empty(), "almanac recommends");
        expect(!almanac_day->avoids.empty(), "almanac avoids");
    }
    const auto json = almanac_json(
        SolarDateTime{.year = 2024, .month = 2, .day = 10,
                      .hour = 0, .minute = 0, .second = 0});
    expect(json.has_value(), "almanac json succeeds");
    if (json) {
        expect(json->starts_with("{\"datetime\":{\"year\":2024,"),
               "almanac json datetime");
        expect(json->find("\"lunar\":\"正月初一\"") != std::string::npos,
               "almanac json lunar");
        expect(json->find("\"solar_term\":\"立春\"") !=
                   std::string::npos,
               "almanac json solar term");
        expect(json->find("\"solar_term_day\":false") !=
                   std::string::npos,
               "almanac json bool");
        expect(json->find("\"recommends\":[") != std::string::npos,
               "almanac json recommends array");
        expect(json->find("\"lists_truncated\":") != std::string::npos,
               "almanac json truncation flag");
    }
    libliui_ui_calendar_datetime raw_datetime{};
    raw_datetime.struct_size = sizeof(raw_datetime);
    raw_datetime.year = 2024;
    raw_datetime.month = 2;
    raw_datetime.day = 10;
    char *raw_json = nullptr;
    std::uint32_t raw_length = 0;
    expect(libliui_ui_calendar_almanac_json(
               &raw_datetime, &raw_json, &raw_length) ==
               LIBLIUI_RESULT_OK &&
               raw_json != nullptr && raw_length > 0,
           "almanac json C ABI");
    libliui_ui_calendar_almanac_json_destroy(raw_json);

    const auto text = almanac_text(
        SolarDateTime{.year = 2024, .month = 2, .day = 10,
                      .hour = 0, .minute = 0, .second = 0});
    expect(text.has_value(), "almanac text succeeds");
    if (text) {
        expect(text->starts_with(
                   "公历：2024-02-10 00:00:00 星期六\n"),
               "almanac text solar");
        expect(text->find("农历：正月初一\n") != std::string::npos,
               "almanac text lunar");
        expect(text->find("四柱：") != std::string::npos &&
                   text->find("年柱 甲辰") != std::string::npos,
               "almanac text pillars");
        expect(text->find("宜：") != std::string::npos &&
                   text->find("忌：") != std::string::npos,
               "almanac text recommend/avoid");
        expect(text->find("彭祖百忌：") != std::string::npos,
               "almanac text pengzu");
    }
    char *raw_text = nullptr;
    std::uint32_t raw_text_length = 0;
    expect(libliui_ui_calendar_almanac_text(
               &raw_datetime, &raw_text, &raw_text_length) ==
               LIBLIUI_RESULT_OK &&
               raw_text != nullptr && raw_text_length > 0,
           "almanac text C ABI");
    libliui_ui_calendar_almanac_text_destroy(raw_text);

    std::vector<AlmanacDay> matches;
    const auto searched = search_almanac(
        SearchQuery{.start = SolarDateTime{.year = 2024, .month = 2, .day = 1},
                    .end = SolarDateTime{.year = 2024, .month = 2, .day = 15},
                    .query = "春节"},
        [&](const AlmanacDay &day) { matches.push_back(day); });
    expect(searched.has_value() && *searched == 1, "almanac search count");
    if (matches.size() == 1) {
        expect(matches[0].solar_text.starts_with("2024-02-10") &&
                   matches[0].lunar_festival == "春节",
               "almanac search match");
    }
    expect(!search_almanac(
                SearchQuery{
                    .start = SolarDateTime{.year = 2024, .month = 2, .day = 10},
                    .end = SolarDateTime{.year = 2024, .month = 2, .day = 1},
                    .query = "春节"},
                [](const AlmanacDay &) {})
                .has_value(),
           "almanac search reversed range");
    expect(!search_almanac(
                SearchQuery{
                    .start = SolarDateTime{.year = 2024, .month = 2, .day = 1},
                    .end = SolarDateTime{.year = 2024, .month = 2, .day = 2},
                    .query = ""},
                [](const AlmanacDay &) {})
                .has_value(),
           "almanac search empty query");

    libliui_ui_calendar_search_query raw_search{};
    raw_search.struct_size = sizeof(raw_search);
    raw_search.start.struct_size = sizeof(raw_search.start);
    raw_search.start.year = 2024;
    raw_search.start.month = 2;
    raw_search.start.day = 1;
    raw_search.end.struct_size = sizeof(raw_search.end);
    raw_search.end.year = 2024;
    raw_search.end.month = 2;
    raw_search.end.day = 15;
    raw_search.query = "2024-02-10";
    raw_search.query_length = 10;
    std::uint32_t raw_matches = 0;
    int raw_callbacks = 0;
    expect(libliui_ui_calendar_search(
               &raw_search,
               [](void *userdata,
                  const libliui_ui_calendar_almanac_day *almanac) {
                   if (almanac != nullptr &&
                       std::string_view(almanac->solar_text)
                               .starts_with("2024-02-10")) {
                       ++*static_cast<int *>(userdata);
                   }
               },
               &raw_callbacks, &raw_matches) == LIBLIUI_RESULT_OK &&
               raw_matches == 1 && raw_callbacks == 1,
           "almanac search C ABI");

    expect(!month_cells(2024, 13, 0).has_value(),
           "invalid month rejected");
    expect(!solar_to_lunar(
                SolarDateTime{.year = 2024, .month = 2, .day = 30})
                .has_value(),
           "invalid solar day rejected");
    expect(!bazi(SolarDateTime{.year = 0, .month = 1, .day = 1}, true)
                .has_value(),
           "invalid bazi datetime rejected");

    ExtraState state;
    const ExtraRequest extra_request{
        .kind = ExtraKind::nine_palace,
        .datetime = spring_day,
        .include_ke = true};
    const auto extra = compute_extra(
        ExtraProvider{.userdata = &state, .compute = fake_extra},
        extra_request);
    expect(extra.has_value(), "extra provider computes");
    if (extra) {
        expect(extra->kind == ExtraKind::nine_palace, "extra kind");
        expect(extra->title == "九宫", "extra title");
        expect(extra->detail == "预留接口测试", "extra detail");
    }
    expect(state.called && state.year == 1986 &&
               state.kind == LIBLIUI_UI_CALENDAR_EXTRA_NINE_PALACE,
           "extra provider received request");
    const auto absent = compute_extra(ExtraProvider{}, extra_request);
    expect(!absent.has_value() &&
               absent.error().code == LIBLIUI_RESULT_UNSUPPORTED,
           "extra provider absent is unsupported");
    return failures == 0 ? 0 : 1;
}
