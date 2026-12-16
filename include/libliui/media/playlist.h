#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/core.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * M3U/M3U8 playlist parser and formatter. EXTINF records duration_ms (or -1
 * for unknown) and title; plain paths and comments are preserved as entries
 * and skipped comments respectively. Strings are UTF-8; output is
 * module-allocated and released by the paired destroy function.
 */
typedef struct libliui_media_playlist_entry {
    int64_t duration_ms; /* -1 when unknown */
    char *path;
    uint32_t path_length;
    char *title;
    uint32_t title_length;
} libliui_media_playlist_entry;

typedef struct libliui_media_playlist {
    uint32_t struct_size; /* sizeof(libliui_media_playlist) */
    bool extended;         /* saw #EXTM3U */
    libliui_media_playlist_entry *entries;
    uint32_t entry_count;
} libliui_media_playlist;

LIBLIUI_MEDIA_PLAYLIST_API libliui_result
libliui_media_playlist_parse(const char *text, uint32_t text_length,
                             libliui_media_playlist *out_playlist);

LIBLIUI_MEDIA_PLAYLIST_API void
libliui_media_playlist_destroy(libliui_media_playlist *playlist);

LIBLIUI_MEDIA_PLAYLIST_API libliui_result
libliui_media_playlist_format(const libliui_media_playlist *playlist,
                              char **out_text, uint32_t *out_length);

LIBLIUI_MEDIA_PLAYLIST_API libliui_result
libliui_media_playlist_load_file(const char *path, uint32_t path_length,
                                 libliui_media_playlist *out_playlist);

LIBLIUI_MEDIA_PLAYLIST_API libliui_result
libliui_media_playlist_save_file(const libliui_media_playlist *playlist,
                                 const char *path, uint32_t path_length);

LIBLIUI_MEDIA_PLAYLIST_API void
libliui_media_playlist_text_destroy(char *text);

/*
 * Convert entries to media_core tracks. Empty paths are rejected; title may be
 * empty; unknown duration (-1) becomes 0. The caller releases the result with
 * libliui_media_playlist_tracks_destroy.
 */
LIBLIUI_MEDIA_PLAYLIST_API libliui_result
libliui_media_playlist_to_tracks(const libliui_media_playlist *playlist,
                                 libliui_media_core_track **out_tracks,
                                 uint32_t *out_count);

LIBLIUI_MEDIA_PLAYLIST_API void
libliui_media_playlist_tracks_destroy(libliui_media_core_track *tracks,
                                      uint32_t count);

#ifdef __cplusplus
}
#endif
