// Original libliui optional media-core module: metadata and playback state
// only. It has no codec, audio output or timing dependency.

#include "libliui/media/core.h"

#include <algorithm>
#include <cstdint>
#include <new>
#include <string>
#include <utility>

struct libliui_media_core_session {
    std::string uri;
    std::string title;
    std::string artist;
    std::uint32_t duration_ms = 0;
    std::uint32_t position_ms = 0;
    libliui_media_core_playback_state state =
        LIBLIUI_MEDIA_CORE_STOPPED;
    bool has_track = false;
};

namespace {

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr || length == 0;
}

bool valid_track(const libliui_media_core_track *track) noexcept {
    return track != nullptr && track->struct_size >= sizeof(*track) &&
           valid_text(track->uri, track->uri_length) &&
           valid_text(track->title, track->title_length) &&
           valid_text(track->artist, track->artist_length) &&
           track->uri != nullptr && track->uri_length != 0;
}

} // namespace

extern "C" const char *
libliui_media_core_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported media operation";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid media state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "media/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal media error";
    }
    return "unknown media error";
}

extern "C" libliui_result
libliui_media_core_session_create(libliui_media_core_session **out_session) {
    if (out_session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_session = nullptr;
    auto *session = new (std::nothrow) libliui_media_core_session();
    if (session == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    *out_session = session;
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_media_core_session_destroy(libliui_media_core_session *session) {
    delete session;
}

extern "C" libliui_result
libliui_media_core_session_set_track(libliui_media_core_session *session,
                                     const libliui_media_core_track *track) {
    if (session == nullptr || !valid_track(track)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::string uri(track->uri, track->uri_length);
        std::string title =
            track->title_length != 0
                ? std::string(track->title, track->title_length)
                : std::string();
        std::string artist =
            track->artist_length != 0
                ? std::string(track->artist, track->artist_length)
                : std::string();
        session->uri = std::move(uri);
        session->title = std::move(title);
        session->artist = std::move(artist);
        session->duration_ms = track->duration_ms;
        session->position_ms = 0;
        session->state = LIBLIUI_MEDIA_CORE_STOPPED;
        session->has_track = true;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_core_session_clear(libliui_media_core_session *session) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    session->uri.clear();
    session->title.clear();
    session->artist.clear();
    session->duration_ms = 0;
    session->position_ms = 0;
    session->state = LIBLIUI_MEDIA_CORE_STOPPED;
    session->has_track = false;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_play(libliui_media_core_session *session) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!session->has_track) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (session->state == LIBLIUI_MEDIA_CORE_ENDED) {
        session->position_ms = 0;
    }
    session->state = LIBLIUI_MEDIA_CORE_PLAYING;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_pause(libliui_media_core_session *session) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!session->has_track ||
        session->state != LIBLIUI_MEDIA_CORE_PLAYING) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    session->state = LIBLIUI_MEDIA_CORE_PAUSED;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_stop(libliui_media_core_session *session) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    session->position_ms = 0;
    session->state = LIBLIUI_MEDIA_CORE_STOPPED;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_finish(libliui_media_core_session *session) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!session->has_track) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    session->position_ms = session->duration_ms;
    session->state = LIBLIUI_MEDIA_CORE_ENDED;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_seek(libliui_media_core_session *session,
                                std::uint32_t position_ms) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!session->has_track) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    session->position_ms = std::min(position_ms, session->duration_ms);
    if (session->state == LIBLIUI_MEDIA_CORE_ENDED &&
        session->position_ms < session->duration_ms) {
        session->state = LIBLIUI_MEDIA_CORE_PAUSED;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_has_track(
    const libliui_media_core_session *session, bool *out_has_track) {
    if (session == nullptr || out_has_track == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_has_track = session->has_track;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_get_state(
    const libliui_media_core_session *session, std::uint32_t *out_state) {
    if (session == nullptr || out_state == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_state = static_cast<std::uint32_t>(session->state);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_get_position(
    const libliui_media_core_session *session,
    std::uint32_t *out_position_ms) {
    if (session == nullptr || out_position_ms == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_position_ms = session->position_ms;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_core_session_get_duration(
    const libliui_media_core_session *session,
    std::uint32_t *out_duration_ms) {
    if (session == nullptr || out_duration_ms == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_duration_ms = session->duration_ms;
    return LIBLIUI_RESULT_OK;
}
