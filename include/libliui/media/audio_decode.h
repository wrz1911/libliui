#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Decoded PCM: interleaved normalized float32 samples. frames is the number
 * of sample frames (one sample per channel), sample_count == frames*channels.
 * samples is allocated by the module and released by
 * libliui_media_audio_decode_buffer_destroy.
 */
typedef struct libliui_media_audio_decode_buffer {
    uint32_t struct_size; /* sizeof(libliui_media_audio_decode_buffer) */
    uint32_t channels;
    uint32_t sample_rate;
    uint64_t frames;
    void *samples;        /* float32 interleaved */
    uint64_t sample_count;
} libliui_media_audio_decode_buffer;

LIBLIUI_MEDIA_AUDIO_DECODE_API const char *
libliui_media_audio_decode_result_message(libliui_result result);

LIBLIUI_MEDIA_AUDIO_DECODE_API libliui_result
libliui_media_audio_decode_file(const char *path,
                                uint32_t path_length,
                                libliui_media_audio_decode_buffer *out_buffer);

LIBLIUI_MEDIA_AUDIO_DECODE_API void
libliui_media_audio_decode_buffer_destroy(
    libliui_media_audio_decode_buffer *buffer);

#ifdef __cplusplus
}
#endif
