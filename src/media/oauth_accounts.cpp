#include "libliui/media/oauth_accounts.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" libliui_result
libliui_media_oauth_accounts_bind(
    libliui_media_accounts_manager *manager,
    const libliui_media_accounts_account *identity,
    const libliui_media_oauth_token *token) {
    if (manager == nullptr || identity == nullptr ||
        identity->struct_size < sizeof(*identity) ||
        token == nullptr || token->struct_size < sizeof(*token)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    char *json = nullptr;
    std::uint32_t json_length = 0;
    libliui_result result = libliui_media_oauth_token_to_json(
        token, &json, &json_length);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_media_accounts_account account{};
    account.struct_size = sizeof(account);
    account.id = identity->id;
    account.id_length = identity->id_length;
    account.provider = identity->provider;
    account.provider_length = identity->provider_length;
    account.label = identity->label;
    account.label_length = identity->label_length;
    account.token = json;
    account.token_length = json_length;
    result = libliui_media_accounts_set(manager, &account);
    libliui_media_oauth_json_destroy(json);
    return result;
}

extern "C" libliui_result
libliui_media_oauth_accounts_token(
    const libliui_media_accounts_manager *manager, const char *id,
    std::uint32_t id_length, libliui_media_oauth_token *out_token) {
    if (manager == nullptr || id == nullptr || id_length == 0 ||
        out_token == nullptr || out_token->struct_size < sizeof(*out_token) ||
        std::memchr(id, '\0', id_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_media_accounts_account account{};
    account.struct_size = sizeof(account);
    libliui_result result = libliui_media_accounts_find(
        manager, id, id_length, &account);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_token_destroy(out_token);
        return result;
    }
    if (account.token == nullptr || account.token_length == 0) {
        libliui_media_oauth_token_destroy(out_token);
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    result = libliui_media_oauth_token_from_json(
        account.token, account.token_length, out_token);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_token_destroy(out_token);
    }
    return result;
}
