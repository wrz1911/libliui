#pragma once

#include <cstdint>
#include <expected>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/date_time_picker.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class DateTimePickerState : std::uint32_t {
    none = LIBLIUI_UI_DATE_TIME_PICKER_STATE_NONE,
    focused = LIBLIUI_UI_DATE_TIME_PICKER_STATE_FOCUSED,
    disabled = LIBLIUI_UI_DATE_TIME_PICKER_STATE_DISABLED,
};

constexpr DateTimePickerState
operator|(DateTimePickerState a, DateTimePickerState b) noexcept {
    return static_cast<DateTimePickerState>(
        static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

struct DateTimePickerDesc {
    std::int32_t year = 0;
    std::uint32_t month = 1;
    std::uint32_t day = 1;
    std::uint32_t hour = 0;
    std::uint32_t minute = 0;
    DateTimePickerState state = DateTimePickerState::none;
    std::uint32_t focus_field = 5;
};

struct DateTimePickerSize {
    float width = 0.0f;
    float height = 0.0f;
};

struct DateTimePickerFieldHit {
    bool hit = false;
    std::uint32_t field = 5;
};

namespace detail {
inline std::expected<libliui_ui_date_time_picker_desc, Error>
make_date_time_picker_desc(const DateTimePickerDesc &desc) {
    if (desc.year < 1 || desc.year > 9999 || desc.month < 1 ||
        desc.month > 12 || desc.day < 1 || desc.day > 31 ||
        desc.hour > 23 || desc.minute > 59 || desc.focus_field > 5) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_ui_date_time_picker_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.year = desc.year;
    public_desc.month = desc.month;
    public_desc.day = desc.day;
    public_desc.hour = desc.hour;
    public_desc.minute = desc.minute;
    public_desc.state = static_cast<std::uint32_t>(desc.state);
    public_desc.focus_field = desc.focus_field;
    return public_desc;
}
} // namespace detail

inline std::expected<DateTimePickerSize, Error>
measure_date_time_picker(const Canvas &canvas,
                         const DateTimePickerDesc &desc) {
    auto public_desc = detail::make_date_time_picker_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result =
        libliui_ui_date_time_picker_measure(
            canvas.native_handle(), &*public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DateTimePickerSize{width, height};
}

inline std::expected<void, Error>
draw_date_time_picker(const Canvas &canvas, core::Rect rect,
                      const DateTimePickerDesc &desc) {
    auto public_desc = detail::make_date_time_picker_desc(desc);
    if (!public_desc) {
        return std::unexpected(public_desc.error());
    }
    return to_expected(libliui_ui_date_time_picker_draw(
        canvas.native_handle(), &*public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height}));
}

inline std::expected<DateTimePickerFieldHit, Error>
date_time_picker_field_at(core::Rect rect, float x, float y) {
    bool hit = false;
    std::uint32_t field = 5;
    const libliui_result result = libliui_ui_date_time_picker_field_at(
        libliui_rect{rect.x, rect.y, rect.width, rect.height}, x, y, &hit,
        &field);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return DateTimePickerFieldHit{hit, field};
}

inline std::expected<core::Rect, Error>
date_time_picker_field_rect(core::Rect rect, std::uint32_t field) {
    libliui_rect result_rect{};
    const libliui_result result =
        libliui_ui_date_time_picker_field_rect(
            libliui_rect{rect.x, rect.y, rect.width, rect.height}, field,
            &result_rect);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return core::Rect{result_rect.x, result_rect.y, result_rect.width,
                      result_rect.height};
}

} // namespace libliui::ui
