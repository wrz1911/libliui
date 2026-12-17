#pragma once

#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/export.h"
#include "libliui/ui/theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_text_role {
    LIBLIUI_UI_TEXT_NUMERAL = 0,
    LIBLIUI_UI_TEXT_DISPLAY,
    LIBLIUI_UI_TEXT_TITLE,
    LIBLIUI_UI_TEXT_HEADING,
    LIBLIUI_UI_TEXT_LEAD,
    LIBLIUI_UI_TEXT_BODY,
    LIBLIUI_UI_TEXT_LABEL,
    LIBLIUI_UI_TEXT_CAPTION,
    LIBLIUI_UI_TEXT_MICRO
} libliui_ui_text_role;

/*
 * Non-owning view over a core canvas and an immutable theme. Initialize once
 * per frame; the core canvas is valid only during the frame callback. The
 * theme must outlive the view.
 */
typedef struct libliui_ui_canvas {
    uint32_t struct_size; /* sizeof(libliui_ui_canvas) */
    libliui_core_canvas *core;
    const libliui_ui_theme *theme;
} libliui_ui_canvas;

LIBLIUI_UI_API void
libliui_ui_canvas_init(libliui_ui_canvas *canvas,
                       libliui_core_canvas *core,
                       const libliui_ui_theme *theme);

/*
 * Resolves a theme-aware text style. The role's base size is scaled by
 * theme.font_size / 14 and painted with the selected theme color token.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_canvas_text_style(const libliui_ui_theme *theme,
                             uint32_t role,
                             uint32_t color,
                             libliui_text_style *out_style);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_draw_text(const libliui_ui_canvas *canvas,
                            float x,
                            float baseline,
                            const char *utf8,
                            uint32_t utf8_length,
                            uint32_t role,
                            uint32_t color);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_measure_text(const libliui_ui_canvas *canvas,
                               const char *utf8,
                               uint32_t utf8_length,
                               uint32_t role,
                               uint32_t color,
                               float *out_width);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_fill(const libliui_ui_canvas *canvas,
                       libliui_rect rect,
                       float radius,
                       uint32_t color);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_stroke(const libliui_ui_canvas *canvas,
                         libliui_rect rect,
                         float radius,
                         float width,
                         uint32_t color);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_draw_shadow(const libliui_ui_canvas *canvas,
                              libliui_rect rect,
                              float radius,
                              float blur,
                              uint32_t color);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_fill_gradient(const libliui_ui_canvas *canvas,
                                libliui_rect rect,
                                float radius,
                                uint32_t top,
                                uint32_t bottom);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_draw_arc(const libliui_ui_canvas *canvas,
                           libliui_rect rect,
                           float thickness,
                           float start_angle,
                           float sweep_angle,
                           uint32_t color);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_draw_focus_ring(const libliui_ui_canvas *canvas,
                                  libliui_rect rect);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_draw_separator(const libliui_ui_canvas *canvas,
                                 libliui_rect rect);

LIBLIUI_UI_API libliui_result
libliui_ui_canvas_draw_icon(const libliui_ui_canvas *canvas,
                            const char *name,
                            uint32_t name_length,
                            libliui_rect rect,
                            uint32_t color);

#ifdef __cplusplus
}
#endif
