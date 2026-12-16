#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

#include "libliui/media/audio_output.h"
#include "libliui/media/core.hpp"

namespace libliui::media {

inline Error make_audio_output_error(libliui_result code) noexcept {
    return Error{
        code,
        std::string_view{libliui_media_audio_output_result_message(code)}};
}

enum class AudioOutputState : std::uint32_t {
    stopped = LIBLIUI_MEDIA_AUDIO_OUTPUT_STOPPED,
    streaming = LIBLIUI_MEDIA_AUDIO_OUTPUT_STREAMING,
    error = LIBLIUI_MEDIA_AUDIO_OUTPUT_ERROR,
};

class AudioOutput {
public:
    [[nodiscard]] static std::expected<AudioOutput, Error>
    create(std::uint32_t sample_rate, std::uint32_t channels,
           std::function<std::uint32_t(std::span<float>)> fill) {
        if (!fill || channels == 0 || channels > 8 ||
            sample_rate < 8000 || sample_rate > 192000) {
            return std::unexpected(
                make_audio_output_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        auto state = std::make_unique<FillState>();
        state->channels = channels;
        state->fill = std::move(fill);
        libliui_media_audio_output *handle = nullptr;
        const libliui_result result = libliui_media_audio_output_create(
            sample_rate, channels, &AudioOutput::fill_bridge, state.get(),
            &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_audio_output_error(result));
        }
        return AudioOutput{handle, std::move(state)};
    }

    AudioOutput(const AudioOutput &) = delete;
    AudioOutput &operator=(const AudioOutput &) = delete;

    AudioOutput(AudioOutput &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)),
          state_(std::move(other.state_)) {}

    AudioOutput &operator=(AudioOutput &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_media_audio_output_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
            state_ = std::move(other.state_);
        }
        return *this;
    }

    ~AudioOutput() {
        if (handle_ != nullptr) {
            libliui_media_audio_output_destroy(handle_);
        }
    }

    [[nodiscard]] std::expected<void, Error> start() const {
        return to_expected(libliui_media_audio_output_start(handle_));
    }

    [[nodiscard]] std::expected<void, Error> stop() const {
        return to_expected(libliui_media_audio_output_stop(handle_));
    }

    [[nodiscard]] std::expected<AudioOutputState, Error> state() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_audio_output_get_state(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_audio_output_error(result));
        }
        return static_cast<AudioOutputState>(value);
    }

private:
    struct FillState {
        std::uint32_t channels = 0;
        std::function<std::uint32_t(std::span<float>)> fill;
    };

    static std::uint32_t LIBLIUI_CALL fill_bridge(
        void *userdata, float *samples, std::uint32_t frames) {
        auto *state = static_cast<FillState *>(userdata);
        if (state == nullptr || state->channels == 0 ||
            samples == nullptr || !state->fill) {
            return 0;
        }
        try {
            std::span<float> buffer(
                samples,
                static_cast<std::size_t>(frames) * state->channels);
            return state->fill(buffer);
        } catch (...) {
            return 0;
        }
    }

    [[nodiscard]] static std::expected<void, Error>
    to_expected(libliui_result result) {
        if (result == LIBLIUI_RESULT_OK) {
            return {};
        }
        return std::unexpected(make_audio_output_error(result));
    }

    AudioOutput(libliui_media_audio_output *handle,
                std::unique_ptr<FillState> state) noexcept
        : handle_(handle), state_(std::move(state)) {}

    libliui_media_audio_output *handle_ = nullptr;
    std::unique_ptr<FillState> state_;
};

} // namespace libliui::media
