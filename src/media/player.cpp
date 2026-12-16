// Original libliui optional queue/state player built atop media_core.

#include "libliui/media/player.h"

#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

struct StoredTrack {
    std::string uri;
    std::string title;
    std::string artist;
    std::uint32_t duration_ms = 0;
};

struct libliui_media_player {
    libliui_media_core_session *session = nullptr;
    std::vector<StoredTrack> queue;
    std::uint32_t current_index = 0;
    bool has_current = false;
    std::uint32_t repeat_mode = LIBLIUI_MEDIA_PLAYER_REPEAT_OFF;

    ~libliui_media_player() {
        if (session != nullptr) {
            libliui_media_core_session_destroy(session);
        }
    }
};

namespace {

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return (text != nullptr && length != 0) || (text == nullptr && length == 0);
}

bool read_track(const libliui_media_core_track &track,
                StoredTrack &output) {
    if (track.struct_size < sizeof(track) || track.uri == nullptr ||
        track.uri_length == 0 ||
        !valid_text(track.title, track.title_length) ||
        !valid_text(track.artist, track.artist_length) ||
        std::memchr(track.uri, '\0', track.uri_length) != nullptr ||
        (track.title_length != 0 &&
         std::memchr(track.title, '\0', track.title_length) != nullptr) ||
        (track.artist_length != 0 &&
         std::memchr(track.artist, '\0', track.artist_length) != nullptr)) {
        return false;
    }
    output.uri.assign(track.uri, track.uri_length);
    if (track.title_length != 0) {
        output.title.assign(track.title, track.title_length);
    }
    if (track.artist_length != 0) {
        output.artist.assign(track.artist, track.artist_length);
    }
    output.duration_ms = track.duration_ms;
    return true;
}

libliui_media_core_track public_track(const StoredTrack &track) {
    libliui_media_core_track result{};
    result.struct_size = sizeof(result);
    result.uri = track.uri.data();
    result.uri_length = static_cast<std::uint32_t>(track.uri.size());
    result.title = track.title.empty() ? nullptr : track.title.data();
    result.title_length =
        static_cast<std::uint32_t>(track.title.size());
    result.artist = track.artist.empty() ? nullptr : track.artist.data();
    result.artist_length =
        static_cast<std::uint32_t>(track.artist.size());
    result.duration_ms = track.duration_ms;
    return result;
}

libliui_result apply_index(libliui_media_player *player, std::uint32_t index,
                           bool play) {
    if (player->session == nullptr ||
        index >= player->queue.size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_media_core_track track =
        public_track(player->queue[index]);
    libliui_result result =
        libliui_media_core_session_set_track(player->session, &track);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    player->current_index = index;
    player->has_current = true;
    if (play) {
        result = libliui_media_core_session_play(player->session);
    }
    return result;
}

} // namespace

extern "C" const char *
libliui_media_player_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported player operation";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid player state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "player/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal player error";
    }
    return "unknown player error";
}

extern "C" libliui_result
libliui_media_player_create(libliui_media_player **out_player) {
    if (out_player == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        auto player = std::make_unique<libliui_media_player>();
        const libliui_result result =
            libliui_media_core_session_create(&player->session);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        *out_player = player.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_player_destroy(libliui_media_player *player) {
    delete player;
}

extern "C" libliui_result
libliui_media_player_set_queue(libliui_media_player *player,
                               const libliui_media_core_track *tracks,
                               std::uint32_t count) {
    if (player == nullptr || (count != 0 && tracks == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::vector<StoredTrack> queue;
        queue.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            StoredTrack track;
            if (!read_track(tracks[i], track)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            queue.push_back(std::move(track));
        }
        libliui_result result =
            libliui_media_core_session_clear(player->session);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        player->queue = std::move(queue);
        player->current_index = 0;
        player->has_current = false;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_player_clear(libliui_media_player *player) {
    if (player == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_result result =
        libliui_media_core_session_clear(player->session);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    player->queue.clear();
    player->current_index = 0;
    player->has_current = false;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_player_get_queue_count(const libliui_media_player *player,
                                     std::uint32_t *out_count) {
    if (player == nullptr || out_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_count = static_cast<std::uint32_t>(player->queue.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_player_get_current_index(const libliui_media_player *player,
                                       std::uint32_t *out_index,
                                       bool *out_has_index) {
    if (player == nullptr || out_index == nullptr ||
        out_has_index == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_has_index = player->has_current;
    *out_index = player->has_current ? player->current_index : 0;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_player_play_index(libliui_media_player *player,
                                std::uint32_t index) {
    if (player == nullptr || index >= player->queue.size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return apply_index(player, index, true);
}

extern "C" libliui_result
libliui_media_player_play(libliui_media_player *player) {
    if (player == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!player->has_current) {
        if (player->queue.empty()) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        return apply_index(player, 0, true);
    }
    return libliui_media_core_session_play(player->session);
}

extern "C" libliui_result
libliui_media_player_pause(libliui_media_player *player) {
    if (player == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_media_core_session_pause(player->session);
}

extern "C" libliui_result
libliui_media_player_stop(libliui_media_player *player) {
    if (player == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_media_core_session_stop(player->session);
}

extern "C" libliui_result
libliui_media_player_finish(libliui_media_player *player) {
    if (player == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_result result =
        libliui_media_core_session_finish(player->session);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    std::uint32_t state = 0;
    result = libliui_media_core_session_get_state(player->session, &state);
    if (result != LIBLIUI_RESULT_OK ||
        state != LIBLIUI_MEDIA_CORE_ENDED) {
        return result;
    }
    if (player->repeat_mode == LIBLIUI_MEDIA_PLAYER_REPEAT_ONE) {
        return apply_index(player, player->current_index, true);
    }
    if (player->repeat_mode == LIBLIUI_MEDIA_PLAYER_REPEAT_ALL &&
        !player->queue.empty()) {
        const std::uint32_t next =
            (player->current_index + 1) %
            static_cast<std::uint32_t>(player->queue.size());
        return apply_index(player, next, true);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_player_seek(libliui_media_player *player,
                          std::uint32_t position_ms) {
    if (player == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_media_core_session_seek(player->session, position_ms);
}

extern "C" libliui_result
libliui_media_player_next(libliui_media_player *player) {
    if (player == nullptr || !player->has_current ||
        player->queue.empty()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    std::uint32_t index = player->current_index + 1;
    if (index >= player->queue.size()) {
        if (player->repeat_mode != LIBLIUI_MEDIA_PLAYER_REPEAT_ALL) {
            return LIBLIUI_RESULT_OK;
        }
        index = 0;
    }
    return apply_index(player, index, true);
}

extern "C" libliui_result
libliui_media_player_previous(libliui_media_player *player) {
    if (player == nullptr || !player->has_current ||
        player->queue.empty()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    std::uint32_t index = player->current_index;
    if (index == 0) {
        if (player->repeat_mode != LIBLIUI_MEDIA_PLAYER_REPEAT_ALL) {
            return LIBLIUI_RESULT_OK;
        }
        index = static_cast<std::uint32_t>(player->queue.size() - 1);
    } else {
        --index;
    }
    return apply_index(player, index, true);
}

extern "C" libliui_result
libliui_media_player_set_repeat(libliui_media_player *player,
                                std::uint32_t repeat_mode) {
    if (player == nullptr ||
        (repeat_mode != LIBLIUI_MEDIA_PLAYER_REPEAT_OFF &&
         repeat_mode != LIBLIUI_MEDIA_PLAYER_REPEAT_ALL &&
         repeat_mode != LIBLIUI_MEDIA_PLAYER_REPEAT_ONE)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    player->repeat_mode = repeat_mode;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_player_get_repeat(const libliui_media_player *player,
                                std::uint32_t *out_repeat_mode) {
    if (player == nullptr || out_repeat_mode == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_repeat_mode = player->repeat_mode;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_player_get_state(const libliui_media_player *player,
                               std::uint32_t *out_state) {
    if (player == nullptr || out_state == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_media_core_session_get_state(player->session, out_state);
}

extern "C" libliui_result
libliui_media_player_get_position(const libliui_media_player *player,
                                  std::uint32_t *out_position_ms) {
    if (player == nullptr || out_position_ms == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_media_core_session_get_position(player->session,
                                                   out_position_ms);
}

extern "C" libliui_result
libliui_media_player_get_duration(const libliui_media_player *player,
                                  std::uint32_t *out_duration_ms) {
    if (player == nullptr || out_duration_ms == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return libliui_media_core_session_get_duration(player->session,
                                                   out_duration_ms);
}
