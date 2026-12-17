#include "libliui/ui/date_time_picker.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include "libliui/ui/select.h"
#include "libliui/ui/theme.h"

namespace {

constexpr float year_ratio = 1.3125f;
constexpr float separator_width = 8.0f;
constexpr float picker_height = 40.0f;
constexpr std::uint32_t field_count = 5;
constexpr float select_icon_size = 16.0f;
constexpr float select_icon_gap = 8.0f;

struct PickerLayout {
    float year_width = 0.0f;
    float field_width = 0.0f;
};

PickerLayout layout_for_width(float width) noexcept {
    const float available = width - separator_width * 4.0f;
    const float field =
        available > 0.0f ? available / (year_ratio + 4.0f) : 0.0f;
    return PickerLayout{field * year_ratio, field};
}

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_date_time_picker_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->year >= 1 && desc->year <= 9999 &&
           desc->month >= 1 && desc->month <= 12 &&
           desc->day >= 1 && desc->day <= 31 &&
           desc->hour <= 23 && desc->minute <= 59 &&
           (desc->state &
            ~(LIBLIUI_UI_DATE_TIME_PICKER_STATE_FOCUSED |
              LIBLIUI_UI_DATE_TIME_PICKER_STATE_DISABLED)) == 0 &&
           desc->focus_field <= field_count;
}

std::string two_digits(std::uint32_t value) {
    char buffer[8]{};
    std::snprintf(buffer, sizeof(buffer), "%02u", value);
    return buffer;
}

libliui_result draw_separator(const libliui_ui_canvas *canvas,
                              libliui_rect area, const char *text) {
    if (text == nullptr || text[0] == '\0') {
        return LIBLIUI_RESULT_OK;
    }
    libliui_text_style style{};
    libliui_result result = libliui_ui_canvas_text_style(
        canvas->theme, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT_DIM, &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_core_text_metrics metrics{};
    metrics.struct_size = sizeof(metrics);
    result = libliui_core_canvas_text_metrics(canvas->core, &style,
                                              &metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float baseline =
        area.y + (area.height - metrics.line_height) * 0.5f +
        (metrics.line_height - metrics.ascent - metrics.descent) * 0.5f +
        metrics.ascent;
    return libliui_ui_canvas_draw_text(
        canvas, area.x + (area.width - 8.0f) * 0.5f, baseline, text, 1,
        LIBLIUI_UI_TEXT_LABEL, LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
}

} // namespace

extern "C" libliui_result
libliui_ui_date_time_picker_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_date_time_picker_desc *desc,
    float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float pad = 0.0f;
    libliui_result result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_FIELD_PAD_X, &pad);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float year_text = 0.0f;
    float field_text = 0.0f;
    result = libliui_ui_canvas_measure_text(
        canvas, "9999", 4, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT, &year_text);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_measure_text(
        canvas, "88", 2, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT, &field_text);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float year_need =
        pad * 2.0f + year_text + select_icon_gap + select_icon_size;
    const float field_need =
        pad * 2.0f + field_text + select_icon_gap + select_icon_size;
    const float field_width =
        std::max(field_need, year_need / year_ratio);
    *out_width = field_width * (year_ratio + 4.0f) +
                 separator_width * 4.0f;
    *out_height = picker_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_date_time_picker_draw(
    const libliui_ui_canvas *canvas,
    const libliui_ui_date_time_picker_desc *desc, libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string values[field_count] = {
        std::to_string(desc->year), two_digits(desc->month),
        two_digits(desc->day), two_digits(desc->hour),
        two_digits(desc->minute)};
    const bool disabled =
        (desc->state & LIBLIUI_UI_DATE_TIME_PICKER_STATE_DISABLED) != 0;
    const bool focused =
        (desc->state & LIBLIUI_UI_DATE_TIME_PICKER_STATE_FOCUSED) != 0;
    constexpr const char *separators[4] = {"-", "-", "", ":"};
    const PickerLayout layout = layout_for_width(rect.width);
    float x = rect.x;
    for (std::uint32_t field = 0; field < field_count; ++field) {
        const float width =
            field == 0 ? layout.year_width : layout.field_width;
        libliui_ui_select_desc select{};
        select.struct_size = sizeof(select);
        select.value = values[field].data();
        select.value_length =
            static_cast<std::uint32_t>(values[field].size());
        select.state =
            disabled ? LIBLIUI_UI_SELECT_STATE_DISABLED : 0;
        if (!disabled && focused && desc->focus_field == field) {
            select.state |= LIBLIUI_UI_SELECT_STATE_FOCUSED;
        }
        select.width = width;
        const libliui_result result = libliui_ui_select_draw(
            canvas, &select, libliui_rect{x, rect.y, width, rect.height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        x += width;
        if (field + 1 < field_count) {
            const libliui_result separator =
                draw_separator(canvas,
                               libliui_rect{x, rect.y, separator_width,
                                            rect.height},
                               separators[field]);
            if (separator != LIBLIUI_RESULT_OK) {
                return separator;
            }
            x += separator_width;
        }
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_date_time_picker_field_at(libliui_rect rect, float x, float y,
                                     bool *out_hit, std::uint32_t *out_field) {
    if (!valid_rect(rect) || out_hit == nullptr || out_field == nullptr ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    *out_field = field_count;
    if (y < rect.y || y >= rect.y + rect.height) {
        return LIBLIUI_RESULT_OK;
    }
    const PickerLayout layout = layout_for_width(rect.width);
    float field_x = rect.x;
    for (std::uint32_t field = 0; field < field_count; ++field) {
        const float width =
            field == 0 ? layout.year_width : layout.field_width;
        if (x >= field_x && x < field_x + width) {
            *out_hit = true;
            *out_field = field;
            return LIBLIUI_RESULT_OK;
        }
        field_x += width;
        if (field + 1 < field_count) {
            field_x += separator_width;
        }
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_date_time_picker_field_rect(libliui_rect rect, uint32_t field,
                                       libliui_rect *out_rect) {
    if (!valid_rect(rect) || field >= field_count ||
        out_rect == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const PickerLayout layout = layout_for_width(rect.width);
    float x = rect.x;
    for (std::uint32_t index = 0; index < field; ++index) {
        x += index == 0 ? layout.year_width : layout.field_width;
        if (index + 1 < field_count) {
            x += separator_width;
        }
    }
    *out_rect = libliui_rect{
        x, rect.y, field == 0 ? layout.year_width : layout.field_width,
        rect.height};
    return LIBLIUI_RESULT_OK;
}
