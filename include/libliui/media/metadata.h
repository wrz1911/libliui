#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * TagLib-backed audio metadata reader. Strings are module-allocated UTF-8 and
 * released by destroy; absent tags are empty strings. Audio properties are
 * 0 when unavailable. No cover extraction or tag writing is performed.
 */
typedef struct libliui_media_metadata {
    uint32_t struct_size; /* sizeof(libliui_media_metadata) */
    char *title;
    uint32_t title_length;
    char *artist;
    uint32_t artist_length;
    char *album;
    uint32_t album_length;
    char *genre;
    uint32_t genre_length;
    uint32_t year;
    uint32_t track;
    uint32_t duration_ms;
    uint32_t bitrate_kbps;
    uint32_t sample_rate;
    uint32_t channels;
} libliui_media_metadata;

LIBLIUI_MEDIA_METADATA_API libliui_result
libliui_media_metadata_read(const char *path, uint32_t path_length,
                            libliui_media_metadata *out_metadata);

LIBLIUI_MEDIA_METADATA_API void
libliui_media_metadata_destroy(libliui_media_metadata *metadata);

#ifdef __cplusplus
}
#endif
