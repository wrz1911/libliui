#include <cstdio>
#include <string>
#include <vector>

#include "libliui/media/library.hpp"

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
    auto library = libliui::media::Library::create();
    check(library.has_value(), "create library");
    if (!library) {
        return 1;
    }
    const libliui::media::LibraryEntry first{
        .uri = "file:///music/one.flac",
        .title = "Morning Beat",
        .artist = "The Artist",
        .album = "Album One",
        .duration_ms = 180000,
    };
    const libliui::media::LibraryEntry second{
        .uri = "https://example.com/two",
        .title = "Second",
        .artist = "Other Artist",
        .album = "Album Two",
        .duration_ms = 240000,
    };
    check(library->set(first).has_value(), "set first");
    check(library->set(second).has_value(), "set second");
    auto count = library->count();
    check(count.has_value() && *count == 2, "library count");
    auto found = library->find(first.uri);
    check(found.has_value() && found->title == "Morning Beat" &&
              found->artist == "The Artist" &&
              found->duration_ms == 180000,
          "find entry");
    auto by_index = library->get(1);
    check(by_index.has_value() && by_index->uri == second.uri,
          "get by index");
    const auto tracks = library->to_tracks();
    check(tracks.has_value() && tracks->size() == 2 &&
              (*tracks)[0].uri == first.uri &&
              (*tracks)[0].title == "Morning Beat" &&
              (*tracks)[0].artist == "The Artist" &&
              (*tracks)[0].duration_ms == 180000,
          "library to tracks");
    std::vector<std::string> hits;
    const auto searched = library->search(
        "beat", [&](const libliui::media::LibraryEntry &entry) {
            hits.push_back(entry.uri);
        });
    check(searched.has_value() && hits.size() == 1 &&
              hits[0] == first.uri,
          "case-insensitive title search");
    hits.clear();
    check(library->search("album two",
                          [&](const libliui::media::LibraryEntry &entry) {
                              hits.push_back(entry.title);
                          }).has_value() &&
              hits.size() == 1 && hits[0] == "Second",
          "album search");
    const libliui::media::LibraryEntry replaced{
        .uri = first.uri,
        .title = "Morning Beat (Remaster)",
        .artist = "The Artist",
        .album = "Album One",
        .duration_ms = 181000,
    };
    check(library->set(replaced).has_value(), "replace entry");
    count = library->count();
    check(count.has_value() && *count == 2, "replace keeps count");
    check(library->remove(first.uri).has_value(), "remove entry");
    check(!library->find(first.uri).has_value() &&
              library->find(first.uri).error().code ==
                  LIBLIUI_RESULT_INVALID_STATE,
          "missing entry");
    const libliui::media::LibraryEntry invalid{
        .uri = "", .title = "No URI"};
    check(!library->set(invalid).has_value(), "empty uri rejected");
    libliui_media_library_manager *raw = nullptr;
    check(libliui_media_library_create(&raw) == LIBLIUI_RESULT_OK &&
              raw != nullptr,
          "C ABI create");
    libliui_media_library_destroy(raw);
    check(libliui_media_library_create(nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "C ABI null create");
    libliui_media_library_manager *track_library = nullptr;
    check(libliui_media_library_create(&track_library) == LIBLIUI_RESULT_OK &&
              track_library != nullptr,
          "C ABI create for tracks");
    libliui_media_library_entry track_entry{};
    track_entry.struct_size = sizeof(track_entry);
    const std::string uri = "file:///music/one.flac";
    const std::string title = "Morning Beat";
    track_entry.uri = uri.data();
    track_entry.uri_length = static_cast<std::uint32_t>(uri.size());
    track_entry.title = title.data();
    track_entry.title_length = static_cast<std::uint32_t>(title.size());
    track_entry.duration_ms = 180000;
    check(libliui_media_library_set(track_library, &track_entry) ==
              LIBLIUI_RESULT_OK,
          "C ABI set for tracks");
    libliui_media_core_track *converted = nullptr;
    std::uint32_t converted_count = 0;
    check(libliui_media_library_to_tracks(track_library, &converted,
                                           &converted_count) ==
                  LIBLIUI_RESULT_OK &&
              converted != nullptr && converted_count == 1 &&
              std::string(converted[0].uri) == uri &&
              std::string(converted[0].title) == title &&
              converted[0].duration_ms == 180000,
          "C ABI library to tracks");
    libliui_media_library_tracks_destroy(converted, converted_count);
    libliui_media_library_destroy(track_library);
    return failures == 0 ? 0 : 1;
}
