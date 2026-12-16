#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/media/core.hpp"
#include "libliui/media/player.h"

namespace libliui::media {

inline Error make_player_error(libliui_result code) noexcept {
    return Error{code,
                 std::string_view{libliui_media_player_result_message(code)}};
}

enum class RepeatMode : std::uint32_t {
    off = LIBLIUI_MEDIA_PLAYER_REPEAT_OFF,
    all = LIBLIUI_MEDIA_PLAYER_REPEAT_ALL,
    one = LIBLIUI_MEDIA_PLAYER_REPEAT_ONE,
};

class Player {
public:
    [[nodiscard]] static std::expected<Player, Error> create() {
        libliui_media_player *handle = nullptr;
        const libliui_result result = libliui_media_player_create(&handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_player_error(result));
        }
        return Player{handle};
    }

    Player(const Player &) = delete;
    Player &operator=(const Player &) = delete;

    Player(Player &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    Player &operator=(Player &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_media_player_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~Player() {
        if (handle_ != nullptr) {
            libliui_media_player_destroy(handle_);
        }
    }

    [[nodiscard]] std::expected<void, Error>
    set_queue(std::span<const Track> tracks) const {
        if (tracks.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_player_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::vector<libliui_media_core_track> public_tracks;
        public_tracks.reserve(tracks.size());
        for (const Track &track : tracks) {
            if (track.uri.empty() ||
                track.uri.size() >
                    std::numeric_limits<std::uint32_t>::max() ||
                track.title.size() >
                    std::numeric_limits<std::uint32_t>::max() ||
                track.artist.size() >
                    std::numeric_limits<std::uint32_t>::max()) {
                return std::unexpected(
                    make_player_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
            }
            libliui_media_core_track public_track{};
            public_track.struct_size = sizeof(public_track);
            public_track.uri = track.uri.data();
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
            public_tracks.push_back(public_track);
        }
        const libliui_result result = libliui_media_player_set_queue(
            handle_, public_tracks.empty() ? nullptr : public_tracks.data(),
            static_cast<std::uint32_t>(public_tracks.size()));
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_player_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<void, Error> clear() const {
        return to_expected(libliui_media_player_clear(handle_));
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> queue_count() const {
        std::uint32_t count = 0;
        const libliui_result result =
            libliui_media_player_get_queue_count(handle_, &count);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_player_error(result));
        }
        return count;
    }

    [[nodiscard]]
    std::expected<std::optional<std::uint32_t>, Error>
    current_index() const {
        std::uint32_t index = 0;
        bool has_index = false;
        const libliui_result result =
            libliui_media_player_get_current_index(handle_, &index,
                                                   &has_index);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_player_error(result));
        }
        if (!has_index) {
            return std::optional<std::uint32_t>{};
        }
        return std::optional<std::uint32_t>{index};
    }

    [[nodiscard]] std::expected<void, Error>
    play_index(std::uint32_t index) const {
        return to_expected(
            libliui_media_player_play_index(handle_, index));
    }

    [[nodiscard]] std::expected<void, Error> play() const {
        return to_expected(libliui_media_player_play(handle_));
    }

    [[nodiscard]] std::expected<void, Error> pause() const {
        return to_expected(libliui_media_player_pause(handle_));
    }

    [[nodiscard]] std::expected<void, Error> stop() const {
        return to_expected(libliui_media_player_stop(handle_));
    }

    [[nodiscard]] std::expected<void, Error> finish() const {
        return to_expected(libliui_media_player_finish(handle_));
    }

    [[nodiscard]] std::expected<void, Error>
    seek(std::uint32_t position_ms) const {
        return to_expected(
            libliui_media_player_seek(handle_, position_ms));
    }

    [[nodiscard]] std::expected<void, Error> next() const {
        return to_expected(libliui_media_player_next(handle_));
    }

    [[nodiscard]] std::expected<void, Error> previous() const {
        return to_expected(libliui_media_player_previous(handle_));
    }

    [[nodiscard]] std::expected<void, Error>
    set_repeat(RepeatMode mode) const {
        return to_expected(libliui_media_player_set_repeat(
            handle_, static_cast<std::uint32_t>(mode)));
    }

    [[nodiscard]] std::expected<RepeatMode, Error> repeat() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_player_get_repeat(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_player_error(result));
        }
        return static_cast<RepeatMode>(value);
    }

    [[nodiscard]] std::expected<PlaybackState, Error> state() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_player_get_state(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_player_error(result));
        }
        return static_cast<PlaybackState>(value);
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> position() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_player_get_position(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_player_error(result));
        }
        return value;
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> duration() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_player_get_duration(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_player_error(result));
        }
        return value;
    }

private:
    [[nodiscard]] static std::expected<void, Error>
    to_expected(libliui_result result) {
        if (result == LIBLIUI_RESULT_OK) {
            return {};
        }
        return std::unexpected(make_player_error(result));
    }

    explicit Player(libliui_media_player *handle) noexcept
        : handle_(handle) {}

    libliui_media_player *handle_ = nullptr;
};

} // namespace libliui::media
