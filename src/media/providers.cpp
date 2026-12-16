// Original libliui optional local media provider built atop media_local.

#include "libliui/media/providers.h"

#include <cctype>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <string_view>

#include "libliui/media/local.h"

namespace {

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return (text != nullptr && length != 0) || (text == nullptr && length == 0);
}

bool valid_query(const libliui_media_providers_local_query *query) noexcept {
    return query != nullptr && query->struct_size >= sizeof(*query) &&
           query->directory != nullptr && query->directory_length != 0 &&
           valid_text(query->query, query->query_length);
}

std::string ascii_lower(std::string_view value) {
    std::string result(value);
    for (char &c : result) {
        c = static_cast<char>(
            std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

bool contains_ci(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    return ascii_lower(haystack).find(ascii_lower(needle)) !=
           std::string::npos;
}

struct FilterState {
    std::string query;
    libliui_media_providers_track_fn callback = nullptr;
    void *userdata = nullptr;
};

void filter_track(void *data, const char *path, std::uint32_t path_length,
                  const libliui_media_core_track *track) {
    auto *state = static_cast<FilterState *>(data);
    if (state == nullptr || path == nullptr || track == nullptr) {
        return;
    }
    const std::string_view path_view(path, path_length);
    const std::string_view title =
        track->title != nullptr
            ? std::string_view(track->title, track->title_length)
            : std::string_view{};
    const std::string_view artist =
        track->artist != nullptr
            ? std::string_view(track->artist, track->artist_length)
            : std::string_view{};
    if (!contains_ci(title, state->query) &&
        !contains_ci(artist, state->query) &&
        !contains_ci(path_view, state->query)) {
        return;
    }
    state->callback(state->userdata, path, path_length, track);
}

} // namespace

extern "C" const char *
libliui_media_providers_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported provider";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid provider state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "provider/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal provider error";
    }
    return "unknown provider error";
}

extern "C" libliui_result
libliui_media_providers_local_search(
    const libliui_media_providers_local_query *query,
    libliui_media_providers_track_fn callback, void *userdata) {
    if (!valid_query(query) || callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (std::memchr(query->directory, '\0', query->directory_length) !=
            nullptr ||
        (query->query_length != 0 &&
         std::memchr(query->query, '\0', query->query_length) != nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        FilterState state;
        if (query->query_length != 0) {
            state.query.assign(query->query, query->query_length);
        }
        state.callback = callback;
        state.userdata = userdata;
        const libliui_result result = libliui_media_local_scan(
            query->directory, query->directory_length, query->recursive,
            &filter_track, &state);
        return result;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
