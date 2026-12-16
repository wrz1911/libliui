#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/accounts.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Optional OS keyring persistence for the in-memory account registry.
 * Uses libsecret's default collection: save replaces all entries owned by the
 * org.libliui.MediaAccount schema, and load merges entries back by id.
 * Tokens are stored as keyring secrets, not in files or logs. OAuth flows and
 * refresh policy are not part of this module. Accounts whose strings contain
 * NUL, or whose provider is missing, are rejected.
 */
LIBLIUI_MEDIA_ACCOUNTS_KEYRING_API libliui_result
libliui_media_accounts_keyring_save(
    const libliui_media_accounts_manager *manager);

LIBLIUI_MEDIA_ACCOUNTS_KEYRING_API libliui_result
libliui_media_accounts_keyring_load(
    libliui_media_accounts_manager *manager, uint32_t *out_loaded);

#ifdef __cplusplus
}
#endif
