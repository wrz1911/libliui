#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>
#include <functional>

#include "libliui/media/core.hpp"
#include "libliui/media/local.h"

namespace libliui::media {

inline Error make_local_error(libliui_result code) noexcept {
    return Error{code,
                 std::string_view{libliui_media_local_result_message(code)}};
}

struct LocalTrack {
    std::string path;
    Track track;
};

namespace detail {

struct LocalScanState {
    const std::function<void(const LocalTrack &)> *callback = nullptr;
};

inline void LIBLIUI_CALL local_track_bridge(
    void *userdata, const char *path, std::uint32_t path_length,
    const libliui_media_core_track *track) {
    auto *state = static_cast<LocalScanState *>(userdata);
    if (state == nullptr || state->callback == nullptr || path == nullptr ||
        track == nullptr) {
        return;
    }
    LocalTrack local;
    local.path.assign(path, path_length);
    if (track->uri != nullptr) {
        local.track.uri.assign(track->uri, track->uri_length);
    }
    if (track->title != nullptr) {
        local.track.title.assign(track->title, track->title_length);
    }
    if (track->artist != nullptr) {
        local.track.artist.assign(track->artist, track->artist_length);
    }
    local.track.duration_ms = track->duration_ms;
    (*state->callback)(local);
}

} // namespace detail

inline std::expected<void, Error>
scan_local_media(std::string_view directory, bool recursive,
                 std::function<void(const LocalTrack &)> callback) {
    if (directory.empty() || !callback ||
        directory.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_local_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    detail::LocalScanState state{.callback = &callback};
    const libliui_result result = libliui_media_local_scan(
        directory.data(), static_cast<std::uint32_t>(directory.size()),
        recursive, &detail::local_track_bridge, &state);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_local_error(result));
    }
    return {};
}

} // namespace libliui::media
