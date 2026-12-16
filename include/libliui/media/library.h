#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/core.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * In-memory media catalog. uri is required and unique (repeat set replaces in
 * place); title/artist/album are optional and copied. get/find/search return
 * borrowed strings until the next mutation or destroy. Search is an ASCII
 * case-insensitive substring over uri/title/artist/album; an empty query
 * matches all entries. No persistence or filesystem scan is provided.
 */
typedef struct libliui_media_library_manager libliui_media_library_manager;

typedef struct libliui_media_library_entry {
    uint32_t struct_size; /* sizeof(libliui_media_library_entry) */
    const char *uri;
    uint32_t uri_length;
    const char *title;
    uint32_t title_length;
    const char *artist;
    uint32_t artist_length;
    const char *album;
    uint32_t album_length;
    uint32_t duration_ms;
} libliui_media_library_entry;

typedef void (LIBLIUI_CALL *libliui_media_library_entry_fn)(
    void *userdata, const libliui_media_library_entry *entry);

LIBLIUI_MEDIA_LIBRARY_API const char *
libliui_media_library_result_message(libliui_result result);

LIBLIUI_MEDIA_LIBRARY_API libliui_result
libliui_media_library_create(libliui_media_library_manager **out_manager);

LIBLIUI_MEDIA_LIBRARY_API void
libliui_media_library_destroy(libliui_media_library_manager *manager);

LIBLIUI_MEDIA_LIBRARY_API libliui_result
libliui_media_library_set(libliui_media_library_manager *manager,
                          const libliui_media_library_entry *entry);

LIBLIUI_MEDIA_LIBRARY_API libliui_result
libliui_media_library_remove(libliui_media_library_manager *manager,
                             const char *uri, uint32_t uri_length);

LIBLIUI_MEDIA_LIBRARY_API libliui_result
libliui_media_library_count(
    const libliui_media_library_manager *manager, uint32_t *out_count);

LIBLIUI_MEDIA_LIBRARY_API libliui_result
libliui_media_library_get(const libliui_media_library_manager *manager,
                          uint32_t index,
                          libliui_media_library_entry *out_entry);

LIBLIUI_MEDIA_LIBRARY_API libliui_result
libliui_media_library_find(const libliui_media_library_manager *manager,
                           const char *uri, uint32_t uri_length,
                           libliui_media_library_entry *out_entry);

LIBLIUI_MEDIA_LIBRARY_API libliui_result
libliui_media_library_search(const libliui_media_library_manager *manager,
                             const char *query, uint32_t query_length,
                             libliui_media_library_entry_fn callback,
                             void *userdata);

LIBLIUI_MEDIA_LIBRARY_API libliui_result
libliui_media_library_to_tracks(
    const libliui_media_library_manager *manager,
    libliui_media_core_track **out_tracks, uint32_t *out_count);

LIBLIUI_MEDIA_LIBRARY_API void
libliui_media_library_tracks_destroy(libliui_media_core_track *tracks,
                                     uint32_t count);

#ifdef __cplusplus
}
#endif
