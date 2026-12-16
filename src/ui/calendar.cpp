#include "libliui/ui/calendar.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/ui/label.h"
#include "tyme/tyme.h"

namespace {

bool valid_datetime(const libliui_ui_calendar_datetime *datetime) noexcept {
    return datetime != nullptr &&
           datetime->struct_size >= sizeof(*datetime) &&
           datetime->year >= 1 && datetime->year <= 9999 &&
           datetime->month >= 1 && datetime->month <= 12 &&
           datetime->day >= 1 && datetime->day <= 31 &&
           datetime->hour <= 23 && datetime->minute <= 59 &&
           datetime->second <= 59;
}

bool valid_lunar(const libliui_ui_calendar_lunar *lunar) noexcept {
    return lunar != nullptr && lunar->struct_size >= sizeof(*lunar) &&
           lunar->year >= 1 && lunar->year <= 9999 &&
           lunar->month >= 1 && lunar->month <= 12 &&
           lunar->day >= 1 && lunar->day <= 30;
}

bool copy_text(char *destination, std::size_t capacity,
               const std::string &text) noexcept {
    if (destination == nullptr || text.size() >= capacity) {
        return false;
    }
    std::memcpy(destination, text.data(), text.size());
    destination[text.size()] = '\0';
    return true;
}

std::string ganzhi_name(int stem, int branch) {
    return std::string(
               tyme::HeavenStem::from_index(stem).get_name()) +
           std::string(
               tyme::EarthBranch::from_index(branch).get_name());
}

std::string cell_secondary(const tyme::SolarDay &day) {
    const tyme::LunarDay lunar = day.get_lunar_day();
    if (const auto festival = lunar.get_festival(); festival.has_value()) {
        return festival->get_name();
    }
    if (const auto festival = day.get_festival(); festival.has_value()) {
        return festival->get_name();
    }
    if (const auto term_day = day.get_term_day();
        term_day.get_day_index() == 0) {
        return term_day.get_solar_term().get_name();
    }
    const tyme::LunarMonth lunar_month = lunar.get_lunar_month();
    if (lunar.get_day() == 1) {
        return lunar_month.get_name();
    }
    return lunar.get_name();
}

bool fill_pillar(libliui_ui_calendar_pillar &pillar, const char *label,
                 const tyme::SixtyCycle &cycle) noexcept {
    pillar = libliui_ui_calendar_pillar{};
    pillar.struct_size = sizeof(pillar);
    return copy_text(pillar.label, sizeof(pillar.label), label) &&
           copy_text(pillar.ganzhi, sizeof(pillar.ganzhi),
                     cycle.get_name()) &&
           copy_text(pillar.stem, sizeof(pillar.stem),
                     cycle.get_heaven_stem().get_name()) &&
           copy_text(pillar.branch, sizeof(pillar.branch),
                     cycle.get_earth_branch().get_name());
}

constexpr float almanac_card_width = 420.0f;
constexpr float almanac_padding = 16.0f;
constexpr float almanac_line_gap = 4.0f;

bool valid_ui_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_ui_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

struct AlmanacLine {
    std::string text;
    std::uint32_t role = 0;
    std::uint32_t color = 0;
};

libliui_result append_wrapped_items(
    const libliui_ui_canvas *canvas, std::vector<AlmanacLine> &lines,
    const char *header, const std::vector<std::string> &items,
    const char *separator, std::uint32_t role, std::uint32_t color,
    float content_width) {
    lines.push_back(AlmanacLine{header, LIBLIUI_UI_TEXT_CAPTION,
                                LIBLIUI_UI_THEME_COLOR_TEXT_DIM});
    if (items.empty()) {
        lines.push_back(
            AlmanacLine{"无", role, LIBLIUI_UI_THEME_COLOR_TEXT_DIM});
        return LIBLIUI_RESULT_OK;
    }
    std::string current;
    for (const std::string &item : items) {
        const std::string candidate =
            current.empty() ? item : current + separator + item;
        float width = 0.0f;
        const libliui_result result = libliui_ui_canvas_measure_text(
            canvas, candidate.data(),
            static_cast<std::uint32_t>(candidate.size()),
            static_cast<libliui_ui_text_role>(role),
            static_cast<libliui_ui_theme_color_token>(color), &width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (width > content_width && !current.empty()) {
            lines.push_back(AlmanacLine{current, role, color});
            current = item;
        } else {
            current = candidate;
        }
    }
    if (!current.empty()) {
        lines.push_back(AlmanacLine{current, role, color});
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result build_almanac_lines(
    const libliui_ui_canvas *canvas,
    const libliui_ui_calendar_almanac_day &almanac, float content_width,
    std::vector<AlmanacLine> &lines) {
    auto add = [&lines](std::string text, std::uint32_t role,
                        std::uint32_t color) {
        lines.push_back(
            AlmanacLine{std::move(text), role, color});
    };
    const auto items_of = [](const auto &array, std::uint32_t count) {
        std::vector<std::string> items;
        items.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            items.emplace_back(array[i]);
        }
        return items;
    };
    add(almanac.solar_text + std::string("  ") + almanac.weekday,
        LIBLIUI_UI_TEXT_TITLE, LIBLIUI_UI_THEME_COLOR_TEXT);
    add(std::string("农历 ") + almanac.lunar_text,
        LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
    add(std::string("年柱 ") + almanac.year_ganzhi + "  月柱 " +
            almanac.month_ganzhi + "  日柱 " + almanac.day_ganzhi +
            "  时柱 " + almanac.hour_ganzhi,
        LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT);
    add(std::string("生肖 ") + almanac.zodiac + "  日肖 " +
            almanac.day_zodiac + "  星座 " + almanac.constellation,
        LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT);
    std::string term = std::string("节气 ") + almanac.solar_term;
    if (almanac.solar_term_day) {
        term += "（今日）";
    }
    term += std::string("  建除 ") + almanac.duty + "  黄黑道 " +
            almanac.twelve_star + "（" + almanac.ecliptic + "）";
    add(std::move(term), LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT);
    add(std::string("九星 ") + almanac.nine_star + "（" +
            almanac.nine_star_color + "）  五行 " +
            almanac.nine_star_element + "  太岁方位 " +
            almanac.jupiter_direction,
        LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT);
    add(std::string("胎神 ") + almanac.fetus + "  六曜 " +
            almanac.six_star + "  二十八宿 " +
            almanac.twenty_eight_star + "  月相 " + almanac.phase +
            "  小六壬 " + almanac.minor_ren,
        LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT);
    add(std::string("冲煞 ") + almanac.clash, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT);
    if (almanac.lunar_festival[0] != '\0' ||
        almanac.solar_festival[0] != '\0') {
        std::string festivals = "节日 ";
        if (almanac.lunar_festival[0] != '\0') {
            festivals += almanac.lunar_festival;
        }
        if (almanac.solar_festival[0] != '\0') {
            if (festivals != "节日 ") {
                festivals += " / ";
            }
            festivals += almanac.solar_festival;
        }
        add(std::move(festivals), LIBLIUI_UI_TEXT_LABEL,
            LIBLIUI_UI_THEME_COLOR_TEXT);
    }
    if (almanac.dog_day[0] != '\0' || almanac.nine_day[0] != '\0') {
        std::string seasonal;
        if (almanac.dog_day[0] != '\0') {
            seasonal += std::string("三伏 ") + almanac.dog_day;
        }
        if (almanac.nine_day[0] != '\0') {
            if (!seasonal.empty()) {
                seasonal += "  ";
            }
            seasonal += std::string("数九 ") + almanac.nine_day;
        }
        add(std::move(seasonal), LIBLIUI_UI_TEXT_LABEL,
            LIBLIUI_UI_THEME_COLOR_TEXT);
    }
    add(std::string("彭祖百忌 ") + almanac.pengzu,
        LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT);
    libliui_result result = append_wrapped_items(
        canvas, lines, "宜",
        items_of(almanac.recommends, almanac.recommend_count), "、",
        LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT, content_width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = append_wrapped_items(
        canvas, lines, "忌",
        items_of(almanac.avoids, almanac.avoid_count), "、",
        LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT, content_width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = append_wrapped_items(
        canvas, lines, "吉神宜趋",
        items_of(almanac.good_gods, almanac.good_god_count), "、",
        LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT, content_width);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = append_wrapped_items(
        canvas, lines, "凶神宜忌",
        items_of(almanac.bad_gods, almanac.bad_god_count), "、",
        LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT, content_width);
    return result;
}

libliui_result measure_label_height(const libliui_ui_canvas *canvas,
                                    const AlmanacLine &line,
                                    float *out_height) {
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = line.text.data();
    label.text_length =
        static_cast<std::uint32_t>(line.text.size());
    label.role = line.role;
    label.color = line.color;
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    float width = 0.0f;
    return libliui_ui_label_measure(canvas, &label, &width, out_height);
}

template <std::size_t N>
std::size_t field_length(const char (&value)[N]) noexcept {
    std::size_t length = 0;
    while (length < N && value[length] != '\0') {
        ++length;
    }
    return length;
}

void append_json_string(std::string &out, const char *value,
                        std::size_t length) {
    static constexpr char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (std::size_t i = 0; i < length; ++i) {
        const unsigned char c =
            static_cast<unsigned char>(value[i]);
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20u) {
                    out += "\\u00";
                    out.push_back(hex[c >> 4]);
                    out.push_back(hex[c & 0x0Fu]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

void append_json_key(std::string &out, bool &first, const char *key) {
    if (!first) {
        out.push_back(',');
    }
    first = false;
    out.push_back('"');
    out += key;
    out += "\":";
}

void append_json_string_field(std::string &out, bool &first,
                              const char *key, const char *value,
                              std::size_t length) {
    append_json_key(out, first, key);
    append_json_string(out, value, length);
}

void append_json_bool_field(std::string &out, bool &first,
                            const char *key, bool value) {
    append_json_key(out, first, key);
    out += value ? "true" : "false";
}

template <std::size_t N, std::size_t M>
void append_json_array_field(std::string &out, bool &first,
                             const char *key,
                             const char (&values)[N][M],
                             std::uint32_t count) {
    append_json_key(out, first, key);
    out.push_back('[');
    const std::uint32_t actual =
        std::min<std::uint32_t>(count, static_cast<std::uint32_t>(N));
    for (std::uint32_t i = 0; i < actual; ++i) {
        if (i != 0) {
            out.push_back(',');
        }
        append_json_string(out, values[i], field_length(values[i]));
    }
    out.push_back(']');
}

template <std::size_t N>
void append_json_text_field(std::string &out, bool &first,
                            const char *key, const char (&value)[N]) {
    append_json_string_field(out, first, key, value,
                             field_length(value));
}

template <std::size_t N>
void append_text_field(std::string &out, const char *label,
                       const char (&value)[N], bool newline = true) {
    if (field_length(value) == 0) {
        return;
    }
    out += label;
    out += "：";
    out.append(value, field_length(value));
    if (newline) {
        out.push_back('\n');
    }
}

template <std::size_t N, std::size_t M>
void append_text_list(std::string &out, const char *label,
                      const char (&values)[N][M], std::uint32_t count) {
    const std::uint32_t actual =
        std::min<std::uint32_t>(count, static_cast<std::uint32_t>(N));
    if (actual == 0) {
        return;
    }
    out += label;
    out += "：";
    for (std::uint32_t i = 0; i < actual; ++i) {
        if (i != 0) {
            out += "、";
        }
        out.append(values[i], field_length(values[i]));
    }
    out.push_back('\n');
}

std::string build_almanac_text(
    const libliui_ui_calendar_almanac_day &almanac) {
    std::string out;
    out.reserve(1024);
    out += "公历：";
    out.append(almanac.solar_text, field_length(almanac.solar_text));
    if (field_length(almanac.weekday) != 0) {
        out.push_back(' ');
        out.append(almanac.weekday, field_length(almanac.weekday));
    }
    out.push_back('\n');
    append_text_field(out, "农历", almanac.lunar_text);
    out += "四柱：";
    const auto append_pillar = [&](const char *label, const auto &value) {
        if (field_length(value) == 0) {
            return;
        }
        out += label;
        out.push_back(' ');
        out.append(value, field_length(value));
        out += "  ";
    };
    append_pillar("年柱", almanac.year_ganzhi);
    append_pillar("月柱", almanac.month_ganzhi);
    append_pillar("日柱", almanac.day_ganzhi);
    append_pillar("时柱", almanac.hour_ganzhi);
    out.push_back('\n');
    out += "生肖：";
    out.append(almanac.zodiac, field_length(almanac.zodiac));
    if (field_length(almanac.day_zodiac) != 0) {
        out += "  日肖：";
        out.append(almanac.day_zodiac, field_length(almanac.day_zodiac));
    }
    if (field_length(almanac.constellation) != 0) {
        out += "  星座：";
        out.append(almanac.constellation,
                   field_length(almanac.constellation));
    }
    out.push_back('\n');
    out += "节气：";
    out.append(almanac.solar_term, field_length(almanac.solar_term));
    if (almanac.solar_term_day) {
        out += "（今日）";
    }
    if (field_length(almanac.duty) != 0) {
        out += "  建除：";
        out.append(almanac.duty, field_length(almanac.duty));
    }
    if (field_length(almanac.twelve_star) != 0) {
        out += "  黄黑道：";
        out.append(almanac.twelve_star,
                   field_length(almanac.twelve_star));
        if (field_length(almanac.ecliptic) != 0) {
            out += "（";
            out.append(almanac.ecliptic,
                       field_length(almanac.ecliptic));
            out += "）";
        }
    }
    out.push_back('\n');
    out += "九星：";
    out.append(almanac.nine_star, field_length(almanac.nine_star));
    if (field_length(almanac.nine_star_color) != 0) {
        out += "（";
        out.append(almanac.nine_star_color,
                   field_length(almanac.nine_star_color));
        out += "）";
    }
    if (field_length(almanac.nine_star_element) != 0) {
        out += "  五行：";
        out.append(almanac.nine_star_element,
                   field_length(almanac.nine_star_element));
    }
    if (field_length(almanac.jupiter_direction) != 0) {
        out += "  太岁方位：";
        out.append(almanac.jupiter_direction,
                   field_length(almanac.jupiter_direction));
    }
    out.push_back('\n');
    out += "胎神：";
    out.append(almanac.fetus, field_length(almanac.fetus));
    if (field_length(almanac.six_star) != 0) {
        out += "  六曜：";
        out.append(almanac.six_star, field_length(almanac.six_star));
    }
    if (field_length(almanac.twenty_eight_star) != 0) {
        out += "  二十八宿：";
        out.append(almanac.twenty_eight_star,
                   field_length(almanac.twenty_eight_star));
    }
    if (field_length(almanac.phase) != 0) {
        out += "  月相：";
        out.append(almanac.phase, field_length(almanac.phase));
    }
    if (field_length(almanac.minor_ren) != 0) {
        out += "  小六壬：";
        out.append(almanac.minor_ren,
                   field_length(almanac.minor_ren));
    }
    out.push_back('\n');
    append_text_field(out, "冲煞", almanac.clash);
    std::string festivals;
    if (field_length(almanac.lunar_festival) != 0) {
        festivals.append(almanac.lunar_festival,
                         field_length(almanac.lunar_festival));
    }
    if (field_length(almanac.solar_festival) != 0) {
        if (!festivals.empty()) {
            festivals += " / ";
        }
        festivals.append(almanac.solar_festival,
                         field_length(almanac.solar_festival));
    }
    if (!festivals.empty()) {
        out += "节日：";
        out += festivals;
        out.push_back('\n');
    }
    if (field_length(almanac.dog_day) != 0 ||
        field_length(almanac.nine_day) != 0) {
        out += "三伏/数九：";
        if (field_length(almanac.dog_day) != 0) {
            out.append(almanac.dog_day, field_length(almanac.dog_day));
        }
        if (field_length(almanac.nine_day) != 0) {
            if (field_length(almanac.dog_day) != 0) {
                out += " / ";
            }
            out.append(almanac.nine_day, field_length(almanac.nine_day));
        }
        out.push_back('\n');
    }
    append_text_field(out, "彭祖百忌", almanac.pengzu);
    append_text_list(out, "吉神宜趋", almanac.good_gods,
                     almanac.good_god_count);
    append_text_list(out, "凶神宜忌", almanac.bad_gods,
                     almanac.bad_god_count);
    append_text_list(out, "宜", almanac.recommends, almanac.recommend_count);
    append_text_list(out, "忌", almanac.avoids, almanac.avoid_count);
    if (almanac.lists_truncated) {
        out += "备注：列表已截断\n";
    }
    return out;
}

std::string build_almanac_json(
    const libliui_ui_calendar_almanac_day &almanac) {
    std::string out;
    out.reserve(2048);
    out.push_back('{');
    bool first = true;
    append_json_key(out, first, "datetime");
    out += "{\"year\":";
    out += std::to_string(almanac.datetime.year);
    out += ",\"month\":";
    out += std::to_string(almanac.datetime.month);
    out += ",\"day\":";
    out += std::to_string(almanac.datetime.day);
    out += ",\"hour\":";
    out += std::to_string(almanac.datetime.hour);
    out += ",\"minute\":";
    out += std::to_string(almanac.datetime.minute);
    out += ",\"second\":";
    out += std::to_string(almanac.datetime.second);
    out += '}';
    append_json_text_field(out, first, "solar", almanac.solar_text);
    append_json_text_field(out, first, "lunar", almanac.lunar_text);
    append_json_text_field(out, first, "weekday", almanac.weekday);
    append_json_text_field(out, first, "year_ganzhi", almanac.year_ganzhi);
    append_json_text_field(out, first, "month_ganzhi", almanac.month_ganzhi);
    append_json_text_field(out, first, "day_ganzhi", almanac.day_ganzhi);
    append_json_text_field(out, first, "hour_ganzhi", almanac.hour_ganzhi);
    append_json_text_field(out, first, "zodiac", almanac.zodiac);
    append_json_text_field(out, first, "day_zodiac", almanac.day_zodiac);
    append_json_text_field(out, first, "constellation",
                           almanac.constellation);
    append_json_text_field(out, first, "solar_term", almanac.solar_term);
    append_json_bool_field(out, first, "solar_term_day",
                           almanac.solar_term_day);
    append_json_text_field(out, first, "lunar_festival",
                           almanac.lunar_festival);
    append_json_text_field(out, first, "solar_festival",
                           almanac.solar_festival);
    append_json_text_field(out, first, "dog_day", almanac.dog_day);
    append_json_text_field(out, first, "nine_day", almanac.nine_day);
    append_json_text_field(out, first, "duty", almanac.duty);
    append_json_text_field(out, first, "twelve_star", almanac.twelve_star);
    append_json_text_field(out, first, "ecliptic", almanac.ecliptic);
    append_json_text_field(out, first, "nine_star", almanac.nine_star);
    append_json_text_field(out, first, "nine_star_color",
                           almanac.nine_star_color);
    append_json_text_field(out, first, "nine_star_element",
                           almanac.nine_star_element);
    append_json_text_field(out, first, "jupiter_direction",
                           almanac.jupiter_direction);
    append_json_text_field(out, first, "fetus", almanac.fetus);
    append_json_text_field(out, first, "six_star", almanac.six_star);
    append_json_text_field(out, first, "twenty_eight_star",
                           almanac.twenty_eight_star);
    append_json_text_field(out, first, "phase", almanac.phase);
    append_json_text_field(out, first, "minor_ren", almanac.minor_ren);
    append_json_text_field(out, first, "clash", almanac.clash);
    append_json_text_field(out, first, "pengzu", almanac.pengzu);
    append_json_array_field(out, first, "good_gods", almanac.good_gods,
                            almanac.good_god_count);
    append_json_array_field(out, first, "bad_gods", almanac.bad_gods,
                            almanac.bad_god_count);
    append_json_array_field(out, first, "recommends",
                            almanac.recommends, almanac.recommend_count);
    append_json_array_field(out, first, "avoids", almanac.avoids,
                            almanac.avoid_count);
    append_json_bool_field(out, first, "lists_truncated",
                           almanac.lists_truncated);
    out.push_back('}');
    return out;
}

char ascii_lower(char c) noexcept {
    return c >= 'A' && c <= 'Z'
               ? static_cast<char>(c - 'A' + 'a')
               : c;
}

bool contains_ci(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool equal = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (ascii_lower(haystack[i + j]) != ascii_lower(needle[j])) {
                equal = false;
                break;
            }
        }
        if (equal) {
            return true;
        }
    }
    return false;
}

template <std::size_t N>
bool field_matches(const char (&field)[N], std::string_view query) {
    return contains_ci(std::string_view(field, field_length(field)), query);
}

template <std::size_t N, std::size_t M>
bool list_matches(const char (&values)[N][M], std::uint32_t count,
                  std::string_view query) {
    const std::uint32_t actual =
        std::min<std::uint32_t>(count, static_cast<std::uint32_t>(N));
    for (std::uint32_t i = 0; i < actual; ++i) {
        if (field_matches(values[i], query)) {
            return true;
        }
    }
    return false;
}

bool almanac_matches(const libliui_ui_calendar_almanac_day &almanac,
                     std::string_view query) {
    return field_matches(almanac.solar_text, query) ||
           field_matches(almanac.lunar_text, query) ||
           field_matches(almanac.weekday, query) ||
           field_matches(almanac.year_ganzhi, query) ||
           field_matches(almanac.month_ganzhi, query) ||
           field_matches(almanac.day_ganzhi, query) ||
           field_matches(almanac.hour_ganzhi, query) ||
           field_matches(almanac.zodiac, query) ||
           field_matches(almanac.day_zodiac, query) ||
           field_matches(almanac.constellation, query) ||
           field_matches(almanac.solar_term, query) ||
           field_matches(almanac.lunar_festival, query) ||
           field_matches(almanac.solar_festival, query) ||
           field_matches(almanac.dog_day, query) ||
           field_matches(almanac.nine_day, query) ||
           field_matches(almanac.duty, query) ||
           field_matches(almanac.twelve_star, query) ||
           field_matches(almanac.ecliptic, query) ||
           field_matches(almanac.nine_star, query) ||
           field_matches(almanac.six_star, query) ||
           field_matches(almanac.twenty_eight_star, query) ||
           field_matches(almanac.phase, query) ||
           field_matches(almanac.minor_ren, query) ||
           field_matches(almanac.clash, query) ||
           field_matches(almanac.pengzu, query) ||
           list_matches(almanac.good_gods, almanac.good_god_count, query) ||
           list_matches(almanac.bad_gods, almanac.bad_god_count, query) ||
           list_matches(almanac.recommends, almanac.recommend_count, query) ||
           list_matches(almanac.avoids, almanac.avoid_count, query);
}

bool date_before(const tyme::SolarDay &a, const tyme::SolarDay &b) noexcept {
    if (a.get_year() != b.get_year()) {
        return a.get_year() < b.get_year();
    }
    if (a.get_month() != b.get_month()) {
        return a.get_month() < b.get_month();
    }
    return a.get_day() < b.get_day();
}

} // namespace

extern "C" libliui_result
libliui_ui_calendar_solar_to_lunar(
    const libliui_ui_calendar_datetime *datetime,
    libliui_ui_calendar_lunar *out_lunar) {
    if (!valid_datetime(datetime) || out_lunar == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const tyme::SolarDay solar_day =
            tyme::SolarDay::from_ymd(
                datetime->year, static_cast<int>(datetime->month),
                static_cast<int>(datetime->day));
        const tyme::LunarDay lunar_day = solar_day.get_lunar_day();
        const tyme::LunarMonth lunar_month =
            lunar_day.get_lunar_month();
        *out_lunar = libliui_ui_calendar_lunar{};
        out_lunar->struct_size = sizeof(*out_lunar);
        out_lunar->year =
            lunar_month.get_lunar_year().get_year();
        out_lunar->month = static_cast<std::uint32_t>(
            std::abs(lunar_month.get_month_with_leap()));
        out_lunar->day =
            static_cast<std::uint32_t>(lunar_day.get_day());
        out_lunar->leap = lunar_month.is_leap();
        if (!copy_text(out_lunar->month_name,
                       sizeof(out_lunar->month_name),
                       lunar_month.get_name()) ||
            !copy_text(out_lunar->day_name,
                       sizeof(out_lunar->day_name),
                       lunar_day.get_name())) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

extern "C" libliui_result
libliui_ui_calendar_lunar_to_solar(
    const libliui_ui_calendar_lunar *lunar,
    libliui_ui_calendar_datetime *out_datetime) {
    if (!valid_lunar(lunar) || out_datetime == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const int month =
            lunar->leap ? -static_cast<int>(lunar->month)
                        : static_cast<int>(lunar->month);
        const tyme::LunarDay lunar_day = tyme::LunarDay::from_ymd(
            lunar->year, month, static_cast<int>(lunar->day));
        const tyme::SolarDay solar_day = lunar_day.get_solar_day();
        *out_datetime = libliui_ui_calendar_datetime{};
        out_datetime->struct_size = sizeof(*out_datetime);
        out_datetime->year = solar_day.get_year();
        out_datetime->month =
            static_cast<std::uint32_t>(solar_day.get_month());
        out_datetime->day =
            static_cast<std::uint32_t>(solar_day.get_day());
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

extern "C" libliui_result
libliui_ui_calendar_month_cells(
    std::int32_t year, std::uint32_t month, std::uint32_t week_start,
    libliui_ui_calendar_cell *out_cells, std::uint32_t cell_capacity,
    std::uint32_t *out_count) {
    if (year < 1 || year > 9999 || month < 1 || month > 12 ||
        week_start > 1 || out_cells == nullptr ||
        cell_capacity < 42 || out_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const tyme::SolarDay first =
            tyme::SolarDay::from_ymd(year, static_cast<int>(month), 1);
        const int weekday = first.get_week().get_index();
        const int offset =
            (weekday - static_cast<int>(week_start) + 7) % 7;
        const tyme::SolarDay start = first.next(-offset);
        for (std::uint32_t i = 0; i < 42; ++i) {
            const tyme::SolarDay day = start.next(static_cast<int>(i));
            libliui_ui_calendar_cell cell{};
            cell.struct_size = sizeof(cell);
            cell.year = day.get_year();
            cell.month = static_cast<std::uint32_t>(day.get_month());
            cell.day = static_cast<std::uint32_t>(day.get_day());
            if (day.get_year() == year &&
                day.get_month() == static_cast<int>(month)) {
                cell.flags |= LIBLIUI_UI_CALENDAR_CELL_IN_MONTH;
            }
            if (!copy_text(cell.primary, sizeof(cell.primary),
                           std::to_string(day.get_day())) ||
                !copy_text(cell.secondary, sizeof(cell.secondary),
                           cell_secondary(day))) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            out_cells[i] = cell;
        }
        *out_count = 42;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

extern "C" libliui_result
libliui_ui_calendar_lunar_month_cells(
    std::int32_t lunar_year, std::uint32_t lunar_month, bool leap,
    std::uint32_t week_start, libliui_ui_calendar_cell *out_cells,
    std::uint32_t cell_capacity, std::uint32_t *out_count) {
    if (lunar_year < 1 || lunar_year > 9999 || lunar_month < 1 ||
        lunar_month > 12 || week_start > 1 || out_cells == nullptr ||
        cell_capacity < 42 || out_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const int signed_month =
            leap ? -static_cast<int>(lunar_month)
                 : static_cast<int>(lunar_month);
        const tyme::LunarDay first =
            tyme::LunarDay::from_ymd(lunar_year, signed_month, 1);
        const tyme::SolarDay first_solar = first.get_solar_day();
        const int weekday = first_solar.get_week().get_index();
        const int offset =
            (weekday - static_cast<int>(week_start) + 7) % 7;
        const tyme::LunarDay start = first.next(-offset);
        for (std::uint32_t i = 0; i < 42; ++i) {
            const tyme::LunarDay day = start.next(static_cast<int>(i));
            const tyme::SolarDay solar = day.get_solar_day();
            const tyme::LunarMonth month = day.get_lunar_month();
            libliui_ui_calendar_cell cell{};
            cell.struct_size = sizeof(cell);
            cell.year = solar.get_year();
            cell.month = static_cast<std::uint32_t>(solar.get_month());
            cell.day = static_cast<std::uint32_t>(solar.get_day());
            if (month.get_year() == lunar_year &&
                month.get_month_with_leap() == signed_month) {
                cell.flags |= LIBLIUI_UI_CALENDAR_CELL_IN_MONTH;
            }
            if (!copy_text(cell.primary, sizeof(cell.primary),
                           day.get_name())) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            char solar_text[32]{};
            std::snprintf(solar_text, sizeof(solar_text),
                          "%04d-%02u-%02u", solar.get_year(),
                          static_cast<unsigned>(solar.get_month()),
                          static_cast<unsigned>(solar.get_day()));
            if (!copy_text(cell.secondary, sizeof(cell.secondary),
                           solar_text)) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            out_cells[i] = cell;
        }
        *out_count = 42;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

extern "C" libliui_result
libliui_ui_calendar_bazi(
    const libliui_ui_calendar_datetime *datetime, bool include_ke,
    libliui_ui_calendar_bazi_chart *out_bazi) {
    if (!valid_datetime(datetime) || out_bazi == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const tyme::SolarTime time = tyme::SolarTime::from_ymd_hms(
            datetime->year, static_cast<int>(datetime->month),
            static_cast<int>(datetime->day),
            static_cast<int>(datetime->hour),
            static_cast<int>(datetime->minute),
            static_cast<int>(datetime->second));
        const tyme::EightChar eight_char =
            time.get_lunar_hour().get_eight_char();
        const std::array<tyme::SixtyCycle, 4> cycles = {
            eight_char.get_year(), eight_char.get_month(),
            eight_char.get_day(), eight_char.get_hour()};
        const std::array<const char *, 4> labels = {
            "年柱", "月柱", "日柱", "时柱"};

        *out_bazi = libliui_ui_calendar_bazi_chart{};
        out_bazi->struct_size = sizeof(*out_bazi);
        out_bazi->pillar_count = 4;
        for (std::size_t i = 0; i < cycles.size(); ++i) {
            if (!fill_pillar(out_bazi->pillars[i], labels[i],
                             cycles[i])) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }

        const int hour_index = cycles[3].get_index();
        const int t_min =
            datetime->hour % 2 == 0
                ? 60 + static_cast<int>(datetime->minute)
                : static_cast<int>(datetime->minute);
        int ke_g = hour_index % 10;
        if (ke_g > 4) {
            ke_g -= 5;
        }
        const int ke_index = ke_g * 12 + t_min / 10;
        if (include_ke) {
            const tyme::SixtyCycle ke =
                tyme::SixtyCycle::from_index(ke_index);
            if (!fill_pillar(out_bazi->pillars[4], "刻柱", ke) ||
                !copy_text(out_bazi->ke_pillar,
                           sizeof(out_bazi->ke_pillar), ke.get_name())) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            out_bazi->pillar_count = 5;
            out_bazi->has_ke = true;
        }

        const tyme::LunarDay lunar_day =
            time.get_lunar_hour().get_lunar_day();
        if (!copy_text(
                out_bazi->lunar_text, sizeof(out_bazi->lunar_text),
                lunar_day.get_lunar_month().get_name() +
                    lunar_day.get_name())) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        std::snprintf(out_bazi->solar_text,
                      sizeof(out_bazi->solar_text),
                      "%04d-%02u-%02u %02u:%02u:%02u", datetime->year,
                      datetime->month, datetime->day, datetime->hour,
                      datetime->minute, datetime->second);

        const int year_stem =
            cycles[0].get_heaven_stem().get_index();
        const int first_month_stem =
            ((year_stem % 5) * 2 + 2) % 10;
        for (int i = 0; i < 12; ++i) {
            if (!copy_text(
                    out_bazi->year_month_candidates[i],
                    sizeof(out_bazi->year_month_candidates[i]),
                    ganzhi_name((first_month_stem + i) % 10,
                                (2 + i) % 12))) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }

        const int day_stem =
            cycles[2].get_heaven_stem().get_index();
        const int first_hour_stem = (day_stem % 5) * 2;
        for (int i = 0; i < 12; ++i) {
            if (!copy_text(
                    out_bazi->day_hour_candidates[i],
                    sizeof(out_bazi->day_hour_candidates[i]),
                    ganzhi_name((first_hour_stem + i) % 10, i))) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }

        const int hour_stem =
            cycles[3].get_heaven_stem().get_index();
        const int ke_stem = hour_stem % 5;
        for (int i = 0; i < 12; ++i) {
            if (!copy_text(
                    out_bazi->hour_ke_candidates[i],
                    sizeof(out_bazi->hour_ke_candidates[i]),
                    tyme::SixtyCycle::from_index(ke_stem * 12 + i)
                        .get_name())) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

extern "C" libliui_result
libliui_ui_calendar_almanac(
    const libliui_ui_calendar_datetime *datetime,
    libliui_ui_calendar_almanac_day *out_almanac) {
    if (!valid_datetime(datetime) || out_almanac == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const tyme::SolarTime time = tyme::SolarTime::from_ymd_hms(
            datetime->year, static_cast<int>(datetime->month),
            static_cast<int>(datetime->day),
            static_cast<int>(datetime->hour),
            static_cast<int>(datetime->minute),
            static_cast<int>(datetime->second));
        const tyme::SolarDay solar_day = time.get_solar_day();
        const tyme::LunarDay lunar_day = solar_day.get_lunar_day();
        const tyme::SixtyCycleDay cycle_day =
            solar_day.get_sixty_cycle_day();
        const tyme::EarthBranch day_branch =
            cycle_day.get_sixty_cycle().get_earth_branch();

        *out_almanac = libliui_ui_calendar_almanac_day{};
        out_almanac->struct_size = sizeof(*out_almanac);
        out_almanac->datetime = *datetime;
        std::snprintf(out_almanac->solar_text,
                      sizeof(out_almanac->solar_text),
                      "%04d-%02u-%02u %02u:%02u:%02u", datetime->year,
                      datetime->month, datetime->day, datetime->hour,
                      datetime->minute, datetime->second);
        if (!copy_text(
                out_almanac->lunar_text,
                sizeof(out_almanac->lunar_text),
                lunar_day.get_lunar_month().get_name() +
                    lunar_day.get_name()) ||
            !copy_text(out_almanac->weekday,
                       sizeof(out_almanac->weekday),
                       std::string("星期") +
                           solar_day.get_week().get_name()) ||
            !copy_text(out_almanac->year_ganzhi,
                       sizeof(out_almanac->year_ganzhi),
                       cycle_day.get_year().get_name()) ||
            !copy_text(out_almanac->month_ganzhi,
                       sizeof(out_almanac->month_ganzhi),
                       cycle_day.get_month().get_name()) ||
            !copy_text(out_almanac->day_ganzhi,
                       sizeof(out_almanac->day_ganzhi),
                       cycle_day.get_sixty_cycle().get_name()) ||
            !copy_text(
                out_almanac->hour_ganzhi,
                sizeof(out_almanac->hour_ganzhi),
                time.get_lunar_hour().get_sixty_cycle().get_name()) ||
            !copy_text(
                out_almanac->zodiac, sizeof(out_almanac->zodiac),
                cycle_day.get_year()
                    .get_earth_branch()
                    .get_zodiac()
                    .get_name()) ||
            !copy_text(
                out_almanac->day_zodiac, sizeof(out_almanac->day_zodiac),
                day_branch.get_zodiac().get_name()) ||
            !copy_text(
                out_almanac->constellation,
                sizeof(out_almanac->constellation),
                solar_day.get_constellation().get_name()) ||
            !copy_text(out_almanac->solar_term,
                       sizeof(out_almanac->solar_term),
                       solar_day.get_term().get_name()) ||
            !copy_text(out_almanac->duty, sizeof(out_almanac->duty),
                       cycle_day.get_duty().get_name()) ||
            !copy_text(out_almanac->twelve_star,
                       sizeof(out_almanac->twelve_star),
                       cycle_day.get_twelve_star().get_name()) ||
            !copy_text(out_almanac->ecliptic,
                       sizeof(out_almanac->ecliptic),
                       cycle_day.get_twelve_star()
                           .get_ecliptic()
                           .get_name()) ||
            !copy_text(out_almanac->nine_star,
                       sizeof(out_almanac->nine_star),
                       cycle_day.get_nine_star().get_name()) ||
            !copy_text(out_almanac->nine_star_color,
                       sizeof(out_almanac->nine_star_color),
                       cycle_day.get_nine_star().get_color()) ||
            !copy_text(out_almanac->nine_star_element,
                       sizeof(out_almanac->nine_star_element),
                       cycle_day.get_nine_star()
                           .get_element()
                           .get_name()) ||
            !copy_text(
                out_almanac->jupiter_direction,
                sizeof(out_almanac->jupiter_direction),
                cycle_day.get_jupiter_direction().get_name()) ||
            !copy_text(out_almanac->fetus,
                       sizeof(out_almanac->fetus),
                       cycle_day.get_fetus_day().get_name()) ||
            !copy_text(out_almanac->six_star,
                       sizeof(out_almanac->six_star),
                       lunar_day.get_six_star().get_name()) ||
            !copy_text(
                out_almanac->twenty_eight_star,
                sizeof(out_almanac->twenty_eight_star),
                cycle_day.get_twenty_eight_star().get_name()) ||
            !copy_text(out_almanac->phase, sizeof(out_almanac->phase),
                       lunar_day.get_phase().get_name()) ||
            !copy_text(out_almanac->minor_ren,
                       sizeof(out_almanac->minor_ren),
                       lunar_day.get_minor_ren().get_name()) ||
            !copy_text(
                out_almanac->clash, sizeof(out_almanac->clash),
                std::string("冲") +
                    day_branch.get_opposite().get_zodiac().get_name() +
                    "煞" + day_branch.get_ominous().get_name()) ||
            !copy_text(out_almanac->pengzu,
                       sizeof(out_almanac->pengzu),
                       cycle_day.get_sixty_cycle()
                           .get_peng_zu()
                           .get_name())) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        out_almanac->solar_term_day =
            solar_day.get_term_day().get_day_index() == 0;
        if (const auto festival = lunar_day.get_festival();
            festival.has_value()) {
            if (!copy_text(out_almanac->lunar_festival,
                           sizeof(out_almanac->lunar_festival),
                           festival->get_name())) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }
        if (const auto festival = solar_day.get_festival();
            festival.has_value()) {
            if (!copy_text(out_almanac->solar_festival,
                           sizeof(out_almanac->solar_festival),
                           festival->get_name())) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }
        if (const auto dog_day = solar_day.get_dog_day();
            dog_day.has_value()) {
            if (!copy_text(out_almanac->dog_day,
                           sizeof(out_almanac->dog_day),
                           dog_day->get_name())) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }
        if (const auto nine_day = solar_day.get_nine_day();
            nine_day.has_value()) {
            if (!copy_text(out_almanac->nine_day,
                           sizeof(out_almanac->nine_day),
                           nine_day->get_name())) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
        }

        for (const tyme::God &god : cycle_day.get_gods()) {
            const bool good = god.get_luck().get_name() == "吉";
            if (good) {
                if (out_almanac->good_god_count < 16) {
                    if (!copy_text(
                            out_almanac->good_gods
                                [out_almanac->good_god_count],
                            sizeof(out_almanac->good_gods[0]),
                            god.get_name())) {
                        return LIBLIUI_RESULT_INVALID_STATE;
                    }
                    ++out_almanac->good_god_count;
                } else {
                    out_almanac->lists_truncated = true;
                }
            } else if (out_almanac->bad_god_count < 16) {
                if (!copy_text(
                        out_almanac->bad_gods
                            [out_almanac->bad_god_count],
                        sizeof(out_almanac->bad_gods[0]),
                        god.get_name())) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                ++out_almanac->bad_god_count;
            } else {
                out_almanac->lists_truncated = true;
            }
        }
        for (const tyme::Taboo &taboo : cycle_day.get_recommends()) {
            if (out_almanac->recommend_count < 32) {
                if (!copy_text(
                        out_almanac->recommends
                            [out_almanac->recommend_count],
                        sizeof(out_almanac->recommends[0]),
                        taboo.get_name())) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                ++out_almanac->recommend_count;
            } else {
                out_almanac->lists_truncated = true;
            }
        }
        for (const tyme::Taboo &taboo : cycle_day.get_avoids()) {
            if (out_almanac->avoid_count < 32) {
                if (!copy_text(
                        out_almanac->avoids[out_almanac->avoid_count],
                        sizeof(out_almanac->avoids[0]),
                        taboo.get_name())) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                ++out_almanac->avoid_count;
            } else {
                out_almanac->lists_truncated = true;
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

extern "C" libliui_result
libliui_ui_calendar_almanac_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_calendar_datetime *datetime, float *out_width,
    float *out_height) {
    if (!valid_ui_canvas(canvas) || !valid_datetime(datetime) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_ui_calendar_almanac_day almanac{};
    libliui_result result =
        libliui_ui_calendar_almanac(datetime, &almanac);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    std::vector<AlmanacLine> lines;
    result = build_almanac_lines(
        canvas, almanac, almanac_card_width - almanac_padding * 2.0f,
        lines);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float height = almanac_padding * 2.0f;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        float line_height = 0.0f;
        result = measure_label_height(canvas, lines[i], &line_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        height += line_height;
        if (i + 1 < lines.size()) {
            height += almanac_line_gap;
        }
    }
    *out_width = almanac_card_width;
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_calendar_almanac_draw(
    const libliui_ui_canvas *canvas,
    const libliui_ui_calendar_datetime *datetime, libliui_rect rect) {
    if (!valid_ui_canvas(canvas) || !valid_datetime(datetime) ||
        !valid_ui_rect(rect) ||
        rect.width <= almanac_padding * 2.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_ui_calendar_almanac_day almanac{};
    libliui_result result =
        libliui_ui_calendar_almanac(datetime, &almanac);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float content_width =
        rect.width - almanac_padding * 2.0f;
    std::vector<AlmanacLine> lines;
    result = build_almanac_lines(canvas, almanac, content_width, lines);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float y = rect.y + almanac_padding;
    for (const AlmanacLine &line : lines) {
        libliui_ui_label_desc label{};
        label.struct_size = sizeof(label);
        label.text = line.text.data();
        label.text_length =
            static_cast<std::uint32_t>(line.text.size());
        label.role = line.role;
        label.color = line.color;
        label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
        float width = 0.0f;
        float height = 0.0f;
        result = libliui_ui_label_measure(canvas, &label, &width, &height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{rect.x + almanac_padding, y, content_width,
                         height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        y += height + almanac_line_gap;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_calendar_compute_extra(
    const libliui_ui_calendar_extra_provider *provider,
    const libliui_ui_calendar_extra_request *request,
    libliui_ui_calendar_extra_result *result) {
    if (request == nullptr || request->struct_size < sizeof(*request) ||
        request->kind > LIBLIUI_UI_CALENDAR_EXTRA_NINE_PALACE ||
        !valid_datetime(&request->datetime) || result == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (provider == nullptr || provider->compute == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (provider->struct_size < sizeof(*provider)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *result = libliui_ui_calendar_extra_result{};
    result->struct_size = sizeof(*result);
    result->kind = request->kind;
    const libliui_result result_code =
        provider->compute(provider->userdata, request, result);
    if (result_code != LIBLIUI_RESULT_OK) {
        return result_code;
    }
    result->struct_size = sizeof(*result);
    result->kind = request->kind;
    if (std::memchr(result->title, '\0', sizeof(result->title)) ==
        nullptr) {
        result->title[sizeof(result->title) - 1] = '\0';
    }
    if (std::memchr(result->detail, '\0', sizeof(result->detail)) ==
        nullptr) {
        result->detail[sizeof(result->detail) - 1] = '\0';
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_calendar_almanac_json(
    const libliui_ui_calendar_datetime *datetime, char **out_json,
    std::uint32_t *out_length) {
    if (!valid_datetime(datetime) || out_json == nullptr ||
        out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    *out_length = 0;
    try {
        libliui_ui_calendar_almanac_day almanac{};
        almanac.struct_size = sizeof(almanac);
        const libliui_result result =
            libliui_ui_calendar_almanac(datetime, &almanac);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const std::string text = build_almanac_json(almanac);
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        auto *buffer =
            static_cast<char *>(std::malloc(text.size() + 1));
        if (buffer == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(buffer, text.data(), text.size());
        buffer[text.size()] = '\0';
        *out_json = buffer;
        *out_length = static_cast<std::uint32_t>(text.size());
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_ui_calendar_almanac_json_destroy(char *json) {
    std::free(json);
}

extern "C" libliui_result
libliui_ui_calendar_almanac_text(
    const libliui_ui_calendar_datetime *datetime, char **out_text,
    std::uint32_t *out_length) {
    if (!valid_datetime(datetime) || out_text == nullptr ||
        out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_text = nullptr;
    *out_length = 0;
    try {
        libliui_ui_calendar_almanac_day almanac{};
        almanac.struct_size = sizeof(almanac);
        const libliui_result result =
            libliui_ui_calendar_almanac(datetime, &almanac);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const std::string text = build_almanac_text(almanac);
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        auto *buffer =
            static_cast<char *>(std::malloc(text.size() + 1));
        if (buffer == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(buffer, text.data(), text.size());
        buffer[text.size()] = '\0';
        *out_text = buffer;
        *out_length = static_cast<std::uint32_t>(text.size());
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_ui_calendar_almanac_text_destroy(char *text) {
    std::free(text);
}

extern "C" libliui_result
libliui_ui_calendar_search(
    const libliui_ui_calendar_search_query *query,
    libliui_ui_calendar_search_fn callback, void *userdata,
    std::uint32_t *out_matches) {
    if (out_matches != nullptr) {
        *out_matches = 0;
    }
    if (query == nullptr || query->struct_size < sizeof(*query) ||
        !valid_datetime(&query->start) || !valid_datetime(&query->end) ||
        query->query == nullptr || query->query_length == 0 ||
        std::memchr(query->query, '\0', query->query_length) != nullptr ||
        callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (query->start.year > query->end.year ||
        (query->start.year == query->end.year &&
         (query->start.month > query->end.month ||
          (query->start.month == query->end.month &&
           query->start.day > query->end.day)))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view needle(query->query, query->query_length);
        const tyme::SolarDay first = tyme::SolarDay::from_ymd(
            query->start.year, static_cast<int>(query->start.month),
            static_cast<int>(query->start.day));
        const tyme::SolarDay last = tyme::SolarDay::from_ymd(
            query->end.year, static_cast<int>(query->end.month),
            static_cast<int>(query->end.day));
        std::uint32_t matches = 0;
        for (std::uint32_t offset = 0;; ++offset) {
            if (offset >= 36600) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const tyme::SolarDay day = first.next(static_cast<int>(offset));
            if (date_before(last, day)) {
                break;
            }
            libliui_ui_calendar_datetime datetime{};
            datetime.struct_size = sizeof(datetime);
            datetime.year = day.get_year();
            datetime.month = static_cast<std::uint32_t>(day.get_month());
            datetime.day = static_cast<std::uint32_t>(day.get_day());
            libliui_ui_calendar_almanac_day almanac{};
            almanac.struct_size = sizeof(almanac);
            const libliui_result result =
                libliui_ui_calendar_almanac(&datetime, &almanac);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            if (almanac_matches(almanac, needle)) {
                callback(userdata, &almanac);
                ++matches;
            }
            if (day.get_year() == last.get_year() &&
                day.get_month() == last.get_month() &&
                day.get_day() == last.get_day()) {
                break;
            }
        }
        if (out_matches != nullptr) {
            *out_matches = matches;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
