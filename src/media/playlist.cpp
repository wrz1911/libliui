#include "libliui/media/playlist.h"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct RawEntry {
    std::int64_t duration_ms = -1;
    std::string path;
    std::string title;
};

struct ParsedPlaylist {
    bool extended = false;
    std::vector<RawEntry> entries;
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

std::int64_t parse_duration(std::string_view text) {
    const std::string owned(text);
    char *end = nullptr;
    errno = 0;
    const double seconds = std::strtod(owned.c_str(), &end);
    if (end == owned.c_str() || *end != '\0' || !std::isfinite(seconds) ||
        seconds < 0.0) {
        return -1;
    }
    const double milliseconds = seconds * 1000.0;
    if (milliseconds >=
        static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
        return -1;
    }
    return static_cast<std::int64_t>(std::llround(milliseconds));
}

ParsedPlaylist parse_m3u(std::string_view text) {
    ParsedPlaylist playlist;
    bool first_line = true;
    std::size_t start = 0;
    std::int64_t pending_duration = -1;
    std::string pending_title;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        std::string_view line =
            end == std::string_view::npos
                ? text.substr(start)
                : text.substr(start, end - start);
        if (first_line && line.starts_with("\xEF\xBB\xBF")) {
            line.remove_prefix(3);
        }
        first_line = false;
        line = trim(line);
        if (!line.empty()) {
            if (line.starts_with("#EXTM3U")) {
                playlist.extended = true;
            } else if (line.starts_with("#EXTINF:")) {
                const std::string_view content = line.substr(8);
                const std::size_t comma = content.find(',');
                pending_duration = parse_duration(
                    trim(comma == std::string_view::npos
                             ? content
                             : content.substr(0, comma)));
                pending_title =
                    comma == std::string_view::npos
                        ? std::string{}
                        : std::string(trim(content.substr(comma + 1)));
            } else if (!line.starts_with("#")) {
                RawEntry entry;
                entry.duration_ms = pending_duration;
                entry.path = std::string(line);
                entry.title = std::move(pending_title);
                playlist.entries.push_back(std::move(entry));
                pending_duration = -1;
                pending_title.clear();
            }
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return playlist;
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

void clear_playlist(libliui_media_playlist &playlist) noexcept {
    for (std::uint32_t i = 0; i < playlist.entry_count; ++i) {
        std::free(playlist.entries[i].path);
        std::free(playlist.entries[i].title);
    }
    std::free(playlist.entries);
    playlist = libliui_media_playlist{};
    playlist.struct_size = sizeof(playlist);
}

std::string format_duration(std::int64_t duration_ms) {
    if (duration_ms < 0) {
        return "-1";
    }
    const std::int64_t seconds = duration_ms / 1000;
    const std::int64_t remainder = duration_ms % 1000;
    if (remainder == 0) {
        return std::to_string(seconds);
    }
    std::string fraction = std::to_string(remainder + 1000).substr(1);
    while (!fraction.empty() && fraction.back() == '0') {
        fraction.pop_back();
    }
    return std::to_string(seconds) + "." + fraction;
}

} // namespace

extern "C" libliui_result
libliui_media_playlist_parse(const char *text, std::uint32_t text_length,
                             libliui_media_playlist *out_playlist) {
    if (out_playlist == nullptr ||
        out_playlist->struct_size < sizeof(*out_playlist) ||
        (text == nullptr && text_length != 0)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_playlist(*out_playlist);
    try {
        const std::string_view view =
            text != nullptr ? std::string_view(text, text_length)
                            : std::string_view{};
        const ParsedPlaylist parsed = parse_m3u(view);
        libliui_media_playlist playlist{};
        playlist.struct_size = sizeof(playlist);
        playlist.extended = parsed.extended;
        if (parsed.entries.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        if (!parsed.entries.empty()) {
            playlist.entries = static_cast<libliui_media_playlist_entry *>(
                std::calloc(parsed.entries.size(),
                            sizeof(libliui_media_playlist_entry)));
            if (playlist.entries == nullptr) {
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
        }
        playlist.entry_count =
            static_cast<std::uint32_t>(parsed.entries.size());
        for (std::uint32_t i = 0; i < playlist.entry_count; ++i) {
            const RawEntry &source = parsed.entries[i];
            playlist.entries[i].duration_ms = source.duration_ms;
            playlist.entries[i].path = duplicate_text(source.path);
            playlist.entries[i].path_length =
                static_cast<std::uint32_t>(source.path.size());
            playlist.entries[i].title = duplicate_text(source.title);
            playlist.entries[i].title_length =
                static_cast<std::uint32_t>(source.title.size());
            if ((!source.path.empty() &&
                 playlist.entries[i].path == nullptr) ||
                (!source.title.empty() &&
                 playlist.entries[i].title == nullptr)) {
                clear_playlist(playlist);
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
        }
        *out_playlist = playlist;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        clear_playlist(*out_playlist);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        clear_playlist(*out_playlist);
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_playlist_destroy(libliui_media_playlist *playlist) {
    if (playlist != nullptr) {
        clear_playlist(*playlist);
    }
}

extern "C" libliui_result
libliui_media_playlist_format(const libliui_media_playlist *playlist,
                              char **out_text, std::uint32_t *out_length) {
    if (playlist == nullptr || out_text == nullptr ||
        out_length == nullptr ||
        playlist->struct_size < sizeof(*playlist) ||
        (playlist->entry_count != 0 && playlist->entries == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_text = nullptr;
    *out_length = 0;
    try {
        std::string output;
        if (playlist->extended) {
            output += "#EXTM3U\n";
        }
        for (std::uint32_t i = 0; i < playlist->entry_count; ++i) {
            const auto &entry = playlist->entries[i];
            const std::string_view path = entry.path != nullptr
                                              ? std::string_view(entry.path,
                                                                 entry.path_length)
                                              : std::string_view{};
            const std::string_view title =
                entry.title != nullptr
                    ? std::string_view(entry.title, entry.title_length)
                    : std::string_view{};
            if (entry.duration_ms >= 0 || !title.empty()) {
                output += "#EXTINF:";
                output += format_duration(entry.duration_ms);
                output.push_back(',');
                output += title;
                output.push_back('\n');
            }
            output += path;
            output.push_back('\n');
        }
        if (output.size() > std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        auto *buffer =
            static_cast<char *>(std::malloc(output.size() + 1));
        if (buffer == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(buffer, output.data(), output.size());
        buffer[output.size()] = '\0';
        *out_text = buffer;
        *out_length = static_cast<std::uint32_t>(output.size());
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_playlist_load_file(const char *path, std::uint32_t path_length,
                                 libliui_media_playlist *out_playlist) {
    if (out_playlist == nullptr ||
        out_playlist->struct_size < sizeof(*out_playlist) ||
        path == nullptr || path_length == 0 ||
        std::memchr(path, '\0', path_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_playlist(*out_playlist);
    try {
        std::ifstream file(std::string(path, path_length), std::ios::binary);
        if (!file) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        const std::string text((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
        if (file.bad() ||
            text.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        return libliui_media_playlist_parse(
            text.data(), static_cast<std::uint32_t>(text.size()),
            out_playlist);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_playlist_save_file(const libliui_media_playlist *playlist,
                                 const char *path,
                                 std::uint32_t path_length) {
    if (playlist == nullptr ||
        playlist->struct_size < sizeof(*playlist) ||
        path == nullptr || path_length == 0 ||
        std::memchr(path, '\0', path_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        char *text = nullptr;
        std::uint32_t length = 0;
        const libliui_result result =
            libliui_media_playlist_format(playlist, &text, &length);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        std::ofstream file(std::string(path, path_length),
                           std::ios::binary | std::ios::trunc);
        if (!file) {
            libliui_media_playlist_text_destroy(text);
            return LIBLIUI_RESULT_PLATFORM;
        }
        file.write(text, static_cast<std::streamsize>(length));
        const bool ok = static_cast<bool>(file);
        libliui_media_playlist_text_destroy(text);
        return ok ? LIBLIUI_RESULT_OK : LIBLIUI_RESULT_PLATFORM;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_playlist_text_destroy(char *text) {
    std::free(text);
}

extern "C" libliui_result
libliui_media_playlist_to_tracks(const libliui_media_playlist *playlist,
                                 libliui_media_core_track **out_tracks,
                                 std::uint32_t *out_count) {
    if (playlist == nullptr || out_tracks == nullptr ||
        out_count == nullptr ||
        playlist->struct_size < sizeof(*playlist) ||
        (playlist->entry_count != 0 && playlist->entries == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_tracks = nullptr;
    *out_count = 0;
    if (playlist->entry_count == 0) {
        return LIBLIUI_RESULT_OK;
    }
    auto *tracks = static_cast<libliui_media_core_track *>(
        std::calloc(playlist->entry_count, sizeof(libliui_media_core_track)));
    if (tracks == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    for (std::uint32_t i = 0; i < playlist->entry_count; ++i) {
        const auto &entry = playlist->entries[i];
        if (entry.path == nullptr || entry.path_length == 0 ||
            std::memchr(entry.path, '\0', entry.path_length) != nullptr ||
            (entry.title != nullptr &&
             std::memchr(entry.title, '\0', entry.title_length) != nullptr)) {
            for (std::uint32_t j = 0; j < i; ++j) {
                std::free(const_cast<char *>(tracks[j].uri));
                std::free(const_cast<char *>(tracks[j].title));
            }
            std::free(tracks);
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        tracks[i].struct_size = sizeof(tracks[i]);
        tracks[i].uri = static_cast<const char *>(
            std::malloc(entry.path_length + 1));
        if (tracks[i].uri == nullptr) {
            for (std::uint32_t j = 0; j < i; ++j) {
                std::free(const_cast<char *>(tracks[j].uri));
                std::free(const_cast<char *>(tracks[j].title));
            }
            std::free(tracks);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        auto *uri = const_cast<char *>(tracks[i].uri);
        std::memcpy(uri, entry.path, entry.path_length);
        uri[entry.path_length] = '\0';
        if (entry.title != nullptr && entry.title_length != 0) {
            tracks[i].title = static_cast<const char *>(
                std::malloc(entry.title_length + 1));
            if (tracks[i].title == nullptr) {
                for (std::uint32_t j = 0; j <= i; ++j) {
                    std::free(const_cast<char *>(tracks[j].uri));
                    std::free(const_cast<char *>(tracks[j].title));
                }
                std::free(tracks);
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
            auto *title = const_cast<char *>(tracks[i].title);
            std::memcpy(title, entry.title, entry.title_length);
            title[entry.title_length] = '\0';
        }
        tracks[i].duration_ms =
            entry.duration_ms > 0
                ? static_cast<std::uint32_t>(std::min<std::int64_t>(
                      entry.duration_ms,
                      std::numeric_limits<std::uint32_t>::max()))
                : 0u;
    }
    *out_tracks = tracks;
    *out_count = playlist->entry_count;
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_media_playlist_tracks_destroy(libliui_media_core_track *tracks,
                                      std::uint32_t count) {
    if (tracks == nullptr) {
        return;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        std::free(const_cast<char *>(tracks[i].uri));
        std::free(const_cast<char *>(tracks[i].title));
        std::free(const_cast<char *>(tracks[i].artist));
    }
    std::free(tracks);
}
