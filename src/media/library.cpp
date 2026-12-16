#include "libliui/media/library.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Entry {
    std::string uri;
    std::string title;
    std::string artist;
    std::string album;
    std::uint32_t duration_ms = 0;
};

bool valid_required(const char *text, std::uint32_t length) noexcept {
    return text != nullptr && length != 0 &&
           std::memchr(text, '\0', length) == nullptr;
}

bool valid_optional(const char *text, std::uint32_t length) noexcept {
    return (length == 0) ||
           (text != nullptr && std::memchr(text, '\0', length) == nullptr);
}

bool valid_entry(const libliui_media_library_entry *entry) noexcept {
    return entry != nullptr && entry->struct_size >= sizeof(*entry) &&
           valid_required(entry->uri, entry->uri_length) &&
           valid_optional(entry->title, entry->title_length) &&
           valid_optional(entry->artist, entry->artist_length) &&
           valid_optional(entry->album, entry->album_length);
}

std::string_view text_of(const char *text, std::uint32_t length) noexcept {
    return text != nullptr ? std::string_view(text, length)
                           : std::string_view{};
}

char ascii_lower(char ch) noexcept {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
}

bool contains_ci(std::string_view haystack,
                 std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool equal = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (ascii_lower(haystack[i + j]) != ascii_lower(needle[j])) {
                equal = false;
                break;
            }
        }
        if (equal) {
            return true;
        }
    }
    return false;
}

void write_entry(const Entry &entry,
                 libliui_media_library_entry *out) noexcept {
    const std::uint32_t size = out->struct_size;
    *out = libliui_media_library_entry{};
    out->struct_size = size;
    out->uri = entry.uri.data();
    out->uri_length = static_cast<std::uint32_t>(entry.uri.size());
    out->title = entry.title.data();
    out->title_length = static_cast<std::uint32_t>(entry.title.size());
    out->artist = entry.artist.data();
    out->artist_length = static_cast<std::uint32_t>(entry.artist.size());
    out->album = entry.album.data();
    out->album_length = static_cast<std::uint32_t>(entry.album.size());
    out->duration_ms = entry.duration_ms;
}

} // namespace

struct libliui_media_library_manager {
    std::vector<Entry> entries;
};

extern "C" const char *
libliui_media_library_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid library argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "library operation unsupported";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "library entry not found";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "library platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal library error";
    }
    return "unknown library error";
}

extern "C" libliui_result
libliui_media_library_create(libliui_media_library_manager **out_manager) {
    if (out_manager == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_manager = nullptr;
    try {
        *out_manager = new libliui_media_library_manager();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_library_destroy(libliui_media_library_manager *manager) {
    delete manager;
}

extern "C" libliui_result
libliui_media_library_set(libliui_media_library_manager *manager,
                          const libliui_media_library_entry *entry) {
    if (manager == nullptr || !valid_entry(entry)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view uri =
            text_of(entry->uri, entry->uri_length);
        const std::string_view title =
            text_of(entry->title, entry->title_length);
        const std::string_view artist =
            text_of(entry->artist, entry->artist_length);
        const std::string_view album =
            text_of(entry->album, entry->album_length);
        for (Entry &existing : manager->entries) {
            if (existing.uri == uri) {
                existing.title.assign(title);
                existing.artist.assign(artist);
                existing.album.assign(album);
                existing.duration_ms = entry->duration_ms;
                return LIBLIUI_RESULT_OK;
            }
        }
        Entry value;
        value.uri.assign(uri);
        value.title.assign(title);
        value.artist.assign(artist);
        value.album.assign(album);
        value.duration_ms = entry->duration_ms;
        manager->entries.push_back(std::move(value));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_library_remove(libliui_media_library_manager *manager,
                             const char *uri, std::uint32_t uri_length) {
    if (manager == nullptr || !valid_required(uri, uri_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string_view target(uri, uri_length);
    for (auto it = manager->entries.begin();
         it != manager->entries.end(); ++it) {
        if (it->uri == target) {
            manager->entries.erase(it);
            return LIBLIUI_RESULT_OK;
        }
    }
    return LIBLIUI_RESULT_INVALID_STATE;
}

extern "C" libliui_result
libliui_media_library_count(
    const libliui_media_library_manager *manager, std::uint32_t *out_count) {
    if (manager == nullptr || out_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_count = static_cast<std::uint32_t>(manager->entries.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_library_get(const libliui_media_library_manager *manager,
                          std::uint32_t index,
                          libliui_media_library_entry *out_entry) {
    if (manager == nullptr || out_entry == nullptr ||
        out_entry->struct_size < sizeof(*out_entry)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (index >= manager->entries.size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    write_entry(manager->entries[index], out_entry);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_library_find(const libliui_media_library_manager *manager,
                           const char *uri, std::uint32_t uri_length,
                           libliui_media_library_entry *out_entry) {
    if (manager == nullptr || !valid_required(uri, uri_length) ||
        out_entry == nullptr ||
        out_entry->struct_size < sizeof(*out_entry)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string_view target(uri, uri_length);
    for (const Entry &entry : manager->entries) {
        if (entry.uri == target) {
            write_entry(entry, out_entry);
            return LIBLIUI_RESULT_OK;
        }
    }
    return LIBLIUI_RESULT_INVALID_STATE;
}

extern "C" libliui_result
libliui_media_library_search(const libliui_media_library_manager *manager,
                             const char *query, std::uint32_t query_length,
                             libliui_media_library_entry_fn callback,
                             void *userdata) {
    if (manager == nullptr || callback == nullptr ||
        !valid_optional(query, query_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view needle =
            text_of(query, query_length);
        for (const Entry &entry : manager->entries) {
            if (contains_ci(entry.uri, needle) ||
                contains_ci(entry.title, needle) ||
                contains_ci(entry.artist, needle) ||
                contains_ci(entry.album, needle)) {
                libliui_media_library_entry view{};
                view.struct_size = sizeof(view);
                write_entry(entry, &view);
                callback(userdata, &view);
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
