// Original libliui optional local media scanner using system TagLib.
// See NOTICE.md and the taglib-* license files for the license record.

#include "libliui/media/local.h"

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace {

bool supported_extension(const std::filesystem::path &path) {
    std::string extension = path.extension().string();
    if (extension.empty()) {
        return false;
    }
    for (char &c : extension) {
        c = static_cast<char>(
            std::tolower(static_cast<unsigned char>(c)));
    }
    static constexpr const char *extensions[] = {
        ".mp3", ".flac", ".ogg", ".oga", ".opus", ".wav", ".wave",
        ".aif", ".aiff", ".m4a", ".aac", ".ape", ".wv", ".mpc",
        ".wma",
    };
    for (const char *value : extensions) {
        if (extension == value) {
            return true;
        }
    }
    return false;
}

std::string file_uri(const std::filesystem::path &path) {
    const std::string value = path.string();
    std::string uri = "file://";
    uri.reserve(uri.size() + value.size() + 16);
    for (const unsigned char c : value) {
        const bool unreserved =
            std::isalnum(c) != 0 || c == '-' || c == '.' || c == '_' ||
            c == '~';
        if (unreserved || c == '/') {
            uri.push_back(static_cast<char>(c));
        } else {
            char encoded[4];
            std::snprintf(encoded, sizeof(encoded), "%%%02X",
                          static_cast<unsigned>(c));
            uri += encoded;
        }
    }
    return uri;
}

std::string tag_text(const TagLib::String &value) {
    return value.isEmpty()
               ? std::string{}
               : std::string(value.toCString(true));
}

bool read_track(const std::filesystem::path &path,
                libliui_media_core_track &track,
                std::string &path_string, std::string &uri,
                std::string &title, std::string &artist) {
    TagLib::FileRef file(path.string().c_str());
    if (file.isNull()) {
        return false;
    }
    path_string = path.string();
    uri = file_uri(path);
    title = path.stem().string();
    artist.clear();
    if (const TagLib::Tag *tag = file.tag(); tag != nullptr) {
        const std::string tagged_title = tag_text(tag->title());
        if (!tagged_title.empty()) {
            title = tagged_title;
        }
        artist = tag_text(tag->artist());
    }
    std::uint32_t duration_ms = 0;
    if (const TagLib::AudioProperties *properties = file.audioProperties();
        properties != nullptr) {
        const int length = properties->lengthInMilliseconds();
        if (length > 0) {
            duration_ms = static_cast<std::uint32_t>(
                std::min<long long>(length, UINT32_MAX));
        }
    }
    track = {};
    track.struct_size = sizeof(track);
    track.uri = uri.data();
    track.uri_length = static_cast<std::uint32_t>(uri.size());
    track.title = title.data();
    track.title_length = static_cast<std::uint32_t>(title.size());
    track.artist = artist.empty() ? nullptr : artist.data();
    track.artist_length = static_cast<std::uint32_t>(artist.size());
    track.duration_ms = duration_ms;
    return true;
}

} // namespace

extern "C" const char *
libliui_media_local_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported local scan";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid local scan state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "local scan/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal local scan error";
    }
    return "unknown local scan error";
}

extern "C" libliui_result
libliui_media_local_scan(const char *directory,
                         std::uint32_t directory_length, bool recursive,
                         libliui_media_local_track_fn callback,
                         void *userdata) {
    if (directory == nullptr || directory_length == 0 ||
        callback == nullptr ||
        std::memchr(directory, '\0', directory_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::filesystem::path root =
            std::filesystem::absolute(
                std::filesystem::path(std::string(directory,
                                                  directory_length)));
        std::error_code error;
        if (!std::filesystem::is_directory(root, error) || error) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::vector<std::filesystem::path> files;
        if (recursive) {
            std::filesystem::recursive_directory_iterator iterator(
                root, std::filesystem::directory_options::skip_permission_denied,
                error);
            const std::filesystem::recursive_directory_iterator end;
            while (!error && iterator != end) {
                if (iterator->is_regular_file(error) &&
                    supported_extension(iterator->path())) {
                    files.push_back(iterator->path());
                }
                iterator.increment(error);
            }
        } else {
            std::filesystem::directory_iterator iterator(
                root, std::filesystem::directory_options::skip_permission_denied,
                error);
            const std::filesystem::directory_iterator end;
            while (!error && iterator != end) {
                if (iterator->is_regular_file(error) &&
                    supported_extension(iterator->path())) {
                    files.push_back(iterator->path());
                }
                iterator.increment(error);
            }
        }
        if (error) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        std::sort(files.begin(), files.end());
        for (const auto &path : files) {
            std::string path_string;
            std::string uri;
            std::string title;
            std::string artist;
            libliui_media_core_track track{};
            if (!read_track(path, track, path_string, uri, title, artist)) {
                continue;
            }
            try {
                callback(userdata, path_string.data(),
                         static_cast<std::uint32_t>(path_string.size()),
                         &track);
            } catch (...) {
                return LIBLIUI_RESULT_INTERNAL;
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
