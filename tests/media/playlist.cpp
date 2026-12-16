#include <cstdint>
#include <cstdio>
#include <string>

#include "libliui/media/playlist.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    const std::string sample =
        "\xEF\xBB\xBF#EXTM3U\r\n"
        "#EXTINF:180,Artist - Song\r\n"
        "music/song.flac\r\n"
        "# comment\r\n"
        "#EXTINF:-1,Stream\r\n"
        "https://example.com/stream\r\n"
        "plain.mp3\r\n";
    const auto parsed = libliui::media::parse_playlist(sample);
    check(parsed.has_value(), "parse playlist");
    if (parsed) {
        check(parsed->extended, "extended header");
        check(parsed->entries.size() == 3, "playlist entries");
        if (parsed->entries.size() == 3) {
            check(parsed->entries[0].duration_ms == 180000 &&
                      parsed->entries[0].path == "music/song.flac" &&
                      parsed->entries[0].title == "Artist - Song",
                  "first entry");
            check(parsed->entries[1].duration_ms == -1 &&
                      parsed->entries[1].path ==
                          "https://example.com/stream" &&
                      parsed->entries[1].title == "Stream",
                  "stream entry");
            check(parsed->entries[2].duration_ms == -1 &&
                      parsed->entries[2].path == "plain.mp3" &&
                      parsed->entries[2].title.empty(),
                  "plain path entry");
        }
        const auto formatted = libliui::media::format_playlist(*parsed);
        check(formatted.has_value(), "format playlist");
        if (formatted) {
            check(formatted->starts_with("#EXTM3U\n") &&
                      formatted->find("#EXTINF:180,Artist - Song\n"
                                       "music/song.flac\n") !=
                          std::string::npos,
                  "formatted playlist");
            const auto roundtrip =
                libliui::media::parse_playlist(*formatted);
            check(roundtrip.has_value() &&
                      roundtrip->entries.size() == 3 &&
                      roundtrip->entries[0].duration_ms == 180000 &&
                      roundtrip->entries[1].title == "Stream",
                  "playlist roundtrip");
        }
        const auto tracks = libliui::media::to_tracks(*parsed);
        check(tracks.has_value() && tracks->size() == 3 &&
                  (*tracks)[0].uri == "music/song.flac" &&
                  (*tracks)[0].title == "Artist - Song" &&
                  (*tracks)[0].duration_ms == 180000 &&
                  (*tracks)[1].duration_ms == 0 &&
                  (*tracks)[2].title.empty(),
              "playlist to tracks");
    }
    const auto fractional =
        libliui::media::parse_playlist("#EXTINF:12.5,Short\nshort.mp3\n");
    check(fractional.has_value() && fractional->entries.size() == 1 &&
              fractional->entries[0].duration_ms == 12500,
          "fractional duration");
    libliui_media_playlist raw{};
    raw.struct_size = sizeof(raw);
    check(libliui_media_playlist_parse(
              sample.data(), static_cast<std::uint32_t>(sample.size()),
              &raw) == LIBLIUI_RESULT_OK &&
              raw.entry_count == 3,
          "C ABI parse");
    char *text = nullptr;
    std::uint32_t length = 0;
    check(libliui_media_playlist_format(&raw, &text, &length) ==
                  LIBLIUI_RESULT_OK &&
              text != nullptr && length > 0,
          "C ABI format");
    libliui_media_playlist_text_destroy(text);
    libliui_media_core_track *tracks = nullptr;
    std::uint32_t track_count = 0;
    check(libliui_media_playlist_to_tracks(&raw, &tracks, &track_count) ==
                  LIBLIUI_RESULT_OK &&
              tracks != nullptr && track_count == 3 &&
              tracks[0].uri != nullptr &&
              std::string(tracks[0].uri) == "music/song.flac" &&
              tracks[0].duration_ms == 180000,
          "C ABI playlist to tracks");
    libliui_media_playlist_tracks_destroy(tracks, track_count);
    libliui_media_playlist_destroy(&raw);
    return failures == 0 ? 0 : 1;
}
