#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/net/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (LIBLIUI_CALL *libliui_net_cancel_fn)(void *userdata);

/*
 * Synchronous HTTP(S) request. String fields are caller-owned UTF-8 and need
 * not be terminated; method null/0 means GET; headers are newline-separated
 * "Name: value" lines; timeout_ms 0 means 30000.
 */
typedef struct libliui_net_request {
    uint32_t struct_size; /* sizeof(libliui_net_request) */
    const char *method;
    uint32_t method_length;
    const char *url;
    uint32_t url_length;
    const char *headers;
    uint32_t headers_length;
    const void *body;
    uint32_t body_length;
    uint32_t timeout_ms;
    bool follow_redirects;
    /*
     * Optional transfer cancellation callback, appended to the request.
     * Return true to abort the transfer. Callers using an older struct_size
     * leave these fields absent and remain accepted.
     */
    libliui_net_cancel_fn cancel;
    void *cancel_userdata;
} libliui_net_request;

/*
 * Caller initializes struct_size; on success body/headers are allocated and
 * null-terminated. Release with libliui_net_response_destroy.
 */
typedef struct libliui_net_response {
    uint32_t struct_size; /* sizeof(libliui_net_response) */
    uint32_t status_code;
    void *body;
    uint32_t body_length;
    void *headers;
    uint32_t headers_length;
} libliui_net_response;

typedef bool (LIBLIUI_CALL *libliui_net_chunk_fn)(
    void *userdata, const void *data, uint32_t length);

/*
 * Streaming variant. The same request semantics as libliui_net_http_perform
 * apply; on_chunk observes each body chunk as it arrives. Returning false
 * aborts the transfer. The complete response is still captured in
 * out_response so callers can inspect status, headers, or fallback bodies.
 */
typedef struct libliui_net_stream_request {
    uint32_t struct_size; /* sizeof(libliui_net_stream_request) */
    const libliui_net_request *request;
    libliui_net_chunk_fn on_chunk;
    void *userdata;
} libliui_net_stream_request;

LIBLIUI_NET_API const char *
libliui_net_result_message(libliui_result result);

LIBLIUI_NET_API libliui_result
libliui_net_http_perform(const libliui_net_request *request,
                         libliui_net_response *out_response);

LIBLIUI_NET_API libliui_result
libliui_net_http_stream(const libliui_net_stream_request *request,
                        libliui_net_response *out_response);

LIBLIUI_NET_API void
libliui_net_response_destroy(libliui_net_response *response);

#ifdef __cplusplus
}
#endif
