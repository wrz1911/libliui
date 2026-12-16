#pragma once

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

#ifdef __cplusplus
}
#endif
