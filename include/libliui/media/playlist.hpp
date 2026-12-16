#pragma once

#include <algorithm>
#include <cstdint>
#include <expected>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/media/core.hpp"
#include "libliui/media/playlist.h"

namespace libliui::media {

struct PlaylistEntry {
    std::int64_t duration_ms = -1;
    std::string path;
    std::string title;
};

struct Playlist {
    bool extended = false;
    std::vector<PlaylistEntry> entries;
};

inline std::expected<Playlist, Error>
parse_playlist(std::string_view text) {
    if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_playlist public_playlist{};
    public_playlist.struct_size = sizeof(public_playlist);
    const libliui_result result = libliui_media_playlist_parse(
        text.data(), static_cast<std::uint32_t>(text.size()),
        &public_playlist);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_playlist_destroy(&public_playlist);
        return std::unexpected(make_error(result));
    }
    Playlist output;
    output.extended = public_playlist.extended;
    output.entries.reserve(public_playlist.entry_count);
    for (std::uint32_t i = 0; i < public_playlist.entry_count; ++i) {
        const auto &entry = public_playlist.entries[i];
        PlaylistEntry converted;
        converted.duration_ms = entry.duration_ms;
        if (entry.path != nullptr) {
            converted.path.assign(entry.path, entry.path_length);
        }
        if (entry.title != nullptr) {
            converted.title.assign(entry.title, entry.title_length);
        }
        output.entries.push_back(std::move(converted));
    }
    libliui_media_playlist_destroy(&public_playlist);
    return output;
}

inline std::expected<std::string, Error>
format_playlist(const Playlist &playlist) {
    if (playlist.entries.size() >
        std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_playlist public_playlist{};
    public_playlist.struct_size = sizeof(public_playlist);
    public_playlist.extended = playlist.extended;
    public_playlist.entry_count =
        static_cast<std::uint32_t>(playlist.entries.size());
    std::vector<libliui_media_playlist_entry> entries;
    entries.reserve(playlist.entries.size());
    for (const auto &entry : playlist.entries) {
        if (entry.path.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            entry.title.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_media_playlist_entry public_entry{};
        public_entry.duration_ms = entry.duration_ms;
        public_entry.path = const_cast<char *>(entry.path.data());
        public_entry.path_length =
            static_cast<std::uint32_t>(entry.path.size());
        public_entry.title = const_cast<char *>(entry.title.data());
        public_entry.title_length =
            static_cast<std::uint32_t>(entry.title.size());
        entries.push_back(public_entry);
    }
    public_playlist.entries = entries.data();
    char *text = nullptr;
    std::uint32_t length = 0;
    const libliui_result result = libliui_media_playlist_format(
        &public_playlist, &text, &length);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_playlist_text_destroy(text);
        return std::unexpected(make_error(result));
    }
    std::string output;
    if (text != nullptr && length != 0) {
        output.assign(text, length);
    }
    libliui_media_playlist_text_destroy(text);
    return output;
}

inline std::expected<std::vector<Track>, Error>
to_tracks(const Playlist &playlist) {
    std::vector<Track> tracks;
    tracks.reserve(playlist.entries.size());
    for (const auto &entry : playlist.entries) {
        if (entry.path.empty()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        Track track;
        track.uri = entry.path;
        track.title = entry.title;
        track.duration_ms =
            entry.duration_ms > 0
                ? static_cast<std::uint32_t>(std::min<std::int64_t>(
                      entry.duration_ms,
                      std::numeric_limits<std::uint32_t>::max()))
                : 0u;
        tracks.push_back(std::move(track));
    }
    return tracks;
}

inline std::expected<Playlist, Error>
load_playlist_file(std::string_view path) {
    if (path.size() > std::numeric_limits<std::uint32_t>::max() ||
        path.find('\0') != std::string_view::npos) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    std::ifstream file{std::string(path), std::ios::binary};
    if (!file) {
        return std::unexpected(make_error(LIBLIUI_RESULT_PLATFORM));
    }
    const std::string text((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    if (file.bad()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_PLATFORM));
    }
    return parse_playlist(text);
}

inline std::expected<void, Error>
save_playlist_file(const Playlist &playlist, std::string_view path) {
    if (path.size() > std::numeric_limits<std::uint32_t>::max() ||
        path.find('\0') != std::string_view::npos) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const auto text = format_playlist(playlist);
    if (!text) {
        return std::unexpected(text.error());
    }
    std::ofstream file{std::string(path),
                       std::ios::binary | std::ios::trunc};
    if (!file) {
        return std::unexpected(make_error(LIBLIUI_RESULT_PLATFORM));
    }
    file.write(text->data(), static_cast<std::streamsize>(text->size()));
    if (!file) {
        return std::unexpected(make_error(LIBLIUI_RESULT_PLATFORM));
    }
    return {};
}

} // namespace libliui::media
