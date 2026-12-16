#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/media/core.hpp"
#include "libliui/media/library.h"

namespace libliui::media {

struct LibraryEntry {
    std::string uri;
    std::string title;
    std::string artist;
    std::string album;
    std::uint32_t duration_ms = 0;
};

class Library {
public:
    [[nodiscard]] static std::expected<Library, Error> create() {
        libliui_media_library_manager *manager = nullptr;
        const libliui_result result =
            libliui_media_library_create(&manager);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Library{manager};
    }

    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;

    Library(Library &&other) noexcept
        : manager_(std::exchange(other.manager_, nullptr)) {}

    Library &operator=(Library &&other) noexcept {
        if (this != &other) {
            if (manager_ != nullptr) {
                libliui_media_library_destroy(manager_);
            }
            manager_ = std::exchange(other.manager_, nullptr);
        }
        return *this;
    }

    ~Library() {
        if (manager_ != nullptr) {
            libliui_media_library_destroy(manager_);
        }
    }

    [[nodiscard]] std::expected<void, Error>
    set(const LibraryEntry &entry) const {
        if (!fits(entry.uri) || !fits(entry.title) ||
            !fits(entry.artist) || !fits(entry.album)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_media_library_entry public_entry{};
        public_entry.struct_size = sizeof(public_entry);
        public_entry.uri = entry.uri.data();
        public_entry.uri_length =
            static_cast<std::uint32_t>(entry.uri.size());
        public_entry.title =
            entry.title.empty() ? nullptr : entry.title.data();
        public_entry.title_length =
            static_cast<std::uint32_t>(entry.title.size());
        public_entry.artist =
            entry.artist.empty() ? nullptr : entry.artist.data();
        public_entry.artist_length =
            static_cast<std::uint32_t>(entry.artist.size());
        public_entry.album =
            entry.album.empty() ? nullptr : entry.album.data();
        public_entry.album_length =
            static_cast<std::uint32_t>(entry.album.size());
        public_entry.duration_ms = entry.duration_ms;
        const libliui_result result =
            libliui_media_library_set(manager_, &public_entry);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<void, Error>
    remove(std::string_view uri) const {
        if (!fits(uri)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const libliui_result result = libliui_media_library_remove(
            manager_, uri.data(), static_cast<std::uint32_t>(uri.size()));
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> count() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_library_count(manager_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return value;
    }

    [[nodiscard]] std::expected<LibraryEntry, Error>
    get(std::uint32_t index) const {
        libliui_media_library_entry public_entry{};
        public_entry.struct_size = sizeof(public_entry);
        const libliui_result result = libliui_media_library_get(
            manager_, index, &public_entry);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return copy_entry(public_entry);
    }

    [[nodiscard]] std::expected<LibraryEntry, Error>
    find(std::string_view uri) const {
        if (!fits(uri)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_media_library_entry public_entry{};
        public_entry.struct_size = sizeof(public_entry);
        const libliui_result result = libliui_media_library_find(
            manager_, uri.data(), static_cast<std::uint32_t>(uri.size()),
            &public_entry);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return copy_entry(public_entry);
    }

    [[nodiscard]] std::expected<void, Error>
    search(std::string_view query,
           std::function<void(const LibraryEntry &)> callback) const {
        if (!fits(query) || !callback) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        detail_callback = &callback;
        const libliui_result result = libliui_media_library_search(
            manager_, query.data(), static_cast<std::uint32_t>(query.size()),
            &Library::search_bridge, const_cast<Library *>(this));
        detail_callback = nullptr;
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<std::vector<Track>, Error>
    to_tracks() const {
        auto count_result = count();
        if (!count_result) {
            return std::unexpected(count_result.error());
        }
        std::vector<Track> tracks;
        tracks.reserve(*count_result);
        for (std::uint32_t i = 0; i < *count_result; ++i) {
            auto entry = get(i);
            if (!entry) {
                return std::unexpected(entry.error());
            }
            if (entry->uri.empty()) {
                return std::unexpected(
                    make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
            }
            Track track;
            track.uri = entry->uri;
            track.title = entry->title;
            track.artist = entry->artist;
            track.duration_ms = entry->duration_ms;
            tracks.push_back(std::move(track));
        }
        return tracks;
    }

private:
    explicit Library(libliui_media_library_manager *manager) noexcept
        : manager_(manager) {}

    static bool fits(std::string_view value) noexcept {
        return value.size() <= std::numeric_limits<std::uint32_t>::max();
    }

    static LibraryEntry
    copy_entry(const libliui_media_library_entry &entry) {
        LibraryEntry out;
        if (entry.uri != nullptr) {
            out.uri.assign(entry.uri, entry.uri_length);
        }
        if (entry.title != nullptr) {
            out.title.assign(entry.title, entry.title_length);
        }
        if (entry.artist != nullptr) {
            out.artist.assign(entry.artist, entry.artist_length);
        }
        if (entry.album != nullptr) {
            out.album.assign(entry.album, entry.album_length);
        }
        out.duration_ms = entry.duration_ms;
        return out;
    }

    static void LIBLIUI_CALL
    search_bridge(void *userdata, const libliui_media_library_entry *entry) {
        auto *self = static_cast<Library *>(userdata);
        if (self == nullptr || self->detail_callback == nullptr ||
            entry == nullptr) {
            return;
        }
        (*self->detail_callback)(copy_entry(*entry));
    }

    libliui_media_library_manager *manager_ = nullptr;
    mutable const std::function<void(const LibraryEntry &)> *detail_callback =
        nullptr;
};

} // namespace libliui::media
