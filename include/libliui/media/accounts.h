#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * In-memory account registry. id, provider, label and token must all be
 * non-empty; id is unique and replaces an existing entry in place. Strings in
 * accounts_get/accounts_find are borrowed until the next mutation or destroy.
 * No persistence, OS keyring, OAuth flow, logging or token output is provided.
 * Tokens are best-effort wiped when replaced/removed/destroyed.
 */
typedef struct libliui_media_accounts_manager
    libliui_media_accounts_manager;

typedef struct libliui_media_accounts_account {
    uint32_t struct_size; /* sizeof(libliui_media_accounts_account) */
    const char *id;
    uint32_t id_length;
    const char *provider;
    uint32_t provider_length;
    const char *label;
    uint32_t label_length;
    const char *token;
    uint32_t token_length;
} libliui_media_accounts_account;

LIBLIUI_MEDIA_ACCOUNTS_API const char *
libliui_media_accounts_result_message(libliui_result result);

LIBLIUI_MEDIA_ACCOUNTS_API libliui_result
libliui_media_accounts_create(libliui_media_accounts_manager **out_manager);

LIBLIUI_MEDIA_ACCOUNTS_API void
libliui_media_accounts_destroy(libliui_media_accounts_manager *manager);

LIBLIUI_MEDIA_ACCOUNTS_API libliui_result
libliui_media_accounts_set(libliui_media_accounts_manager *manager,
                           const libliui_media_accounts_account *account);

LIBLIUI_MEDIA_ACCOUNTS_API libliui_result
libliui_media_accounts_remove(libliui_media_accounts_manager *manager,
                              const char *id, uint32_t id_length);

LIBLIUI_MEDIA_ACCOUNTS_API libliui_result
libliui_media_accounts_count(
    const libliui_media_accounts_manager *manager, uint32_t *out_count);

LIBLIUI_MEDIA_ACCOUNTS_API libliui_result
libliui_media_accounts_get(const libliui_media_accounts_manager *manager,
                           uint32_t index,
                           libliui_media_accounts_account *out_account);

LIBLIUI_MEDIA_ACCOUNTS_API libliui_result
libliui_media_accounts_find(const libliui_media_accounts_manager *manager,
                            const char *id, uint32_t id_length,
                            libliui_media_accounts_account *out_account);

#ifdef __cplusplus
}
#endif
