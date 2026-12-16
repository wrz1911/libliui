#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <string_view>

#include "libliui/media/core.hpp"
#include "libliui/media/providers.h"

namespace libliui::media {

inline Error make_providers_error(libliui_result code) noexcept {
    return Error{
        code,
        std::string_view{libliui_media_providers_result_message(code)}};
}

struct ProviderTrack {
    std::string path;
    Track track;
};

struct LocalProviderQuery {
    std::string_view directory;
    std::string_view query;
    bool recursive = false;
};

namespace detail {

struct ProviderSearchState {
    const std::function<void(const ProviderTrack &)> *callback = nullptr;
};

inline void LIBLIUI_CALL provider_track_bridge(
    void *userdata, const char *path, std::uint32_t path_length,
    const libliui_media_core_track *track) {
    auto *state = static_cast<ProviderSearchState *>(userdata);
    if (state == nullptr || state->callback == nullptr || path == nullptr ||
        track == nullptr) {
        return;
    }
    ProviderTrack local;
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
search_local_provider(
    const LocalProviderQuery &query,
    std::function<void(const ProviderTrack &)> callback) {
    if (query.directory.empty() || !callback ||
        query.directory.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        query.query.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_providers_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_providers_local_query public_query{};
    public_query.struct_size = sizeof(public_query);
    public_query.directory = query.directory.data();
    public_query.directory_length =
        static_cast<std::uint32_t>(query.directory.size());
    public_query.query =
        query.query.empty() ? nullptr : query.query.data();
    public_query.query_length =
        static_cast<std::uint32_t>(query.query.size());
    public_query.recursive = query.recursive;
    detail::ProviderSearchState state{.callback = &callback};
    const libliui_result result = libliui_media_providers_local_search(
        &public_query, &detail::provider_track_bridge, &state);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_providers_error(result));
    }
    return {};
}

} // namespace libliui::media
