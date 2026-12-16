#include <cstdint>
#include <cstdio>
#include <string>

#include "libliui/media/lyrics.hpp"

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
    const std::string lrc =
        "\xEF\xBB\xBF[ti:Test Song]\r\n"
        "[ar:Artist]\r\n"
        "[al:Album]\r\n"
        "[offset:500]\r\n"
        "[00:01.00]First\r\n"
        "[00:02.50][00:04.00]Repeat\r\n"
        "[00:03.00] Third\r\n";
    const auto lyrics = libliui::media::parse_lyrics(lrc);
    check(lyrics.has_value(), "parse lyrics");
    if (lyrics) {
        check(lyrics->title == "Test Song" &&
                  lyrics->artist == "Artist" &&
                  lyrics->album == "Album" &&
                  lyrics->offset_ms == 500,
              "lyrics metadata");
        check(lyrics->lines.size() == 4, "lyrics line count");
        if (lyrics->lines.size() == 4) {
            check(lyrics->lines[0].time_ms == 500 &&
                      lyrics->lines[0].text == "First",
                  "offset first line");
            check(lyrics->lines[1].time_ms == 2000 &&
                      lyrics->lines[1].text == "Repeat",
                  "multi-timestamp line");
            check(lyrics->lines[2].time_ms == 2500 &&
                      lyrics->lines[2].text == "Third",
                  "trimmed third line");
            check(lyrics->lines[3].time_ms == 3500 &&
                      lyrics->lines[3].text == "Repeat",
                  "sorted multi-timestamp");
        }
        check(!lyrics->line_at(0).has_value(), "before first line");
        check(lyrics->line_at(500) == 0, "line at first");
        check(lyrics->line_at(3000) == 2, "line at third");
        check(lyrics->line_at(5000) == 3, "line at last");
    }
    libliui_media_lyrics raw{};
    raw.struct_size = sizeof(raw);
    check(libliui_media_lyrics_parse(
              lrc.data(), static_cast<std::uint32_t>(lrc.size()), &raw) ==
              LIBLIUI_RESULT_OK,
          "C ABI parse");
    std::uint32_t index = 0;
    check(libliui_media_lyrics_line_at(&raw, 3000, &index) ==
                  LIBLIUI_RESULT_OK &&
              index == 2,
          "C ABI line at");
    libliui_media_lyrics_destroy(&raw);
    const auto skipped = libliui::media::parse_lyrics("[00:99.00]bad");
    check(skipped.has_value() && skipped->lines.empty(),
          "out-of-range seconds is skipped");
    return failures == 0 ? 0 : 1;
}
