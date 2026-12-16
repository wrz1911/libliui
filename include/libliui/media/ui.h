#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"
#include "libliui/ui/canvas.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Draw-only now-playing card: title, optional artist and determinate
 * progress, built on public UI Canvas/Label/Progress. title must be non-empty
 * UTF-8; artist may be empty; progress is clamped to [0, 1]. Measurement is
 * fixed 320 px wide with height following the two text lines.
 */
typedef struct libliui_media_ui_now_playing_desc {
    uint32_t struct_size; /* sizeof(libliui_media_ui_now_playing_desc) */
    const char *title;
    uint32_t title_length;
    const char *artist;
    uint32_t artist_length;
    float progress;
} libliui_media_ui_now_playing_desc;

LIBLIUI_MEDIA_UI_API const char *
libliui_media_ui_result_message(libliui_result result);

LIBLIUI_MEDIA_UI_API libliui_result
libliui_media_ui_now_playing_measure(
    const libliui_ui_canvas *canvas,
    const libliui_media_ui_now_playing_desc *desc,
    float *out_width,
    float *out_height);

LIBLIUI_MEDIA_UI_API libliui_result
libliui_media_ui_now_playing_draw(
    const libliui_ui_canvas *canvas,
    const libliui_media_ui_now_playing_desc *desc,
    libliui_rect rect);

#ifdef __cplusplus
}
#endif
