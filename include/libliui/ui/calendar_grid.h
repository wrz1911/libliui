#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_calendar_cell_flag {
    LIBLIUI_UI_CALENDAR_CELL_IN_MONTH = 1u << 0,
    LIBLIUI_UI_CALENDAR_CELL_TODAY = 1u << 1,
    LIBLIUI_UI_CALENDAR_CELL_SELECTED = 1u << 2,
    LIBLIUI_UI_CALENDAR_CELL_DISABLED = 1u << 3
} libliui_ui_calendar_cell_flag;

/*
 * A single month-grid cell. primary is normally the solar day number and
 * secondary the lunar/term/festival label; both are NUL-terminated UTF-8
 * fixed-size buffers. year/month/day describe the cell date and may be zero.
 * cells are borrowed for the duration of the measure/draw call.
 */
typedef struct libliui_ui_calendar_cell {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_cell) */
    uint32_t flags;       /* bitmask of libliui_ui_calendar_cell_flag */
    int32_t year;
    uint32_t month;
    uint32_t day;
    char primary[16];
    char secondary[64];
} libliui_ui_calendar_cell;

/*
 * Generic month grid: 7 columns, 5 or 6 rows, NUL-terminated cell labels.
 * week_start is 0 for Sunday or 1 for Monday. The grid itself has no
 * calendar-system dependency; callers supply the cells.
 */
typedef struct libliui_ui_calendar_grid_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_calendar_grid_desc) */
    uint32_t week_start;  /* 0 = Sunday, 1 = Monday */
    const libliui_ui_calendar_cell *cells;
    uint32_t cell_count;
} libliui_ui_calendar_grid_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_calendar_grid_measure(const libliui_ui_canvas *canvas,
                                 const libliui_ui_calendar_grid_desc *desc,
                                 float *out_width,
                                 float *out_height);

LIBLIUI_UI_API libliui_result
libliui_ui_calendar_grid_draw(const libliui_ui_canvas *canvas,
                              const libliui_ui_calendar_grid_desc *desc,
                              libliui_rect rect);

#ifdef __cplusplus
}
#endif
