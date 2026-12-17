// Original libliui optional audio output using the system PipeWire stream API.
// See NOTICE.md and licenses/pipewire-MIT.txt for the license record.

#include "libliui/media/audio_output.h"

#include <pipewire/context.h>
#include <pipewire/core.h>
#include <pipewire/keys.h>
#include <pipewire/pipewire.h>
#include <pipewire/properties.h>
#include <pipewire/stream.h>
#include <pipewire/thread-loop.h>
#include <spa/param/audio/raw-utils.h>
#include <spa/pod/builder.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <cstdlib>

struct libliui_media_audio_output {
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_stream *stream = nullptr;
    std::uint32_t channels = 0;
    libliui_media_audio_output_fill_fn fill = nullptr;
    void *userdata = nullptr;
    std::atomic<std::uint32_t> state{
        LIBLIUI_MEDIA_AUDIO_OUTPUT_STOPPED};
    bool thread_started = false;

    ~libliui_media_audio_output() {
        if (loop != nullptr && thread_started) {
            pw_thread_loop_lock(loop);
            if (stream != nullptr) {
                pw_stream_destroy(stream);
                stream = nullptr;
            }
            if (context != nullptr) {
                pw_context_destroy(context);
                context = nullptr;
            }
            pw_thread_loop_unlock(loop);
            pw_thread_loop_stop(loop);
            pw_thread_loop_destroy(loop);
            loop = nullptr;
        } else {
            if (stream != nullptr) {
                pw_stream_destroy(stream);
                stream = nullptr;
            }
            if (context != nullptr) {
                pw_context_destroy(context);
                context = nullptr;
            }
            if (loop != nullptr) {
                pw_thread_loop_destroy(loop);
                loop = nullptr;
            }
        }
    }
};

namespace {

std::once_flag pipewire_init_once;

void init_pipewire() {
    pw_init(nullptr, nullptr);
    std::atexit([] { pw_deinit(); });
}

void stream_state_changed(void *data, enum pw_stream_state old,
                          enum pw_stream_state state, const char *error) {
    (void)old;
    (void)error;
    auto *output = static_cast<libliui_media_audio_output *>(data);
    std::uint32_t value = LIBLIUI_MEDIA_AUDIO_OUTPUT_STOPPED;
    if (state == PW_STREAM_STATE_STREAMING) {
        value = LIBLIUI_MEDIA_AUDIO_OUTPUT_STREAMING;
    } else if (state == PW_STREAM_STATE_ERROR) {
        value = LIBLIUI_MEDIA_AUDIO_OUTPUT_ERROR;
    }
    output->state.store(value, std::memory_order_release);
}

void stream_process(void *data) {
    auto *output = static_cast<libliui_media_audio_output *>(data);
    if (output == nullptr || output->stream == nullptr) {
        return;
    }
    pw_buffer *buffer = pw_stream_dequeue_buffer(output->stream);
    if (buffer == nullptr) {
        return;
    }
    if (buffer->buffer == nullptr || buffer->buffer->n_datas == 0) {
        pw_stream_queue_buffer(output->stream, buffer);
        return;
    }
    spa_data *data_buffer = &buffer->buffer->datas[0];
    const std::size_t stride =
        static_cast<std::size_t>(output->channels) * sizeof(float);
    const std::uint64_t max_frames =
        stride != 0 ? data_buffer->maxsize / stride : 0;
    std::uint64_t frames = buffer->requested != 0
                               ? buffer->requested
                               : max_frames;
    frames = std::min(frames, max_frames);
    if (data_buffer->data == nullptr || frames == 0 || stride == 0) {
        if (data_buffer->chunk != nullptr) {
            data_buffer->chunk->offset = 0;
            data_buffer->chunk->size = 0;
            data_buffer->chunk->stride = static_cast<std::int32_t>(stride);
        }
        buffer->size = 0;
        pw_stream_queue_buffer(output->stream, buffer);
        return;
    }
    auto *samples = static_cast<float *>(data_buffer->data);
    std::fill(samples, samples + frames * output->channels, 0.0f);
    std::uint32_t filled = 0;
    if (output->fill != nullptr) {
        try {
            filled = output->fill(output->userdata, samples,
                                  static_cast<std::uint32_t>(frames));
        } catch (...) {
            filled = 0;
        }
    }
    filled = std::min<std::uint32_t>(
        filled, static_cast<std::uint32_t>(frames));
    std::fill(samples + filled * output->channels,
              samples + frames * output->channels, 0.0f);
    data_buffer->chunk->offset = 0;
    data_buffer->chunk->size =
        static_cast<std::uint32_t>(filled * stride);
    data_buffer->chunk->stride = static_cast<std::int32_t>(stride);
    buffer->size = filled;
    pw_stream_queue_buffer(output->stream, buffer);
}

const pw_stream_events stream_events{
    .version = PW_VERSION_STREAM_EVENTS,
    .state_changed = &stream_state_changed,
    .process = &stream_process,
};

} // namespace

extern "C" const char *
libliui_media_audio_output_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported audio output";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid audio output state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "audio output/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal audio output error";
    }
    return "unknown audio output error";
}

extern "C" libliui_result
libliui_media_audio_output_create(
    std::uint32_t sample_rate, std::uint32_t channels,
    libliui_media_audio_output_fill_fn fill, void *userdata,
    libliui_media_audio_output **out_output) {
    if (out_output == nullptr || fill == nullptr || channels == 0 ||
        channels > 8 || sample_rate < 8000 || sample_rate > 192000) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::call_once(pipewire_init_once, init_pipewire);
        auto output = std::make_unique<libliui_media_audio_output>();
        output->channels = channels;
        output->fill = fill;
        output->userdata = userdata;
        output->loop = pw_thread_loop_new("libliui-audio", nullptr);
        if (output->loop == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        output->context = pw_context_new(
            pw_thread_loop_get_loop(output->loop), nullptr, 0);
        if (output->context == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        output->core =
            pw_context_connect(output->context, nullptr, 0);
        if (output->core == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        pw_properties *properties =
            pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio",
                              PW_KEY_MEDIA_CATEGORY, "Playback",
                              PW_KEY_MEDIA_ROLE, "Music",
                              PW_KEY_APP_NAME, "libliui", nullptr);
        if (properties == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        output->stream = pw_stream_new_simple(
            pw_thread_loop_get_loop(output->loop), "libliui-audio",
            properties, &stream_events, output.get());
        if (output->stream == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        std::uint8_t parameter_buffer[1024];
        spa_pod_builder builder =
            SPA_POD_BUILDER_INIT(parameter_buffer,
                                 sizeof(parameter_buffer));
        spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32;
        info.rate = sample_rate;
        info.channels = channels;
        const spa_pod *parameters[1] = {
            spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat,
                                       &info)};
        pw_thread_loop_lock(output->loop);
        const int connected = pw_stream_connect(
            output->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
            static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT |
                                         PW_STREAM_FLAG_MAP_BUFFERS |
                                         PW_STREAM_FLAG_INACTIVE),
            parameters, 1);
        if (connected < 0) {
            pw_thread_loop_unlock(output->loop);
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (pw_thread_loop_start(output->loop) < 0) {
            pw_thread_loop_unlock(output->loop);
            return LIBLIUI_RESULT_PLATFORM;
        }
        output->thread_started = true;
        pw_thread_loop_unlock(output->loop);
        *out_output = output.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_audio_output_destroy(libliui_media_audio_output *output) {
    delete output;
}

extern "C" libliui_result
libliui_media_audio_output_start(libliui_media_audio_output *output) {
    if (output == nullptr || output->stream == nullptr ||
        output->loop == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    pw_thread_loop_lock(output->loop);
    const int result = pw_stream_set_active(output->stream, true);
    pw_thread_loop_unlock(output->loop);
    return result < 0 ? LIBLIUI_RESULT_PLATFORM : LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_audio_output_stop(libliui_media_audio_output *output) {
    if (output == nullptr || output->stream == nullptr ||
        output->loop == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    pw_thread_loop_lock(output->loop);
    const int result = pw_stream_set_active(output->stream, false);
    pw_thread_loop_unlock(output->loop);
    if (result < 0) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    output->state.store(LIBLIUI_MEDIA_AUDIO_OUTPUT_STOPPED,
                        std::memory_order_release);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_audio_output_get_state(
    const libliui_media_audio_output *output, std::uint32_t *out_state) {
    if (output == nullptr || out_state == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_state = output->state.load(std::memory_order_acquire);
    return LIBLIUI_RESULT_OK;
}
