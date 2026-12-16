#include "libliui/media/metadata.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <string_view>

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>

namespace {

std::string to_utf8(const TagLib::String &value) {
    const char *text = value.toCString();
    return text != nullptr ? std::string(text) : std::string{};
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

void clear_metadata(libliui_media_metadata &metadata) noexcept {
    std::free(metadata.title);
    std::free(metadata.artist);
    std::free(metadata.album);
    std::free(metadata.genre);
    metadata = libliui_media_metadata{};
    metadata.struct_size = sizeof(metadata);
}

std::uint32_t clamp_u32(int value) noexcept {
    return value > 0 ? static_cast<std::uint32_t>(value) : 0u;
}

} // namespace

extern "C" libliui_result
libliui_media_metadata_read(const char *path, std::uint32_t path_length,
                            libliui_media_metadata *out_metadata) {
    if (out_metadata == nullptr ||
        out_metadata->struct_size < sizeof(*out_metadata) ||
        path == nullptr || path_length == 0 ||
        std::memchr(path, '\0', path_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_metadata(*out_metadata);
    try {
        const std::string filename(path, path_length);
        TagLib::FileRef file(filename.c_str());
        if (file.isNull()) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        const TagLib::Tag *tag = file.tag();
        const TagLib::AudioProperties *properties = file.audioProperties();
        const std::string title =
            tag != nullptr ? to_utf8(tag->title()) : std::string{};
        const std::string artist =
            tag != nullptr ? to_utf8(tag->artist()) : std::string{};
        const std::string album =
            tag != nullptr ? to_utf8(tag->album()) : std::string{};
        const std::string genre =
            tag != nullptr ? to_utf8(tag->genre()) : std::string{};
        libliui_media_metadata metadata{};
        metadata.struct_size = sizeof(metadata);
        metadata.title = duplicate_text(title);
        metadata.title_length = static_cast<std::uint32_t>(title.size());
        metadata.artist = duplicate_text(artist);
        metadata.artist_length = static_cast<std::uint32_t>(artist.size());
        metadata.album = duplicate_text(album);
        metadata.album_length = static_cast<std::uint32_t>(album.size());
        metadata.genre = duplicate_text(genre);
        metadata.genre_length = static_cast<std::uint32_t>(genre.size());
        if (tag != nullptr) {
            metadata.year = static_cast<std::uint32_t>(tag->year());
            metadata.track = static_cast<std::uint32_t>(tag->track());
        }
        if (properties != nullptr) {
            metadata.duration_ms =
                clamp_u32(properties->lengthInMilliseconds());
            metadata.bitrate_kbps = clamp_u32(properties->bitrate());
            metadata.sample_rate = clamp_u32(properties->sampleRate());
            metadata.channels = clamp_u32(properties->channels());
        }
        if ((!title.empty() && metadata.title == nullptr) ||
            (!artist.empty() && metadata.artist == nullptr) ||
            (!album.empty() && metadata.album == nullptr) ||
            (!genre.empty() && metadata.genre == nullptr)) {
            clear_metadata(metadata);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out_metadata = metadata;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        clear_metadata(*out_metadata);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        clear_metadata(*out_metadata);
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_metadata_destroy(libliui_media_metadata *metadata) {
    if (metadata != nullptr) {
        clear_metadata(*metadata);
    }
}
