#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_date_time_picker_state {
    LIBLIUI_UI_DATE_TIME_PICKER_STATE_NONE = 0,
    LIBLIUI_UI_DATE_TIME_PICKER_STATE_FOCUSED = 1u << 0,
    LIBLIUI_UI_DATE_TIME_PICKER_STATE_DISABLED = 1u << 1
} libliui_ui_date_time_picker_state;

/*
 * Draw-only five-field date/time selector: year-month-day hour:minute.
 * focus_field is 0..4 (year/month/day/hour/minute) or 5 for none; it only
 * highlights one field when FOCUSED is set. Measure adapts field widths to
 * the active theme/font; draw and field_at use the same proportional layout.
 * Dropdown popups and value editing are caller-owned.
 */
typedef struct libliui_ui_date_time_picker_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_date_time_picker_desc) */
    int32_t year;
    uint32_t month;
    uint32_t day;
    uint32_t hour;
    uint32_t minute;
    uint32_t state;       /* bitmask of libliui_ui_date_time_picker_state */
    uint32_t focus_field; /* 0..4 or 5 for none */
} libliui_ui_date_time_picker_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_date_time_picker_measure(
    const libliui_ui_canvas *canvas,
    const libliui_ui_date_time_picker_desc *desc,
    float *out_width, float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_date_time_picker_draw(
    const libliui_ui_canvas *canvas,
    const libliui_ui_date_time_picker_desc *desc, libliui_rect rect);

/*
 * Hit-tests one of the five fields in a picker rect: 0=year, 1=month,
 * 2=day, 3=hour, 4=minute, 5=none. Values and popup editing stay caller-owned.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_date_time_picker_field_at(libliui_rect rect, float x, float y,
                                     bool *out_hit, uint32_t *out_field);

/*
 * Returns the rectangle of a picker field (0=year .. 4=minute) for an
 * already-measured picker rect. Popups and accessibility overlays use this
 * to anchor to the same adaptive field layout as draw/hit-test.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_date_time_picker_field_rect(libliui_rect rect, uint32_t field,
                                       libliui_rect *out_rect);

#ifdef __cplusplus
}
#endif
