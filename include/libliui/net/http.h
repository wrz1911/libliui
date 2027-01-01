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
 * Header line observer for streaming/non-streaming transfers (libliui-net 0.2 ABI).
 * line excludes trailing CRLF and may include the HTTP status line.
 * Return false to abort the transfer promptly.
 */
typedef bool (LIBLIUI_CALL *libliui_net_header_fn)(
    void *userdata, const char *line, uint32_t length);

/*
 * Synchronous HTTP(S) request on the shared resident CURLM reactor.
 * String fields are caller-owned UTF-8 and need not be terminated; method null/0
 * means GET; headers are newline-separated "Name: value" lines; timeout_ms 0
 * means 30000 ms total cap.
 *
 * Appended fields (read when struct_size covers them):
 *  - connect_timeout_ms: TCP/TLS connect timeout in ms (0 = min(timeout_ms, 10000)).
 *  - idle_timeout_ms: transport body-idle timeout in ms (0 = disabled). Aborts if
 *    no response body bytes arrive within this window.
 *  - capture_body: used by libliui_net_http_stream only. true stores full body in
 *    out_response->body in addition to on_chunk; false skips buffering 2xx SSE
 *    bodies into out_response->body (non-2xx error bodies and non-SSE bodies are
 *    still captured). libliui_net_http_perform always captures body.
 *  - on_headers / header_userdata: optional per-header-line callback.
 *
 * ABI break policy: libliui_net SOVERSION is bumped to 1; no legacy symbol shims.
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
    libliui_net_cancel_fn cancel;
    void *cancel_userdata;
    uint32_t connect_timeout_ms;
    uint32_t idle_timeout_ms;
    bool capture_body;
    libliui_net_header_fn on_headers;
    void *header_userdata;
} libliui_net_request;

/*
 * Caller initializes struct_size; on success body/headers are allocated and
 * null-terminated. Release with libliui_net_response_destroy.
 * Timing fields are filled from CURLINFO_*_TIME_T / CURLINFO_NUM_CONNECTS.
 */
typedef struct libliui_net_response {
    uint32_t struct_size; /* sizeof(libliui_net_response) */
    uint32_t status_code;
    void *body;
    uint32_t body_length;
    void *headers;
    uint32_t headers_length;
    uint64_t namelookup_us; /* DNS lookup elapsed microseconds */
    uint64_t connect_us;    /* TCP connect cumulative microseconds */
    uint64_t tls_us;        /* TLS handshake cumulative microseconds */
    uint64_t ttfb_us;       /* time to first byte cumulative microseconds */
    uint64_t num_connects;  /* physical connections created (0 = reused) */
    uint64_t total_us;      /* total transfer microseconds */
} libliui_net_response;

typedef bool (LIBLIUI_CALL *libliui_net_chunk_fn)(
    void *userdata, const void *data, uint32_t length);

/*
 * Streaming variant. on_chunk (and request->on_headers when set) is invoked on
 * the calling thread with exact network byte order. Returning false aborts the
 * transfer cleanly and returns LIBLIUI_RESULT_OK with what was received.
 */
typedef struct libliui_net_stream_request {
    uint32_t struct_size; /* sizeof(libliui_net_stream_request) */
    const libliui_net_request *request;
    libliui_net_chunk_fn on_chunk;
    void *userdata;
} libliui_net_stream_request;

/*
 * Eventfd-based asynchronous streaming handle backed by the same resident CURLM.
 *
 * Lifecycle:
 *  1. libliui_net_async_start(&stream_req, &handle) returns immediately. The
 *     request fields are deep-copied and owned internally. Request on_chunk is
 *     not invoked directly; body/header/done are delivered via events.
 *  2. Poll libliui_net_async_event_fd(handle) (non-blocking eventfd; owned by the
 *     handle, do not close). Each queued event writes one wakeup count; each
 *     successful libliui_net_async_read_event consumes one count. Drain by
 *     calling read_event until it returns LIBLIUI_RESULT_INVALID_STATE.
 *  3. libliui_net_async_cancel(handle) is thread-safe and stops the transfer and
 *     posts a terminal type=2 event in well under 10 ms.
 *  4. libliui_net_async_destroy(handle) cancels (if needed) and waits for the
 *     transfer to be removed from the multi reactor before releasing memory.
 */
typedef struct libliui_net_async_handle libliui_net_async_handle;

typedef struct libliui_net_async_event {
    uint32_t struct_size;    /* sizeof(libliui_net_async_event) */
    uint32_t type;           /* 1 = body chunk, 2 = done (terminal), 3 = header line */
    uint32_t status_code;    /* HTTP status for chunk/done/header when known */
    uint32_t data_length;    /* byte length of data view (0 for done) */
    uint32_t cancelled;      /* done: non-zero if cancelled/aborted by caller */
    uint32_t result;         /* libliui_result value for done; OK for chunk/header */
    const void *data;        /* borrowed view valid until next read_event/destroy */
    uint64_t namelookup_us;
    uint64_t connect_us;
    uint64_t tls_us;
    uint64_t ttfb_us;
    uint64_t num_connects;
    uint64_t total_us;
} libliui_net_async_event;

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

LIBLIUI_NET_API libliui_result
libliui_net_async_start(const libliui_net_stream_request *request,
                        libliui_net_async_handle **out_handle);

LIBLIUI_NET_API int
libliui_net_async_event_fd(libliui_net_async_handle *handle);

LIBLIUI_NET_API libliui_result
libliui_net_async_read_event(libliui_net_async_handle *handle,
                             libliui_net_async_event *out_event);

LIBLIUI_NET_API void
libliui_net_async_cancel(libliui_net_async_handle *handle);

LIBLIUI_NET_API void
libliui_net_async_destroy(libliui_net_async_handle *handle);

#ifdef __cplusplus
}
#endif
