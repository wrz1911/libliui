#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/media/core.h"

namespace libliui::media {

struct Error {
    libliui_result code;
    std::string_view message;
};

[[nodiscard]] inline Error make_error(libliui_result code) noexcept {
    return Error{code,
                 std::string_view{libliui_media_core_result_message(code)}};
}

enum class PlaybackState : std::uint32_t {
    stopped = LIBLIUI_MEDIA_CORE_STOPPED,
    playing = LIBLIUI_MEDIA_CORE_PLAYING,
    paused = LIBLIUI_MEDIA_CORE_PAUSED,
    ended = LIBLIUI_MEDIA_CORE_ENDED,
};

struct Track {
    std::string uri;
    std::string title;
    std::string artist;
    std::uint32_t duration_ms = 0;
};

class Session {
public:
    [[nodiscard]] static std::expected<Session, Error> create() {
        libliui_media_core_session *handle = nullptr;
        const libliui_result result =
            libliui_media_core_session_create(&handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Session{handle};
    }

    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    Session(Session &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    Session &operator=(Session &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_media_core_session_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~Session() {
        if (handle_ != nullptr) {
            libliui_media_core_session_destroy(handle_);
        }
    }

    [[nodiscard]] std::expected<void, Error>
    set_track(const Track &track) const {
        if (track.uri.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            track.title.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            track.artist.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_media_core_track public_track{};
        public_track.struct_size = sizeof(public_track);
        public_track.uri =
            track.uri.empty() ? nullptr : track.uri.data();
        public_track.uri_length =
            static_cast<std::uint32_t>(track.uri.size());
        public_track.title =
            track.title.empty() ? nullptr : track.title.data();
        public_track.title_length =
            static_cast<std::uint32_t>(track.title.size());
        public_track.artist =
            track.artist.empty() ? nullptr : track.artist.data();
        public_track.artist_length =
            static_cast<std::uint32_t>(track.artist.size());
        public_track.duration_ms = track.duration_ms;
        return to_expected(libliui_media_core_session_set_track(
            handle_, &public_track));
    }

    [[nodiscard]] std::expected<void, Error> clear() const {
        return to_expected(libliui_media_core_session_clear(handle_));
    }

    [[nodiscard]] std::expected<void, Error> play() const {
        return to_expected(libliui_media_core_session_play(handle_));
    }

    [[nodiscard]] std::expected<void, Error> pause() const {
        return to_expected(libliui_media_core_session_pause(handle_));
    }

    [[nodiscard]] std::expected<void, Error> stop() const {
        return to_expected(libliui_media_core_session_stop(handle_));
    }

    [[nodiscard]] std::expected<void, Error> finish() const {
        return to_expected(libliui_media_core_session_finish(handle_));
    }

    [[nodiscard]] std::expected<void, Error>
    seek(std::uint32_t position_ms) const {
        return to_expected(libliui_media_core_session_seek(
            handle_, position_ms));
    }

    [[nodiscard]] std::expected<bool, Error> has_track() const {
        bool value = false;
        const libliui_result result =
            libliui_media_core_session_has_track(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return value;
    }

    [[nodiscard]] std::expected<PlaybackState, Error> state() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_core_session_get_state(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return static_cast<PlaybackState>(value);
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> position() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_core_session_get_position(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return value;
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> duration() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_core_session_get_duration(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return value;
    }

private:
    explicit Session(libliui_media_core_session *handle) noexcept
        : handle_(handle) {}

    [[nodiscard]] static std::expected<void, Error>
    to_expected(libliui_result result) {
        if (result == LIBLIUI_RESULT_OK) {
            return {};
        }
        return std::unexpected(make_error(result));
    }

    libliui_media_core_session *handle_ = nullptr;
};

} // namespace libliui::media
