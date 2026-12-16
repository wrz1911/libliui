#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>

#include "libliui/media/core.hpp"
#include "libliui/media/metadata.h"

namespace libliui::media {

struct MediaMetadata {
    std::string title;
    std::string artist;
    std::string album;
    std::string genre;
    std::uint32_t year = 0;
    std::uint32_t track = 0;
    std::uint32_t duration_ms = 0;
    std::uint32_t bitrate_kbps = 0;
    std::uint32_t sample_rate = 0;
    std::uint32_t channels = 0;
};

inline std::expected<MediaMetadata, Error>
read_metadata(std::string_view path) {
    if (path.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_metadata public_metadata{};
    public_metadata.struct_size = sizeof(public_metadata);
    const libliui_result result = libliui_media_metadata_read(
        path.data(), static_cast<std::uint32_t>(path.size()),
        &public_metadata);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_metadata_destroy(&public_metadata);
        return std::unexpected(make_error(result));
    }
    MediaMetadata output;
    if (public_metadata.title != nullptr) {
        output.title.assign(public_metadata.title,
                            public_metadata.title_length);
    }
    if (public_metadata.artist != nullptr) {
        output.artist.assign(public_metadata.artist,
                             public_metadata.artist_length);
    }
    if (public_metadata.album != nullptr) {
        output.album.assign(public_metadata.album,
                            public_metadata.album_length);
    }
    if (public_metadata.genre != nullptr) {
        output.genre.assign(public_metadata.genre,
                            public_metadata.genre_length);
    }
    output.year = public_metadata.year;
    output.track = public_metadata.track;
    output.duration_ms = public_metadata.duration_ms;
    output.bitrate_kbps = public_metadata.bitrate_kbps;
    output.sample_rate = public_metadata.sample_rate;
    output.channels = public_metadata.channels;
    libliui_media_metadata_destroy(&public_metadata);
    return output;
}

} // namespace libliui::media
