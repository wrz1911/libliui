#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <string_view>

#include "libliui/media/core.hpp"
#include "libliui/media/net.h"

namespace libliui::media {

inline Error make_net_error(libliui_result code) noexcept {
    return Error{
        code,
        std::string_view{libliui_media_net_result_message(code)}};
}

struct RemoteProviderQuery {
    std::string_view endpoint;
    std::string_view query;
    std::string_view headers;
    std::uint32_t timeout_ms = 0;
    bool follow_redirects = false;
};

namespace detail {

struct RemoteProviderState {
    const std::function<void(const Track &)> *callback = nullptr;
};

inline void LIBLIUI_CALL remote_provider_track_bridge(
    void *userdata, const libliui_media_core_track *track) {
    auto *state = static_cast<RemoteProviderState *>(userdata);
    if (state == nullptr || state->callback == nullptr || track == nullptr) {
        return;
    }
    Track local;
    if (track->uri != nullptr) {
        local.uri.assign(track->uri, track->uri_length);
    }
    if (track->title != nullptr) {
        local.title.assign(track->title, track->title_length);
    }
    if (track->artist != nullptr) {
        local.artist.assign(track->artist, track->artist_length);
    }
    local.duration_ms = track->duration_ms;
    (*state->callback)(local);
}

inline bool fits_u32(std::string_view value) noexcept {
    return value.size() <= std::numeric_limits<std::uint32_t>::max();
}

} // namespace detail

inline std::expected<void, Error>
search_remote_provider(
    const RemoteProviderQuery &query,
    std::function<void(const Track &)> callback) {
    if (query.endpoint.empty() || !callback ||
        !detail::fits_u32(query.endpoint) ||
        !detail::fits_u32(query.query) ||
        !detail::fits_u32(query.headers)) {
        return std::unexpected(
            make_net_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_net_query public_query{};
    public_query.struct_size = sizeof(public_query);
    public_query.endpoint = query.endpoint.data();
    public_query.endpoint_length =
        static_cast<std::uint32_t>(query.endpoint.size());
    public_query.query =
        query.query.empty() ? nullptr : query.query.data();
    public_query.query_length =
        static_cast<std::uint32_t>(query.query.size());
    public_query.headers =
        query.headers.empty() ? nullptr : query.headers.data();
    public_query.headers_length =
        static_cast<std::uint32_t>(query.headers.size());
    public_query.timeout_ms = query.timeout_ms;
    public_query.follow_redirects = query.follow_redirects;
    detail::RemoteProviderState state{.callback = &callback};
    const libliui_result result = libliui_media_net_search(
        &public_query, &detail::remote_provider_track_bridge, &state);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_net_error(result));
    }
    return {};
}

} // namespace libliui::media
