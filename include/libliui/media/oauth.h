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

#ifdef __cplusplus
}
#endif
