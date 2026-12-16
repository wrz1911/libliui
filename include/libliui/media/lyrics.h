#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * LRC lyrics parser. Timed lines accept [mm:ss], [mm:ss.xx] and
 * [mm:ss.xxx] tags, including multiple timestamps on one line; metadata
 * recognises ti/ar/al/offset. Per community LRC semantics a positive offset
 * makes lyrics appear earlier, so line times are raw_time - offset (clamped
 * to 0). Output strings/lines are module-allocated and released by destroy.
 */
typedef struct libliui_media_lyrics_line {
    int64_t time_ms;
    char *text;
    uint32_t text_length;
} libliui_media_lyrics_line;

typedef struct libliui_media_lyrics {
    uint32_t struct_size; /* sizeof(libliui_media_lyrics) */
    char *title;
    uint32_t title_length;
    char *artist;
    uint32_t artist_length;
    char *album;
    uint32_t album_length;
    int32_t offset_ms;
    libliui_media_lyrics_line *lines;
    uint32_t line_count;
} libliui_media_lyrics;

LIBLIUI_MEDIA_LYRICS_API libliui_result
libliui_media_lyrics_parse(const char *lrc, uint32_t lrc_length,
                           libliui_media_lyrics *out_lyrics);

LIBLIUI_MEDIA_LYRICS_API void
libliui_media_lyrics_destroy(libliui_media_lyrics *lyrics);

/*
 * Index of the last line whose time is <= time_ms. Returns INVALID_STATE when
 * there is no such line.
 */
LIBLIUI_MEDIA_LYRICS_API libliui_result
libliui_media_lyrics_line_at(const libliui_media_lyrics *lyrics,
                             int64_t time_ms, uint32_t *out_index);

#ifdef __cplusplus
}
#endif
