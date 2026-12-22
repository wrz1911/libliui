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

/*
 * A streaming decoder over a seekable file. One stream must be used by one
 * thread at a time; read and seek may be interleaved. frames == 0 in info
 * means the container does not declare a length.
 */
typedef struct libliui_media_audio_decode_stream
    libliui_media_audio_decode_stream;

typedef struct libliui_media_audio_decode_stream_info {
    uint32_t struct_size; /* sizeof(libliui_media_audio_decode_stream_info) */
    uint32_t channels;
    uint32_t sample_rate;
    uint64_t frames;      /* total frames, or 0 when unknown */
} libliui_media_audio_decode_stream_info;

LIBLIUI_MEDIA_AUDIO_DECODE_API const char *
libliui_media_audio_decode_result_message(libliui_result result);

LIBLIUI_MEDIA_AUDIO_DECODE_API libliui_result
libliui_media_audio_decode_file(const char *path,
                                uint32_t path_length,
                                libliui_media_audio_decode_buffer *out_buffer);

LIBLIUI_MEDIA_AUDIO_DECODE_API void
libliui_media_audio_decode_buffer_destroy(
    libliui_media_audio_decode_buffer *buffer);

/*
 * Opens a file for chunked decoding instead of allocating the whole track.
 * out_stream receives an opaque handle; release it with
 * libliui_media_audio_decode_stream_destroy.
 */
LIBLIUI_MEDIA_AUDIO_DECODE_API libliui_result
libliui_media_audio_decode_stream_open(
    const char *path,
    uint32_t path_length,
    libliui_media_audio_decode_stream_info *out_info,
    libliui_media_audio_decode_stream **out_stream);

/*
 * Reads up to frames interleaved float32 frames into samples. out_frames is
 * set to the number read; 0 means EOF. The caller owns samples and should
 * size it for at least frames * channels floats.
 */
LIBLIUI_MEDIA_AUDIO_DECODE_API libliui_result
libliui_media_audio_decode_stream_read(
    libliui_media_audio_decode_stream *stream,
    float *samples,
    uint32_t frames,
    uint32_t *out_frames);

/*
 * Seeks to an absolute frame position. A known-length stream rejects a
 * position beyond its end; unknown-length streams leave validation to the
 * codec.
 */
LIBLIUI_MEDIA_AUDIO_DECODE_API libliui_result
libliui_media_audio_decode_stream_seek(
    libliui_media_audio_decode_stream *stream,
    uint64_t frame);

LIBLIUI_MEDIA_AUDIO_DECODE_API void
libliui_media_audio_decode_stream_destroy(
    libliui_media_audio_decode_stream *stream);

#ifdef __cplusplus
}
#endif
