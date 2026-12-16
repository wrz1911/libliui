#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Native-app OAuth 2.0 Authorization Code + PKCE helpers (RFC 7636/8252).
 * The module generates S256 verifier/challenge, builds the authorization URL,
 * and exchanges/refreshes tokens through libliui_net. Browser launch, loopback
 * redirect handling, state validation, token storage and OAuth discovery are
 * the caller's responsibility. PKCE S256 is mandatory here.
 */
typedef struct libliui_media_oauth_pkce {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_pkce) */
    char verifier[129];
    char challenge[64];
} libliui_media_oauth_pkce;

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_pkce_generate(libliui_media_oauth_pkce *out_pkce);

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_pkce_challenge(const char *verifier,
                                   uint32_t verifier_length,
                                   char out_challenge[64]);

typedef struct libliui_media_oauth_authorize_request {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_authorize_request) */
    const char *authorization_endpoint;
    uint32_t authorization_endpoint_length;
    const char *client_id;
    uint32_t client_id_length;
    const char *redirect_uri;
    uint32_t redirect_uri_length;
    const char *scope;
    uint32_t scope_length;
    const char *state;
    uint32_t state_length;
    const char *code_challenge;
    uint32_t code_challenge_length;
    const char *extra_parameters; /* pre-encoded query suffix */
    uint32_t extra_parameters_length;
} libliui_media_oauth_authorize_request;

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_authorize_url(
    const libliui_media_oauth_authorize_request *request,
    char **out_url, uint32_t *out_length);

LIBLIUI_MEDIA_OAUTH_API void
libliui_media_oauth_url_destroy(char *url);

typedef struct libliui_media_oauth_code_request {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_code_request) */
    const char *token_endpoint;
    uint32_t token_endpoint_length;
    const char *client_id;
    uint32_t client_id_length;
    const char *client_secret; /* optional; avoid for public clients */
    uint32_t client_secret_length;
    const char *redirect_uri;
    uint32_t redirect_uri_length;
    const char *code;
    uint32_t code_length;
    const char *code_verifier;
    uint32_t code_verifier_length;
    const char *scope;
    uint32_t scope_length;
    const char *extra_parameters; /* pre-encoded form suffix */
    uint32_t extra_parameters_length;
    uint32_t timeout_ms;
} libliui_media_oauth_code_request;

typedef struct libliui_media_oauth_refresh_request {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_refresh_request) */
    const char *token_endpoint;
    uint32_t token_endpoint_length;
    const char *client_id;
    uint32_t client_id_length;
    const char *client_secret; /* optional; avoid for public clients */
    uint32_t client_secret_length;
    const char *refresh_token;
    uint32_t refresh_token_length;
    const char *scope;
    uint32_t scope_length;
    const char *extra_parameters; /* pre-encoded form suffix */
    uint32_t extra_parameters_length;
    uint32_t timeout_ms;
} libliui_media_oauth_refresh_request;

typedef struct libliui_media_oauth_token {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_token) */
    char *access_token;
    uint32_t access_token_length;
    char *token_type;
    uint32_t token_type_length;
    char *refresh_token;
    uint32_t refresh_token_length;
    char *scope;
    uint32_t scope_length;
    char *id_token;
    uint32_t id_token_length;
    uint32_t expires_in;
    bool has_expires_in;
    int64_t expires_at; /* Unix seconds when known */
    bool has_expires_at;
} libliui_media_oauth_token;

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_exchange_code(
    const libliui_media_oauth_code_request *request,
    libliui_media_oauth_token *out_token);

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_refresh(
    const libliui_media_oauth_refresh_request *request,
    libliui_media_oauth_token *out_token);

LIBLIUI_MEDIA_OAUTH_API void
libliui_media_oauth_token_destroy(libliui_media_oauth_token *token);

/*
 * Loopback redirect listener for native-app authorization (RFC 8252). Bind
 * 127.0.0.1:0, use the returned redirect URI in the authorization request, and
 * call wait() once to receive /callback?code=... or /callback?error=...
 * Other requests are answered and ignored. wait() timeout_ms 0 means 300000;
 * timeout returns PLATFORM. Browser launch and state validation are caller
 * responsibilities.
 */
typedef struct libliui_media_oauth_loopback libliui_media_oauth_loopback;

typedef struct libliui_media_oauth_loopback_result {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_loopback_result) */
    bool success;
    char *code;
    uint32_t code_length;
    char *state;
    uint32_t state_length;
    char *error;
    uint32_t error_length;
    char *error_description;
    uint32_t error_description_length;
} libliui_media_oauth_loopback_result;

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_state_generate(char out_state[64]);

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_loopback_create(
    libliui_media_oauth_loopback **out_loopback);

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_loopback_redirect_uri(
    const libliui_media_oauth_loopback *loopback, char **out_uri,
    uint32_t *out_length);

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_loopback_wait(
    libliui_media_oauth_loopback *loopback, uint32_t timeout_ms,
    libliui_media_oauth_loopback_result *out_result);

LIBLIUI_MEDIA_OAUTH_API void
libliui_media_oauth_loopback_result_destroy(
    libliui_media_oauth_loopback_result *result);

LIBLIUI_MEDIA_OAUTH_API void
libliui_media_oauth_loopback_destroy(libliui_media_oauth_loopback *loopback);

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_open_browser(const char *url, uint32_t url_length);

LIBLIUI_MEDIA_OAUTH_API bool
libliui_media_oauth_state_equal(const char *expected,
                                uint32_t expected_length,
                                const char *actual, uint32_t actual_length);

typedef libliui_result (LIBLIUI_CALL *libliui_media_oauth_open_fn)(
    void *userdata, const char *url, uint32_t url_length);

/*
 * Complete native-app authorization-code flow: generate PKCE + state, start a
 * loopback listener, build and open the authorization URL, wait for the
 * callback, verify state, and exchange the code. open_browser NULL uses
 * libliui_media_oauth_open_browser (xdg-open). Callback error/denial and state
 * mismatch return INVALID_STATE; callback timeout returns PLATFORM. Token
 * storage and refresh policy remain the caller's responsibility.
 */
typedef struct libliui_media_oauth_flow_request {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_flow_request) */
    const char *authorization_endpoint;
    uint32_t authorization_endpoint_length;
    const char *token_endpoint;
    uint32_t token_endpoint_length;
    const char *client_id;
    uint32_t client_id_length;
    const char *client_secret; /* optional; avoid for public clients */
    uint32_t client_secret_length;
    const char *scope;
    uint32_t scope_length;
    const char *extra_authorize_parameters; /* pre-encoded query suffix */
    uint32_t extra_authorize_parameters_length;
    const char *extra_token_parameters; /* pre-encoded form suffix */
    uint32_t extra_token_parameters_length;
    uint32_t callback_timeout_ms;
    uint32_t http_timeout_ms;
    libliui_media_oauth_open_fn open_browser;
    void *userdata;
} libliui_media_oauth_flow_request;

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_run_flow(
    const libliui_media_oauth_flow_request *request,
    libliui_media_oauth_token *out_token);

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_token_to_json(
    const libliui_media_oauth_token *token, char **out_json,
    uint32_t *out_length);

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_token_from_json(
    const char *json, uint32_t json_length,
    libliui_media_oauth_token *out_token);

LIBLIUI_MEDIA_OAUTH_API void
libliui_media_oauth_json_destroy(char *json);

LIBLIUI_MEDIA_OAUTH_API bool
libliui_media_oauth_token_refresh_due(const libliui_media_oauth_token *token,
                                      uint32_t skew_seconds);

/*
 * OAuth 2.0 Authorization Server Metadata discovery (RFC 8414). issuer is an
 * http(s) issuer identifier; the well-known URL is formed per RFC 8414
 * section 3. metadata strings are module-allocated and freed with
 * metadata_destroy. issuer must be echoed by the document; authorization and
 * token endpoints must be non-empty.
 */
typedef struct libliui_media_oauth_metadata {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_metadata) */
    char *issuer;
    uint32_t issuer_length;
    char *authorization_endpoint;
    uint32_t authorization_endpoint_length;
    char *token_endpoint;
    uint32_t token_endpoint_length;
    char *registration_endpoint;
    uint32_t registration_endpoint_length;
    char *jwks_uri;
    uint32_t jwks_uri_length;
    char *revocation_endpoint;
    uint32_t revocation_endpoint_length;
} libliui_media_oauth_metadata;

LIBLIUI_MEDIA_OAUTH_API libliui_result
libliui_media_oauth_discover(const char *issuer, uint32_t issuer_length,
                             uint32_t timeout_ms,
                             libliui_media_oauth_metadata *out_metadata);

LIBLIUI_MEDIA_OAUTH_API void
libliui_media_oauth_metadata_destroy(
    libliui_media_oauth_metadata *metadata);

#ifdef __cplusplus
}
#endif
