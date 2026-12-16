#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_media_core_playback_state {
    LIBLIUI_MEDIA_CORE_STOPPED = 0,
    LIBLIUI_MEDIA_CORE_PLAYING = 1,
    LIBLIUI_MEDIA_CORE_PAUSED = 2,
    LIBLIUI_MEDIA_CORE_ENDED = 3
} libliui_media_core_playback_state;

/*
 * Single-track metadata. Strings are caller-owned UTF-8; the session copies
 * them. uri must be non-empty.
 */
typedef struct libliui_media_core_track {
    uint32_t struct_size; /* sizeof(libliui_media_core_track) */
    const char *uri;
    uint32_t uri_length;
    const char *title;
    uint32_t title_length;
    const char *artist;
    uint32_t artist_length;
    uint32_t duration_ms;
} libliui_media_core_track;

typedef struct libliui_media_core_session libliui_media_core_session;

LIBLIUI_MEDIA_CORE_API const char *
libliui_media_core_result_message(libliui_result result);

LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_create(libliui_media_core_session **out_session);

LIBLIUI_MEDIA_CORE_API void
libliui_media_core_session_destroy(libliui_media_core_session *session);

LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_set_track(libliui_media_core_session *session,
                                     const libliui_media_core_track *track);

LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_clear(libliui_media_core_session *session);

LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_play(libliui_media_core_session *session);
LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_pause(libliui_media_core_session *session);
LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_stop(libliui_media_core_session *session);
LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_finish(libliui_media_core_session *session);
LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_seek(libliui_media_core_session *session,
                                uint32_t position_ms);

LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_has_track(const libliui_media_core_session *session,
                                     bool *out_has_track);
LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_get_state(const libliui_media_core_session *session,
                                     uint32_t *out_state);
LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_get_position(
    const libliui_media_core_session *session, uint32_t *out_position_ms);
LIBLIUI_MEDIA_CORE_API libliui_result
libliui_media_core_session_get_duration(
    const libliui_media_core_session *session, uint32_t *out_duration_ms);

#ifdef __cplusplus
}
#endif
