#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/core.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Remote provider query. endpoint is an HTTP(S) URL. query, when non-empty,
 * is appended as a URL-encoded "q" parameter. headers are optional
 * newline-separated "Name: value" lines. timeout_ms 0 means 30000.
 *
 * The endpoint must return a JSON object shaped as:
 * {"tracks":[{"title":"...","artist":"...","uri":"...","duration_ms":123}]}
 * title and uri are required strings, artist is optional, and duration_ms is
 * an optional non-negative integer. Callback track strings are borrowed for
 * the callback duration. No account storage or retry is performed.
 */
typedef struct libliui_media_net_query {
    uint32_t struct_size; /* sizeof(libliui_media_net_query) */
    const char *endpoint;
    uint32_t endpoint_length;
    const char *query;
    uint32_t query_length;
    const char *headers;
    uint32_t headers_length;
    uint32_t timeout_ms;
    bool follow_redirects;
} libliui_media_net_query;

typedef void (LIBLIUI_CALL *libliui_media_net_track_fn)(
    void *userdata, const libliui_media_core_track *track);

LIBLIUI_MEDIA_NET_API const char *
libliui_media_net_result_message(libliui_result result);

LIBLIUI_MEDIA_NET_API libliui_result
libliui_media_net_search(const libliui_media_net_query *query,
                         libliui_media_net_track_fn callback,
                         void *userdata);

#ifdef __cplusplus
}
#endif
