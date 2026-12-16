#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_media_audio_output_state {
    LIBLIUI_MEDIA_AUDIO_OUTPUT_STOPPED = 0,
    LIBLIUI_MEDIA_AUDIO_OUTPUT_STREAMING = 1,
    LIBLIUI_MEDIA_AUDIO_OUTPUT_ERROR = 2
} libliui_media_audio_output_state;

typedef struct libliui_media_audio_output libliui_media_audio_output;

/*
 * Fill callback runs on the PipeWire stream thread. It must fill up to
 * requested interleaved float32 frames and return the number of frames
 * written; remaining frames are zero-filled by the module. The callback must
 * not block and must be thread-safe.
 */
typedef uint32_t (LIBLIUI_CALL *libliui_media_audio_output_fill_fn)(
    void *userdata,
    float *samples,
    uint32_t frames);

LIBLIUI_MEDIA_AUDIO_OUTPUT_API const char *
libliui_media_audio_output_result_message(libliui_result result);

LIBLIUI_MEDIA_AUDIO_OUTPUT_API libliui_result
libliui_media_audio_output_create(
    uint32_t sample_rate,
    uint32_t channels,
    libliui_media_audio_output_fill_fn fill,
    void *userdata,
    libliui_media_audio_output **out_output);

LIBLIUI_MEDIA_AUDIO_OUTPUT_API void
libliui_media_audio_output_destroy(libliui_media_audio_output *output);

LIBLIUI_MEDIA_AUDIO_OUTPUT_API libliui_result
libliui_media_audio_output_start(libliui_media_audio_output *output);

LIBLIUI_MEDIA_AUDIO_OUTPUT_API libliui_result
libliui_media_audio_output_stop(libliui_media_audio_output *output);

LIBLIUI_MEDIA_AUDIO_OUTPUT_API libliui_result
libliui_media_audio_output_get_state(
    const libliui_media_audio_output *output,
    uint32_t *out_state);

#ifdef __cplusplus
}
#endif
