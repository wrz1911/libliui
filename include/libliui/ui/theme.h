#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_ui_theme libliui_ui_theme;

typedef enum libliui_ui_theme_kind {
    LIBLIUI_UI_THEME_LIGHT = 0,
    LIBLIUI_UI_THEME_DARK
} libliui_ui_theme_kind;

typedef enum libliui_ui_theme_color_token {
    LIBLIUI_UI_THEME_COLOR_BG = 0,
    LIBLIUI_UI_THEME_COLOR_SURFACE,
    LIBLIUI_UI_THEME_COLOR_ELEVATED,
    LIBLIUI_UI_THEME_COLOR_BORDER,
    LIBLIUI_UI_THEME_COLOR_TEXT,
    LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
    LIBLIUI_UI_THEME_COLOR_ACCENT,
    LIBLIUI_UI_THEME_COLOR_DANGER,
    LIBLIUI_UI_THEME_COLOR_HOVER,
    LIBLIUI_UI_THEME_COLOR_PRESS,
    LIBLIUI_UI_THEME_COLOR_SHADOW,
    LIBLIUI_UI_THEME_COLOR_FOCUS_RING,
    LIBLIUI_UI_THEME_COLOR_ON_ACCENT,
    LIBLIUI_UI_THEME_COLOR_FAINT,
    LIBLIUI_UI_THEME_COLOR_LINE,
    LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE,
    LIBLIUI_UI_THEME_COLOR_FILL,
    LIBLIUI_UI_THEME_COLOR_WOOD,
    LIBLIUI_UI_THEME_COLOR_FIRE,
    LIBLIUI_UI_THEME_COLOR_EARTH,
    LIBLIUI_UI_THEME_COLOR_METAL,
    LIBLIUI_UI_THEME_COLOR_WATER
} libliui_ui_theme_color_token;

typedef enum libliui_ui_theme_metric_token {
    LIBLIUI_UI_THEME_METRIC_FONT_SIZE = 0,
    LIBLIUI_UI_THEME_METRIC_RADIUS,
    LIBLIUI_UI_THEME_METRIC_MOTION,
    LIBLIUI_UI_THEME_METRIC_FOCUS_RING_WIDTH,
    LIBLIUI_UI_THEME_METRIC_FOCUS_RING_OFFSET,
    LIBLIUI_UI_THEME_METRIC_CONTRAST_BOOST,
    LIBLIUI_UI_THEME_METRIC_FIELD_LINE_RATIO,
    LIBLIUI_UI_THEME_METRIC_AREA_LINE_RATIO,
    LIBLIUI_UI_THEME_METRIC_FIELD_PAD_X,
    LIBLIUI_UI_THEME_METRIC_AREA_PAD
} libliui_ui_theme_metric_token;

/*
 * Theme handles are immutable value objects owned by the caller. Light is
 * Paper and Dark is Obsidian. high_contrast returns a new handle; destroy both
 * handles with libliui_ui_theme_destroy.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_theme_create(uint32_t kind,
                        libliui_ui_theme **out_theme);

LIBLIUI_UI_API libliui_result
libliui_ui_theme_high_contrast(const libliui_ui_theme *theme,
                               libliui_ui_theme **out_theme);

LIBLIUI_UI_API libliui_result
libliui_ui_theme_clone(const libliui_ui_theme *theme,
                       libliui_ui_theme **out_theme);

/*
 * Returns a new immutable theme with one color token replaced. All public
 * color tokens are accepted; derived tokens get an explicit value until a
 * later override changes their base input. The source handle is unchanged;
 * destroy both handles independently.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_theme_with_color(const libliui_ui_theme *theme,
                            uint32_t token, libliui_color color,
                            libliui_ui_theme **out_theme);

/* Returns a new immutable theme with one metric token replaced. Value must be
 * finite and non-negative. The source handle is unchanged. */
LIBLIUI_UI_API libliui_result
libliui_ui_theme_with_metric(const libliui_ui_theme *theme,
                             uint32_t token, float value,
                             libliui_ui_theme **out_theme);

/*
 * Named custom color tokens live beside the 22 fixed semantic tokens. Names
 * are non-empty opaque bytes; they are preserved as given. Returns a new
 * immutable theme; with_custom_color replaces an existing name.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_theme_with_custom_color(const libliui_ui_theme *theme,
                                   const char *name, uint32_t name_length,
                                   libliui_color color,
                                   libliui_ui_theme **out_theme);

LIBLIUI_UI_API libliui_result
libliui_ui_theme_custom_color(const libliui_ui_theme *theme,
                              const char *name, uint32_t name_length,
                              libliui_color *out_color);

LIBLIUI_UI_API uint32_t
libliui_ui_theme_custom_color_count(const libliui_ui_theme *theme);

LIBLIUI_UI_API libliui_result
libliui_ui_theme_custom_color_name(const libliui_ui_theme *theme,
                                   uint32_t index, const char **name,
                                   uint32_t *length);

LIBLIUI_UI_API void libliui_ui_theme_destroy(libliui_ui_theme *theme);

LIBLIUI_UI_API bool
libliui_ui_theme_is_dark(const libliui_ui_theme *theme);

LIBLIUI_UI_API bool
libliui_ui_theme_is_high_contrast(const libliui_ui_theme *theme);

LIBLIUI_UI_API libliui_result
libliui_ui_theme_color(const libliui_ui_theme *theme,
                       uint32_t token,
                       libliui_color *out_color);

LIBLIUI_UI_API libliui_result
libliui_ui_theme_metric(const libliui_ui_theme *theme,
                        uint32_t token,
                        float *out_value);

#ifdef __cplusplus
}
#endif
