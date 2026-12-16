#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/accounts.h"
#include "libliui/media/export.h"
#include "libliui/media/oauth.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Bind an OAuth token to the account registry. identity supplies id,
 * provider and label (its token is ignored); the returned account token is
 * the JSON serialization of access/refresh/scope/expiry, so keyring save can
 * persist it unchanged. token_from_account parses that JSON by account id.
 */
LIBLIUI_MEDIA_OAUTH_ACCOUNTS_API libliui_result
libliui_media_oauth_accounts_bind(
    libliui_media_accounts_manager *manager,
    const libliui_media_accounts_account *identity,
    const libliui_media_oauth_token *token);

LIBLIUI_MEDIA_OAUTH_ACCOUNTS_API libliui_result
libliui_media_oauth_accounts_token(
    const libliui_media_accounts_manager *manager,
    const char *id, uint32_t id_length,
    libliui_media_oauth_token *out_token);

typedef struct libliui_media_oauth_accounts_refresh_request {
    uint32_t struct_size; /* sizeof(libliui_media_oauth_accounts_refresh_request) */
    const char *token_endpoint;
    uint32_t token_endpoint_length;
    const char *client_id;
    uint32_t client_id_length;
    const char *client_secret; /* optional */
    uint32_t client_secret_length;
    const char *scope; /* optional; empty reuses the stored scope */
    uint32_t scope_length;
    const char *extra_parameters; /* pre-encoded form suffix */
    uint32_t extra_parameters_length;
    uint32_t timeout_ms;
    uint32_t refresh_skew_seconds;
} libliui_media_oauth_accounts_refresh_request;

/*
 * Load the account token, refresh it only when expires_at is known and
 * due within now+skew, merge missing token_type/refresh_token/scope from the
 * old token, and write the updated JSON back to the same account. When not
 * due no network call is made and the existing token is returned. Missing
 * refresh_token when a refresh is due returns INVALID_STATE.
 */
LIBLIUI_MEDIA_OAUTH_ACCOUNTS_API libliui_result
libliui_media_oauth_accounts_refresh_if_due(
    libliui_media_accounts_manager *manager,
    const char *id, uint32_t id_length,
    const libliui_media_oauth_accounts_refresh_request *request,
    libliui_media_oauth_token *out_token, bool *out_refreshed);

#ifdef __cplusplus
}
#endif
