#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/media/audio_decode.h"

namespace libliui::media {

struct AudioDecodeError {
    libliui_result code;
    std::string_view message;
};

inline AudioDecodeError make_audio_decode_error(libliui_result code) noexcept {
    return AudioDecodeError{
        code, std::string_view{libliui_media_audio_decode_result_message(code)}};
}

struct AudioBuffer {
    std::uint32_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::uint64_t frames = 0;
    std::vector<float> samples;
};

struct AudioStreamInfo {
    std::uint32_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::uint64_t frames = 0; // 0 when the container does not declare a length
};

inline std::expected<AudioBuffer, AudioDecodeError>
decode_audio_file(std::string_view path) {
    if (path.empty() ||
        path.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_audio_decode_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_audio_decode_buffer buffer{};
    buffer.struct_size = sizeof(buffer);
    const libliui_result result = libliui_media_audio_decode_file(
        path.data(), static_cast<std::uint32_t>(path.size()), &buffer);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_audio_decode_error(result));
    }
    AudioBuffer output;
    output.channels = buffer.channels;
    output.sample_rate = buffer.sample_rate;
    output.frames = buffer.frames;
    if (buffer.samples != nullptr && buffer.sample_count != 0) {
        const auto *data = static_cast<const float *>(buffer.samples);
        output.samples.assign(data, data + buffer.sample_count);
    }
    libliui_media_audio_decode_buffer_destroy(&buffer);
    return output;
}

class AudioStream {
public:
    [[nodiscard]] static std::expected<AudioStream, AudioDecodeError>
    open(std::string_view path) {
        if (path.empty() ||
            path.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_audio_decode_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_media_audio_decode_stream_info info{};
        info.struct_size = sizeof(info);
        libliui_media_audio_decode_stream *handle = nullptr;
        const libliui_result result = libliui_media_audio_decode_stream_open(
            path.data(), static_cast<std::uint32_t>(path.size()), &info,
            &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_audio_decode_error(result));
        }
        return AudioStream{handle,
                           AudioStreamInfo{.channels = info.channels,
                                           .sample_rate = info.sample_rate,
                                           .frames = info.frames}};
    }

    AudioStream(const AudioStream &) = delete;
    AudioStream &operator=(const AudioStream &) = delete;

    AudioStream(AudioStream &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)),
          info_(other.info_) {}

    AudioStream &operator=(AudioStream &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_media_audio_decode_stream_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
            info_ = other.info_;
        }
        return *this;
    }

    ~AudioStream() {
        if (handle_ != nullptr) {
            libliui_media_audio_decode_stream_destroy(handle_);
        }
    }

    [[nodiscard]] AudioStreamInfo info() const noexcept { return info_; }

    [[nodiscard]] std::expected<std::uint32_t, AudioDecodeError>
    read(std::span<float> samples) {
        if (info_.channels == 0 ||
            samples.size() % info_.channels != 0) {
            return std::unexpected(
                make_audio_decode_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const std::size_t frames = samples.size() / info_.channels;
        if (frames >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_audio_decode_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::uint32_t read_frames = 0;
        const libliui_result result =
            libliui_media_audio_decode_stream_read(
                handle_, samples.empty() ? nullptr : samples.data(),
                static_cast<std::uint32_t>(frames), &read_frames);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_audio_decode_error(result));
        }
        return read_frames;
    }

    [[nodiscard]] std::expected<void, AudioDecodeError>
    seek(std::uint64_t frame) const {
        const libliui_result result =
            libliui_media_audio_decode_stream_seek(handle_, frame);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_audio_decode_error(result));
        }
        return {};
    }

private:
    AudioStream(libliui_media_audio_decode_stream *handle,
                AudioStreamInfo info) noexcept
        : handle_(handle), info_(info) {}

    libliui_media_audio_decode_stream *handle_ = nullptr;
    AudioStreamInfo info_;
};

} // namespace libliui::media
