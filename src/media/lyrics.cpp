#include "libliui/media/lyrics.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct RawLine {
    std::int64_t time_ms = 0;
    std::string text;
};

struct ParsedLyrics {
    std::string title;
    std::string artist;
    std::string album;
    std::int32_t offset_ms = 0;
    std::vector<RawLine> lines;
};

std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() &&
           (text.front() == ' ' || text.front() == '\t' ||
            text.front() == '\r' || text.front() == '\n')) {
        text.remove_prefix(1);
    }
    while (!text.empty() &&
           (text.back() == ' ' || text.back() == '\t' ||
            text.back() == '\r' || text.back() == '\n')) {
        text.remove_suffix(1);
    }
    return text;
}

char ascii_lower(char ch) noexcept {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
}

bool starts_with_ci(std::string_view text, std::string_view prefix) noexcept {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (ascii_lower(text[i]) != ascii_lower(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool parse_unsigned(std::string_view text, std::uint64_t &out) {
    if (text.empty()) {
        return false;
    }
    const auto result = std::from_chars(
        text.data(), text.data() + text.size(), out);
    return result.ec == std::errc{} &&
           result.ptr == text.data() + text.size();
}

bool parse_signed(std::string_view text, std::int64_t &out) {
    if (text.empty()) {
        return false;
    }
    const auto result = std::from_chars(
        text.data(), text.data() + text.size(), out);
    return result.ec == std::errc{} &&
           result.ptr == text.data() + text.size();
}

bool parse_time_tag(std::string_view tag, std::int64_t &out) {
    tag = trim(tag);
    const std::size_t first_colon = tag.find(':');
    if (first_colon == std::string_view::npos) {
        return false;
    }
    const std::string_view minutes = tag.substr(0, first_colon);
    std::string_view rest = tag.substr(first_colon + 1);
    std::string_view seconds = rest;
    std::string_view fraction;
    const std::size_t separator = rest.find_first_of(".:");
    if (separator != std::string_view::npos) {
        seconds = rest.substr(0, separator);
        fraction = rest.substr(separator + 1);
    }
    std::uint64_t minutes_value = 0;
    std::uint64_t seconds_value = 0;
    if (!parse_unsigned(minutes, minutes_value) ||
        !parse_unsigned(seconds, seconds_value) || seconds_value > 59 ||
        fraction.size() > 3) {
        return false;
    }
    std::uint64_t fraction_value = 0;
    if (!fraction.empty()) {
        if (!parse_unsigned(fraction, fraction_value)) {
            return false;
        }
        if (fraction.size() == 1) {
            fraction_value *= 100;
        } else if (fraction.size() == 2) {
            fraction_value *= 10;
        }
    }
    const std::uint64_t total =
        minutes_value * 60000u + seconds_value * 1000u + fraction_value;
    if (total > static_cast<std::uint64_t>(
                    std::numeric_limits<std::int64_t>::max())) {
        return false;
    }
    out = static_cast<std::int64_t>(total);
    return true;
}

ParsedLyrics parse_lrc(std::string_view text) {
    ParsedLyrics parsed;
    bool first_line = true;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::string_view raw =
            end == std::string_view::npos
                ? text.substr(start)
                : text.substr(start, end - start);
        std::string_view line = raw;
        if (first_line && line.starts_with("\xEF\xBB\xBF")) {
            line.remove_prefix(3);
        }
        first_line = false;
        line = trim(line);
        std::size_t pos = 0;
        std::vector<std::int64_t> times;
        while (pos < line.size() && line[pos] == '[') {
            const std::size_t close = line.find(']', pos + 1);
            if (close == std::string_view::npos) {
                break;
            }
            const std::string_view tag =
                line.substr(pos + 1, close - pos - 1);
            const std::size_t colon = tag.find(':');
            if (colon != std::string_view::npos) {
                const std::string_view key = tag.substr(0, colon);
                const std::string_view value =
                    trim(tag.substr(colon + 1));
                if (starts_with_ci(key, "ti")) {
                    parsed.title = value;
                } else if (starts_with_ci(key, "ar")) {
                    parsed.artist = value;
                } else if (starts_with_ci(key, "al")) {
                    parsed.album = value;
                } else if (starts_with_ci(key, "offset")) {
                    std::int64_t offset = 0;
                    if (parse_signed(value, offset) &&
                        offset >= std::numeric_limits<std::int32_t>::min() &&
                        offset <= std::numeric_limits<std::int32_t>::max()) {
                        parsed.offset_ms =
                            static_cast<std::int32_t>(offset);
                    }
                } else {
                    std::int64_t time = 0;
                    if (parse_time_tag(tag, time)) {
                        times.push_back(time);
                    }
                }
            } else {
                std::int64_t time = 0;
                if (parse_time_tag(tag, time)) {
                    times.push_back(time);
                }
            }
            pos = close + 1;
        }
        if (!times.empty()) {
            const std::string_view content = trim(line.substr(pos));
            for (const std::int64_t time : times) {
                parsed.lines.push_back(
                    RawLine{time, std::string(content)});
            }
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    for (RawLine &line : parsed.lines) {
        line.time_ms = std::max<std::int64_t>(
            0, line.time_ms - parsed.offset_ms);
    }
    std::stable_sort(parsed.lines.begin(), parsed.lines.end(),
                     [](const RawLine &a, const RawLine &b) {
                         return a.time_ms < b.time_ms;
                     });
    return parsed;
}

char *duplicate_text(std::string_view text) {
    if (text.empty()) {
        return nullptr;
    }
    auto *out = static_cast<char *>(std::malloc(text.size() + 1));
    if (out == nullptr) {
        return nullptr;
    }
    std::memcpy(out, text.data(), text.size());
    out[text.size()] = '\0';
    return out;
}

void clear_lyrics(libliui_media_lyrics &lyrics) noexcept {
    std::free(lyrics.title);
    std::free(lyrics.artist);
    std::free(lyrics.album);
    for (std::uint32_t i = 0; i < lyrics.line_count; ++i) {
        std::free(lyrics.lines[i].text);
    }
    std::free(lyrics.lines);
    lyrics = libliui_media_lyrics{};
    lyrics.struct_size = sizeof(lyrics);
}

} // namespace

extern "C" libliui_result
libliui_media_lyrics_parse(const char *lrc, std::uint32_t lrc_length,
                           libliui_media_lyrics *out_lyrics) {
    if (out_lyrics == nullptr ||
        out_lyrics->struct_size < sizeof(*out_lyrics) ||
        (lrc == nullptr && lrc_length != 0)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_lyrics(*out_lyrics);
    try {
        const std::string_view text =
            lrc != nullptr ? std::string_view(lrc, lrc_length)
                           : std::string_view{};
        const ParsedLyrics parsed = parse_lrc(text);
        libliui_media_lyrics lyrics{};
        lyrics.struct_size = sizeof(lyrics);
        lyrics.offset_ms = parsed.offset_ms;
        lyrics.title = duplicate_text(parsed.title);
        lyrics.title_length = static_cast<std::uint32_t>(parsed.title.size());
        lyrics.artist = duplicate_text(parsed.artist);
        lyrics.artist_length =
            static_cast<std::uint32_t>(parsed.artist.size());
        lyrics.album = duplicate_text(parsed.album);
        lyrics.album_length =
            static_cast<std::uint32_t>(parsed.album.size());
        if ((!parsed.title.empty() && lyrics.title == nullptr) ||
            (!parsed.artist.empty() && lyrics.artist == nullptr) ||
            (!parsed.album.empty() && lyrics.album == nullptr) ||
            parsed.lines.size() > std::numeric_limits<std::uint32_t>::max()) {
            clear_lyrics(lyrics);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        if (!parsed.lines.empty()) {
            lyrics.lines = static_cast<libliui_media_lyrics_line *>(
                std::calloc(parsed.lines.size(),
                            sizeof(libliui_media_lyrics_line)));
            if (lyrics.lines == nullptr) {
                clear_lyrics(lyrics);
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
        }
        lyrics.line_count =
            static_cast<std::uint32_t>(parsed.lines.size());
        for (std::uint32_t i = 0; i < lyrics.line_count; ++i) {
            const RawLine &source = parsed.lines[i];
            lyrics.lines[i].time_ms = source.time_ms;
            lyrics.lines[i].text = duplicate_text(source.text);
            lyrics.lines[i].text_length =
                static_cast<std::uint32_t>(source.text.size());
            if (!source.text.empty() && lyrics.lines[i].text == nullptr) {
                clear_lyrics(lyrics);
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
        }
        *out_lyrics = lyrics;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        clear_lyrics(*out_lyrics);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        clear_lyrics(*out_lyrics);
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_lyrics_destroy(libliui_media_lyrics *lyrics) {
    if (lyrics != nullptr) {
        clear_lyrics(*lyrics);
    }
}

extern "C" libliui_result
libliui_media_lyrics_line_at(const libliui_media_lyrics *lyrics,
                             std::int64_t time_ms,
                             std::uint32_t *out_index) {
    if (lyrics == nullptr || out_index == nullptr ||
        lyrics->struct_size < sizeof(*lyrics)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (lyrics->line_count == 0 || lyrics->lines == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    std::uint32_t low = 0;
    std::uint32_t high = lyrics->line_count;
    while (low < high) {
        const std::uint32_t mid = low + (high - low) / 2;
        if (lyrics->lines[mid].time_ms <= time_ms) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    if (low == 0) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    *out_index = low - 1;
    return LIBLIUI_RESULT_OK;
}
