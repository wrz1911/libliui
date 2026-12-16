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
 * Local provider query. directory is the scan root; query is an optional
 * ASCII case-insensitive substring matched against title, artist and path
 * (empty matches everything). Callback path/track strings are borrowed for
 * the callback duration.
 */
typedef struct libliui_media_providers_local_query {
    uint32_t struct_size; /* sizeof(libliui_media_providers_local_query) */
    const char *directory;
    uint32_t directory_length;
    const char *query;
    uint32_t query_length;
    bool recursive;
} libliui_media_providers_local_query;

typedef void (LIBLIUI_CALL *libliui_media_providers_track_fn)(
    void *userdata,
    const char *path,
    uint32_t path_length,
    const libliui_media_core_track *track);

LIBLIUI_MEDIA_PROVIDERS_API const char *
libliui_media_providers_result_message(libliui_result result);

LIBLIUI_MEDIA_PROVIDERS_API libliui_result
libliui_media_providers_local_search(
    const libliui_media_providers_local_query *query,
    libliui_media_providers_track_fn callback,
    void *userdata);

#ifdef __cplusplus
}
#endif
