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
 * Callback for each matching local audio file. path and track strings are
 * borrowed for the duration of the callback. track.uri is a percent-encoded
 * file:// URI; title falls back to the file stem; artist may be empty.
 */
typedef void (LIBLIUI_CALL *libliui_media_local_track_fn)(
    void *userdata,
    const char *path,
    uint32_t path_length,
    const libliui_media_core_track *track);

LIBLIUI_MEDIA_LOCAL_API const char *
libliui_media_local_result_message(libliui_result result);

LIBLIUI_MEDIA_LOCAL_API libliui_result
libliui_media_local_scan(const char *directory,
                         uint32_t directory_length,
                         bool recursive,
                         libliui_media_local_track_fn callback,
                         void *userdata);

#ifdef __cplusplus
}
#endif
