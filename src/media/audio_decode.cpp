// Original libliui optional audio decoder using the system libsndfile.
// See NOTICE.md and licenses/libsndfile-COPYING.txt for the license record.

#include "libliui/media/audio_decode.h"

#include <sndfile.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace {

constexpr std::uint64_t max_audio_samples = 64ull << 20;

} // namespace

struct libliui_media_audio_decode_stream {
    SNDFILE *file = nullptr;
    std::uint32_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::uint64_t frames = 0;

    ~libliui_media_audio_decode_stream() {
        if (file != nullptr) {
            (void)sf_close(file);
        }
    }
};

extern "C" const char *
libliui_media_audio_decode_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported audio format";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid audio state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "audio/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal audio error";
    }
    return "unknown audio error";
}

extern "C" libliui_result
libliui_media_audio_decode_file(
    const char *path, std::uint32_t path_length,
    libliui_media_audio_decode_buffer *out_buffer) {
    if (out_buffer == nullptr ||
        out_buffer->struct_size < sizeof(*out_buffer) || path == nullptr ||
        path_length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_buffer->channels = 0;
    out_buffer->sample_rate = 0;
    out_buffer->frames = 0;
    out_buffer->samples = nullptr;
    out_buffer->sample_count = 0;
    if (std::memchr(path, '\0', path_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::string file_path(path, path_length);
        SF_INFO info{};
        SNDFILE *file = sf_open(file_path.c_str(), SFM_READ, &info);
        if (file == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (info.channels <= 0 || info.samplerate <= 0 || info.frames < 0) {
            (void)sf_close(file);
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::uint64_t channels =
            static_cast<std::uint64_t>(info.channels);
        const std::uint64_t frames =
            static_cast<std::uint64_t>(info.frames);
        const std::uint64_t total = frames * channels;
        if (total > max_audio_samples ||
            total > std::numeric_limits<std::uint64_t>::max() / sizeof(float)) {
            (void)sf_close(file);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::vector<float> decoded(static_cast<std::size_t>(total), 0.0f);
        sf_count_t read_frames = 0;
        while (read_frames < info.frames) {
            const sf_count_t got = sf_readf_float(
                file,
                decoded.data() +
                    static_cast<std::size_t>(read_frames) * channels,
                info.frames - read_frames);
            if (got <= 0) {
                break;
            }
            read_frames += got;
        }
        (void)sf_close(file);
        if (read_frames == 0 && info.frames != 0) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        const std::size_t sample_count =
            static_cast<std::size_t>(read_frames) *
            static_cast<std::size_t>(channels);
        void *allocated = nullptr;
        if (sample_count != 0) {
            allocated = std::malloc(sample_count * sizeof(float));
            if (allocated == nullptr) {
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
            std::copy_n(decoded.begin(), sample_count,
                        static_cast<float *>(allocated));
        }
        out_buffer->channels = static_cast<std::uint32_t>(channels);
        out_buffer->sample_rate = static_cast<std::uint32_t>(info.samplerate);
        out_buffer->frames = static_cast<std::uint64_t>(read_frames);
        out_buffer->samples = allocated;
        out_buffer->sample_count =
            static_cast<std::uint64_t>(sample_count);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_audio_decode_buffer_destroy(
    libliui_media_audio_decode_buffer *buffer) {
    if (buffer == nullptr) {
        return;
    }
    std::free(buffer->samples);
    buffer->samples = nullptr;
    buffer->channels = 0;
    buffer->sample_rate = 0;
    buffer->frames = 0;
    buffer->sample_count = 0;
}

extern "C" libliui_result
libliui_media_audio_decode_stream_open(
    const char *path, std::uint32_t path_length,
    libliui_media_audio_decode_stream_info *out_info,
    libliui_media_audio_decode_stream **out_stream) {
    if (out_info == nullptr || out_stream == nullptr ||
        out_info->struct_size < sizeof(*out_info) || path == nullptr ||
        path_length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_info->channels = 0;
    out_info->sample_rate = 0;
    out_info->frames = 0;
    *out_stream = nullptr;
    if (std::memchr(path, '\0', path_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::string file_path(path, path_length);
        SF_INFO info{};
        SNDFILE *file = sf_open(file_path.c_str(), SFM_READ, &info);
        if (file == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (info.channels <= 0 || info.samplerate <= 0 || info.frames < 0) {
            (void)sf_close(file);
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        auto *stream = new (std::nothrow)
            libliui_media_audio_decode_stream;
        if (stream == nullptr) {
            (void)sf_close(file);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        stream->file = file;
        stream->channels = static_cast<std::uint32_t>(info.channels);
        stream->sample_rate = static_cast<std::uint32_t>(info.samplerate);
        stream->frames = info.frames >= SF_COUNT_MAX
                             ? 0
                             : static_cast<std::uint64_t>(info.frames);
        out_info->channels = stream->channels;
        out_info->sample_rate = stream->sample_rate;
        out_info->frames = stream->frames;
        *out_stream = stream;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_audio_decode_stream_read(
    libliui_media_audio_decode_stream *stream, float *samples,
    std::uint32_t frames, std::uint32_t *out_frames) {
    if (stream == nullptr || out_frames == nullptr ||
        (frames != 0 && samples == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_frames = 0;
    if (frames == 0) {
        return LIBLIUI_RESULT_OK;
    }
    const std::uint64_t sample_count =
        static_cast<std::uint64_t>(frames) * stream->channels;
    if (sample_count > std::numeric_limits<std::size_t>::max() /
                           sizeof(float)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const sf_count_t got = sf_readf_float(stream->file, samples, frames);
    if (got < 0) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    *out_frames = static_cast<std::uint32_t>(got);
    if (got == 0 && sf_error(stream->file) != SF_ERR_NO_ERROR) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_audio_decode_stream_seek(
    libliui_media_audio_decode_stream *stream, std::uint64_t frame) {
    if (stream == nullptr ||
        frame > static_cast<std::uint64_t>(SF_COUNT_MAX) ||
        (stream->frames != 0 && frame > stream->frames)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const sf_count_t position =
        sf_seek(stream->file, static_cast<sf_count_t>(frame), SEEK_SET);
    if (position < 0) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_media_audio_decode_stream_destroy(
    libliui_media_audio_decode_stream *stream) {
    delete stream;
}
