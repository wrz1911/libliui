#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>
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

} // namespace libliui::media
