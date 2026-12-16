#pragma once

#include <stdint.h>

#include "libliui/core/application.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/window.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_core_output_color_event_type {
    LIBLIUI_CORE_OUTPUT_COLOR_READY = 0,
    LIBLIUI_CORE_OUTPUT_COLOR_FAILED = 1
} libliui_core_output_color_event_type;

typedef enum libliui_core_color_primaries {
    LIBLIUI_CORE_COLOR_PRIMARIES_UNKNOWN = 0,
    LIBLIUI_CORE_COLOR_PRIMARIES_SRGB = 1,
    LIBLIUI_CORE_COLOR_PRIMARIES_PAL_M = 2,
    LIBLIUI_CORE_COLOR_PRIMARIES_PAL = 3,
    LIBLIUI_CORE_COLOR_PRIMARIES_NTSC = 4,
    LIBLIUI_CORE_COLOR_PRIMARIES_GENERIC_FILM = 5,
    LIBLIUI_CORE_COLOR_PRIMARIES_BT2020 = 6,
    LIBLIUI_CORE_COLOR_PRIMARIES_CIE1931_XYZ = 7,
    LIBLIUI_CORE_COLOR_PRIMARIES_DCI_P3 = 8,
    LIBLIUI_CORE_COLOR_PRIMARIES_DISPLAY_P3 = 9,
    LIBLIUI_CORE_COLOR_PRIMARIES_ADOBE_RGB = 10
} libliui_core_color_primaries;

typedef enum libliui_core_color_transfer_function {
    LIBLIUI_CORE_COLOR_TRANSFER_UNKNOWN = 0,
    LIBLIUI_CORE_COLOR_TRANSFER_BT1886 = 1,
    LIBLIUI_CORE_COLOR_TRANSFER_GAMMA22 = 2,
    LIBLIUI_CORE_COLOR_TRANSFER_GAMMA28 = 3,
    LIBLIUI_CORE_COLOR_TRANSFER_ST240 = 4,
    LIBLIUI_CORE_COLOR_TRANSFER_EXT_LINEAR = 5,
    LIBLIUI_CORE_COLOR_TRANSFER_LOG100 = 6,
    LIBLIUI_CORE_COLOR_TRANSFER_LOG316 = 7,
    LIBLIUI_CORE_COLOR_TRANSFER_XVYCC = 8,
    LIBLIUI_CORE_COLOR_TRANSFER_SRGB = 9,
    LIBLIUI_CORE_COLOR_TRANSFER_EXT_SRGB = 10,
    LIBLIUI_CORE_COLOR_TRANSFER_ST2084_PQ = 11,
    LIBLIUI_CORE_COLOR_TRANSFER_ST428 = 12,
    LIBLIUI_CORE_COLOR_TRANSFER_HLG = 13,
    LIBLIUI_CORE_COLOR_TRANSFER_COMPOUND_POWER_2_4 = 14
} libliui_core_color_transfer_function;

typedef enum libliui_core_output_color_field {
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_PRIMARIES_NAMED = 1u << 0,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_PRIMARIES_XY = 1u << 1,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TRANSFER_NAMED = 1u << 2,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TRANSFER_POWER = 1u << 3,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_LUMINANCES = 1u << 4,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_PRIMARIES = 1u << 5,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_LUMINANCE = 1u << 6,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_MAX_CLL = 1u << 7,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_MAX_FALL = 1u << 8,
    LIBLIUI_CORE_OUTPUT_COLOR_FIELD_ICC = 1u << 9
} libliui_core_output_color_field;

/*
 * Event delivered once per async output color query. output_name is borrowed
 * for the duration of the callback. primaries/target_primaries are CIE 1931
 * xy multiplied by 1e6 in R/G/B/W order; luminance min values are cd/m²*1e4,
 * max/reference values are cd/m²; transfer_power is exponent*1e4.
 */
typedef struct libliui_core_output_color_event {
    uint32_t struct_size; /* sizeof(libliui_core_output_color_event) */
    uint32_t output_index;
    uint32_t type;  /* libliui_core_output_color_event_type */
    uint32_t cause; /* image-description failed cause */
    const char *output_name;
    uint32_t output_name_length;
    uint32_t fields; /* libliui_core_output_color_field bits */
    uint32_t primaries_named;
    int32_t primaries[8];
    uint32_t transfer_named;
    uint32_t transfer_power_x10000;
    uint32_t min_luminance_x10000;
    uint32_t max_luminance;
    uint32_t reference_luminance;
    int32_t target_primaries[8];
    uint32_t target_min_luminance_x10000;
    uint32_t target_max_luminance;
    uint32_t target_max_cll;
    uint32_t target_max_fall;
    uint32_t icc_size;
} libliui_core_output_color_event;

typedef struct libliui_core_preferred_color_event {
    uint32_t struct_size; /* sizeof(libliui_core_preferred_color_event) */
    uint32_t type;  /* libliui_core_output_color_event_type */
    uint32_t cause; /* image-description failed cause */
    uint32_t fields; /* libliui_core_output_color_field bits */
    uint32_t primaries_named;
    int32_t primaries[8];
    uint32_t transfer_named;
    uint32_t transfer_power_x10000;
    uint32_t min_luminance_x10000;
    uint32_t max_luminance;
    uint32_t reference_luminance;
    int32_t target_primaries[8];
    uint32_t target_min_luminance_x10000;
    uint32_t target_max_luminance;
    uint32_t target_max_cll;
    uint32_t target_max_fall;
    uint32_t icc_size;
} libliui_core_preferred_color_event;

typedef void (LIBLIUI_CALL *libliui_core_output_color_fn)(
    libliui_core_application *application,
    const libliui_core_output_color_event *event,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_core_preferred_color_fn)(
    libliui_core_window *window,
    const libliui_core_preferred_color_event *event,
    void *userdata);

LIBLIUI_API libliui_result
libliui_core_application_output_count(libliui_core_application *application,
                                      uint32_t *out_count);

/*
 * Returns a borrowed output name valid until outputs change or the
 * application is destroyed.
 */
LIBLIUI_API libliui_result
libliui_core_application_output_name(libliui_core_application *application,
                                     uint32_t index,
                                     const char **out_name,
                                     uint32_t *out_length);

/*
 * Starts one asynchronous output image-description query. Only one query may
 * be pending per application; the callback is delivered on the event-loop
 * thread. The callback owns no objects and receives borrowed event fields.
 */
LIBLIUI_API libliui_result
libliui_core_application_query_output_color(
    libliui_core_application *application,
    uint32_t index,
    libliui_core_output_color_fn callback,
    void *userdata);

/*
 * Queries the compositor's preferred image description for the window
 * surface. Only one preferred query may be pending per window; the callback
 * is delivered on the event-loop thread. The window must remain alive until
 * the query completes or is canceled by window destruction.
 */
LIBLIUI_API libliui_result
libliui_core_window_query_preferred_color(
    libliui_core_window *window,
    libliui_core_preferred_color_fn callback,
    void *userdata);

#ifdef __cplusplus
}
#endif
