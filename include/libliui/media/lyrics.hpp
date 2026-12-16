#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/media/core.hpp"
#include "libliui/media/lyrics.h"

namespace libliui::media {

struct LyricsLine {
    std::int64_t time_ms = 0;
    std::string text;
};

struct Lyrics {
    std::string title;
    std::string artist;
    std::string album;
    std::int32_t offset_ms = 0;
    std::vector<LyricsLine> lines;

    [[nodiscard]] std::optional<std::size_t>
    line_at(std::int64_t time_ms) const noexcept {
        if (lines.empty()) {
            return std::nullopt;
        }
        std::size_t low = 0;
        std::size_t high = lines.size();
        while (low < high) {
            const std::size_t mid = low + (high - low) / 2;
            if (lines[mid].time_ms <= time_ms) {
                low = mid + 1;
            } else {
                high = mid;
            }
        }
        if (low == 0) {
            return std::nullopt;
        }
        return low - 1;
    }
};

inline std::expected<Lyrics, Error>
parse_lyrics(std::string_view lrc) {
    if (lrc.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_lyrics public_lyrics{};
    public_lyrics.struct_size = sizeof(public_lyrics);
    const libliui_result result = libliui_media_lyrics_parse(
        lrc.data(), static_cast<std::uint32_t>(lrc.size()),
        &public_lyrics);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_lyrics_destroy(&public_lyrics);
        return std::unexpected(make_error(result));
    }
    Lyrics output;
    if (public_lyrics.title != nullptr) {
        output.title.assign(public_lyrics.title,
                            public_lyrics.title_length);
    }
    if (public_lyrics.artist != nullptr) {
        output.artist.assign(public_lyrics.artist,
                             public_lyrics.artist_length);
    }
    if (public_lyrics.album != nullptr) {
        output.album.assign(public_lyrics.album,
                            public_lyrics.album_length);
    }
    output.offset_ms = public_lyrics.offset_ms;
    output.lines.reserve(public_lyrics.line_count);
    for (std::uint32_t i = 0; i < public_lyrics.line_count; ++i) {
        const auto &line = public_lyrics.lines[i];
        LyricsLine converted;
        converted.time_ms = line.time_ms;
        if (line.text != nullptr) {
            converted.text.assign(line.text, line.text_length);
        }
        output.lines.push_back(std::move(converted));
    }
    libliui_media_lyrics_destroy(&public_lyrics);
    return output;
}

} // namespace libliui::media
