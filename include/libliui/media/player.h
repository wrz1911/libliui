#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/core.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_media_player_repeat {
    LIBLIUI_MEDIA_PLAYER_REPEAT_OFF = 0,
    LIBLIUI_MEDIA_PLAYER_REPEAT_ALL = 1,
    LIBLIUI_MEDIA_PLAYER_REPEAT_ONE = 2
} libliui_media_player_repeat;

typedef struct libliui_media_player libliui_media_player;

LIBLIUI_MEDIA_PLAYER_API const char *
libliui_media_player_result_message(libliui_result result);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_create(libliui_media_player **out_player);

LIBLIUI_MEDIA_PLAYER_API void
libliui_media_player_destroy(libliui_media_player *player);

/*
 * Copies tracks into the queue and clears the active session. tracks may be
 * NULL only when count is zero.
 */
LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_set_queue(libliui_media_player *player,
                               const libliui_media_core_track *tracks,
                               uint32_t count);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_clear(libliui_media_player *player);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_get_queue_count(const libliui_media_player *player,
                                     uint32_t *out_count);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_get_current_index(const libliui_media_player *player,
                                       uint32_t *out_index,
                                       bool *out_has_index);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_play_index(libliui_media_player *player,
                                uint32_t index);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_play(libliui_media_player *player);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_pause(libliui_media_player *player);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_stop(libliui_media_player *player);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_finish(libliui_media_player *player);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_seek(libliui_media_player *player,
                          uint32_t position_ms);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_next(libliui_media_player *player);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_previous(libliui_media_player *player);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_set_repeat(libliui_media_player *player,
                                uint32_t repeat_mode);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_get_repeat(const libliui_media_player *player,
                                uint32_t *out_repeat_mode);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_get_state(const libliui_media_player *player,
                               uint32_t *out_state);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_get_position(const libliui_media_player *player,
                                  uint32_t *out_position_ms);

LIBLIUI_MEDIA_PLAYER_API libliui_result
libliui_media_player_get_duration(const libliui_media_player *player,
                                  uint32_t *out_duration_ms);

#ifdef __cplusplus
}
#endif
