#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "libliui/core/error.hpp"
#include "libliui/ui/civil_datetime.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

/// 民用日期时间（无时区、无时间尺度）。1582-10-15 起为格里历，此前为
/// 儒略历；1582-10-05..1582-10-14 不存在。秒可带小数。
struct CivilDateTime {
    std::int32_t year = 2000;
    std::uint32_t month = 1;
    std::uint32_t day = 1;
    std::uint32_t hour = 0;
    std::uint32_t minute = 0;
    double second = 0.0;
};

namespace detail {
inline std::expected<libliui_ui_civil_datetime, Error>
make_civil_datetime(const CivilDateTime &value) {
    libliui_ui_civil_datetime public_value{};
    public_value.struct_size = sizeof(public_value);
    public_value.year = value.year;
    public_value.month = value.month;
    public_value.day = value.day;
    public_value.hour = value.hour;
    public_value.minute = value.minute;
    public_value.second = value.second;
    return public_value;
}

inline std::expected<CivilDateTime, Error>
civil_datetime_from_public(const libliui_ui_civil_datetime &value) {
    if (value.struct_size < sizeof(value)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    return CivilDateTime{value.year, value.month, value.day,
                         value.hour, value.minute, value.second};
}
} // namespace detail

/// 解析 “YYYY-MM-DDTHH:MM:SS” 或 “YYYY-MM-DD HH:MM:SS”（秒可带小数）。
/// 只做语法解析，不做日期范围校验；调用方在换算时间尺度前须自行校验。
inline std::expected<CivilDateTime, Error>
parse_civil_datetime(std::string_view text) {
    libliui_ui_civil_datetime public_value{};
    public_value.struct_size = sizeof(public_value);
    const libliui_result result = libliui_ui_civil_datetime_parse(
        text.data(), static_cast<std::uint32_t>(text.size()),
        &public_value);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return detail::civil_datetime_from_public(public_value);
}

inline std::expected<std::string, Error>
format_civil_datetime(const CivilDateTime &value) {
    auto public_value = detail::make_civil_datetime(value);
    if (!public_value) {
        return std::unexpected(public_value.error());
    }
    char *text = nullptr;
    std::uint32_t length = 0;
    const libliui_result result = libliui_ui_civil_datetime_format(
        &*public_value, &text, &length);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_ui_civil_datetime_text_destroy(text);
        return std::unexpected(make_error(result));
    }
    std::string output;
    if (text != nullptr && length != 0) {
        output.assign(text, length);
    }
    libliui_ui_civil_datetime_text_destroy(text);
    return output;
}

inline std::expected<std::string, Error>
format_civil_date(const CivilDateTime &value) {
    auto public_value = detail::make_civil_datetime(value);
    if (!public_value) {
        return std::unexpected(public_value.error());
    }
    char *text = nullptr;
    std::uint32_t length = 0;
    const libliui_result result = libliui_ui_civil_datetime_format_date(
        &*public_value, &text, &length);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_ui_civil_datetime_text_destroy(text);
        return std::unexpected(make_error(result));
    }
    std::string output;
    if (text != nullptr && length != 0) {
        output.assign(text, length);
    }
    libliui_ui_civil_datetime_text_destroy(text);
    return output;
}

/// 按民用时字面量加减小时（可为 ±1、±24 等），保留秒的小数部分。
/// 只做民用日历运算；1582-10-04 加一日到 1582-10-15，1582-10-15 减一日
/// 到 1582-10-04。年份限定 1..9999，跨越上下界时返回错误。
inline std::expected<CivilDateTime, Error>
shift_civil_hours(const CivilDateTime &value, std::int32_t hours) {
    auto public_value = detail::make_civil_datetime(value);
    if (!public_value) {
        return std::unexpected(public_value.error());
    }
    libliui_ui_civil_datetime result_value{};
    result_value.struct_size = sizeof(result_value);
    const libliui_result result = libliui_ui_civil_datetime_shift_hours(
        &*public_value, hours, &result_value);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return detail::civil_datetime_from_public(result_value);
}

/// 读取本机当前本地民用日期时间（`localtime_r` 口径）；读取失败返回错误。
inline std::expected<CivilDateTime, Error> current_local_civil() {
    libliui_ui_civil_datetime value{};
    value.struct_size = sizeof(value);
    const libliui_result result =
        libliui_ui_civil_datetime_current_local(&value);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return detail::civil_datetime_from_public(value);
}

} // namespace libliui::ui
