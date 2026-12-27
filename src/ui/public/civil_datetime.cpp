#include "libliui/ui/civil_datetime.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <new>
#include <string>

namespace {

constexpr int kMinYear = 1;
constexpr int kMaxYear = 9999;

bool valid_value(const libliui_ui_civil_datetime *value) noexcept {
    return value != nullptr && value->struct_size >= sizeof(*value);
}

bool is_leap_year(int year) noexcept {
    if (year < 1582) {
        return year % 4 == 0;
    }
    return year % 400 == 0 || (year % 4 == 0 && year % 100 != 0);
}

int days_in_month(int year, int month) noexcept {
    constexpr std::array<int, 12> kDays = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && is_leap_year(year)) {
        return 29;
    }
    return kDays[static_cast<std::size_t>(month - 1)];
}

bool valid_date(const libliui_ui_civil_datetime &value) noexcept {
    if (value.year < kMinYear || value.year > kMaxYear ||
        value.month < 1 || value.month > 12 || value.day < 1 ||
        value.day > static_cast<std::uint32_t>(
                        days_in_month(value.year,
                                      static_cast<int>(value.month)))) {
        return false;
    }
    return !(value.year == 1582 && value.month == 10 && value.day > 4 &&
             value.day < 15);
}

bool valid_time(const libliui_ui_civil_datetime &value) noexcept {
    return value.hour < 24 && value.minute < 60 &&
           std::isfinite(value.second) && value.second >= 0.0 &&
           value.second <= 60.0;
}

bool next_day(libliui_ui_civil_datetime &value) noexcept {
    if (value.year == 1582 && value.month == 10 && value.day == 4) {
        value.day = 15;
        return true;
    }
    if (value.day < static_cast<std::uint32_t>(days_in_month(
                        value.year, static_cast<int>(value.month)))) {
        ++value.day;
        return true;
    }
    if (value.month < 12) {
        ++value.month;
        value.day = 1;
        return true;
    }
    if (value.year >= kMaxYear) {
        return false;
    }
    ++value.year;
    value.month = 1;
    value.day = 1;
    return true;
}

bool previous_day(libliui_ui_civil_datetime &value) noexcept {
    if (value.year == 1582 && value.month == 10 && value.day == 15) {
        value.day = 4;
        return true;
    }
    if (value.day > 1) {
        --value.day;
        return true;
    }
    if (value.month > 1) {
        --value.month;
        value.day = static_cast<std::uint32_t>(
            days_in_month(value.year, static_cast<int>(value.month)));
        return true;
    }
    if (value.year <= kMinYear) {
        return false;
    }
    --value.year;
    value.month = 12;
    value.day = 31;
    return true;
}

bool parse_signed(const char *text, std::size_t length, std::size_t &pos,
                  int &out, int min_digits, int max_digits) noexcept {
    bool negative = false;
    if (pos < length && (text[pos] == '+' || text[pos] == '-')) {
        negative = text[pos] == '-';
        ++pos;
    }
    const std::size_t digits_start = pos;
    std::int64_t value = 0;
    while (pos < length && text[pos] >= '0' && text[pos] <= '9') {
        if (pos - digits_start >= static_cast<std::size_t>(max_digits)) {
            return false;
        }
        value = value * 10 + (text[pos] - '0');
        ++pos;
    }
    const std::size_t digit_count = pos - digits_start;
    if (digit_count < static_cast<std::size_t>(min_digits) ||
        digit_count > static_cast<std::size_t>(max_digits)) {
        return false;
    }
    if (negative) {
        value = -value;
    }
    if (value < std::numeric_limits<int>::min() ||
        value > std::numeric_limits<int>::max()) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

bool consume_char(const char *text, std::size_t length, std::size_t &pos,
                  char expected) noexcept {
    if (pos >= length || text[pos] != expected) {
        return false;
    }
    ++pos;
    return true;
}

bool parse_seconds(const char *text, std::size_t length, std::size_t &pos,
                   double &out) noexcept {
    int whole = 0;
    if (!parse_signed(text, length, pos, whole, 1, 9) || whole < 0 ||
        whole > 60) {
        return false;
    }
    double value = static_cast<double>(whole);
    if (pos < length && text[pos] == '.') {
        ++pos;
        const std::size_t digits_start = pos;
        double scale = 0.1;
        while (pos < length && text[pos] >= '0' && text[pos] <= '9') {
            if (pos - digits_start >= 9) {
                return false;
            }
            value += static_cast<double>(text[pos] - '0') * scale;
            scale *= 0.1;
            ++pos;
        }
        if (pos == digits_start) {
            return false;
        }
    }
    out = value;
    return true;
}

bool parse_text(const char *text, std::size_t length,
                libliui_ui_civil_datetime &out) noexcept {
    if (text == nullptr || length == 0) {
        return false;
    }
    std::size_t pos = 0;
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    double second = 0.0;
    if (!parse_signed(text, length, pos, year, 1, 9) ||
        !consume_char(text, length, pos, '-') ||
        !parse_signed(text, length, pos, month, 1, 2) ||
        !consume_char(text, length, pos, '-') ||
        !parse_signed(text, length, pos, day, 1, 2)) {
        return false;
    }
    if (pos >= length ||
        (text[pos] != 'T' && text[pos] != 't' && text[pos] != ' ')) {
        return false;
    }
    ++pos;
    if (!parse_signed(text, length, pos, hour, 1, 2) ||
        !consume_char(text, length, pos, ':') ||
        !parse_signed(text, length, pos, minute, 1, 2) ||
        !consume_char(text, length, pos, ':') ||
        !parse_seconds(text, length, pos, second) || pos != length) {
        return false;
    }
    if (month < 0 || day < 0 || hour < 0 || minute < 0) {
        return false;
    }
    out.struct_size = sizeof(out);
    out.year = year;
    out.month = static_cast<std::uint32_t>(month);
    out.day = static_cast<std::uint32_t>(day);
    out.hour = static_cast<std::uint32_t>(hour);
    out.minute = static_cast<std::uint32_t>(minute);
    out.second = second;
    return true;
}

libliui_result emit_text(const std::string &text, char **out_utf8,
                         std::uint32_t *out_length) {
    char *buffer = static_cast<char *>(std::malloc(text.size() + 1));
    if (buffer == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(buffer, text.data(), text.size());
    buffer[text.size()] = '\0';
    *out_utf8 = buffer;
    *out_length = static_cast<std::uint32_t>(text.size());
    return LIBLIUI_RESULT_OK;
}

}  // namespace

extern "C" libliui_result
libliui_ui_civil_datetime_parse(const char *text, std::uint32_t length,
                                libliui_ui_civil_datetime *out) {
    if (text == nullptr || out == nullptr ||
        out->struct_size < sizeof(*out)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        libliui_ui_civil_datetime parsed{};
        if (!parse_text(text, length, parsed)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        *out = parsed;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_civil_datetime_format(const libliui_ui_civil_datetime *value,
                                 char **out_utf8,
                                 std::uint32_t *out_length) {
    if (!valid_value(value) || out_utf8 == nullptr ||
        out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_utf8 = nullptr;
    *out_length = 0;
    try {
        char buffer[64] = {};
        const double whole = std::floor(value->second);
        const double fraction = value->second - whole;
        int written = 0;
        if (fraction < 1e-9) {
            written = std::snprintf(
                buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02d",
                value->year, static_cast<int>(value->month),
                static_cast<int>(value->day), static_cast<int>(value->hour),
                static_cast<int>(value->minute), static_cast<int>(whole));
        } else {
            written = std::snprintf(
                buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%06.3f",
                value->year, static_cast<int>(value->month),
                static_cast<int>(value->day), static_cast<int>(value->hour),
                static_cast<int>(value->minute), value->second);
        }
        if (written < 0 || written >= static_cast<int>(sizeof(buffer))) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        return emit_text(std::string(buffer,
                                     static_cast<std::size_t>(written)),
                         out_utf8, out_length);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_civil_datetime_format_date(
    const libliui_ui_civil_datetime *value, char **out_utf8,
    std::uint32_t *out_length) {
    if (!valid_value(value) || out_utf8 == nullptr ||
        out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_utf8 = nullptr;
    *out_length = 0;
    try {
        char buffer[24] = {};
        const int written = std::snprintf(
            buffer, sizeof(buffer), "%04d-%02d-%02d", value->year,
            static_cast<int>(value->month), static_cast<int>(value->day));
        if (written < 0 || written >= static_cast<int>(sizeof(buffer))) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        return emit_text(std::string(buffer,
                                     static_cast<std::size_t>(written)),
                         out_utf8, out_length);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_civil_datetime_shift_hours(
    const libliui_ui_civil_datetime *value, std::int32_t hours,
    libliui_ui_civil_datetime *out) {
    if (!valid_value(value) || out == nullptr ||
        out->struct_size < sizeof(*out)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!valid_date(*value) || !valid_time(*value)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_ui_civil_datetime result = *value;
    const std::int64_t total_minutes =
        static_cast<std::int64_t>(value->hour) * 60 +
        static_cast<std::int64_t>(value->minute) +
        static_cast<std::int64_t>(hours) * 60;
    std::int64_t day_carry = total_minutes / 1440;
    std::int64_t minute_of_day = total_minutes % 1440;
    if (minute_of_day < 0) {
        minute_of_day += 1440;
        --day_carry;
    }
    result.hour = static_cast<std::uint32_t>(minute_of_day / 60);
    result.minute = static_cast<std::uint32_t>(minute_of_day % 60);
    while (day_carry > 0) {
        if (!next_day(result)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        --day_carry;
    }
    while (day_carry < 0) {
        if (!previous_day(result)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        ++day_carry;
    }
    result.struct_size = sizeof(result);
    *out = result;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_civil_datetime_current_local(libliui_ui_civil_datetime *out) {
    if (out == nullptr || out->struct_size < sizeof(*out)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::time_t now = std::time(nullptr);
    if (now == static_cast<std::time_t>(-1)) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    std::tm local{};
    if (localtime_r(&now, &local) == nullptr) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    libliui_ui_civil_datetime value{};
    value.struct_size = sizeof(value);
    value.year = local.tm_year + 1900;
    value.month = static_cast<std::uint32_t>(local.tm_mon + 1);
    value.day = static_cast<std::uint32_t>(local.tm_mday);
    value.hour = static_cast<std::uint32_t>(local.tm_hour);
    value.minute = static_cast<std::uint32_t>(local.tm_min);
    value.second = static_cast<double>(local.tm_sec);
    *out = value;
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_ui_civil_datetime_text_destroy(char *text) {
    std::free(text);
}
