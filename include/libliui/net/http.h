#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/net/export.h"

#ifdef __cplusplus
extern "C" {
#endif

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

LIBLIUI_NET_API const char *
libliui_net_result_message(libliui_result result);

LIBLIUI_NET_API libliui_result
libliui_net_http_perform(const libliui_net_request *request,
                         libliui_net_response *out_response);

LIBLIUI_NET_API void
libliui_net_response_destroy(libliui_net_response *response);

#ifdef __cplusplus
}
#endif
