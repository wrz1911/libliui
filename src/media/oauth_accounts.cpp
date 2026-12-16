#include "libliui/media/oauth_accounts.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

namespace {

bool copy_field(char *&destination, std::uint32_t &destination_length,
                const char *source, std::uint32_t source_length) {
    if (source == nullptr || source_length == 0) {
        return true;
    }
    auto *copy = static_cast<char *>(std::malloc(source_length + 1));
    if (copy == nullptr) {
        return false;
    }
    std::memcpy(copy, source, source_length);
    copy[source_length] = '\0';
    destination = copy;
    destination_length = source_length;
    return true;
}

libliui_result clone_token(const libliui_media_oauth_token &source,
                           libliui_media_oauth_token *destination) {
    libliui_media_oauth_token out{};
    out.struct_size = sizeof(out);
    out.expires_in = source.expires_in;
    out.has_expires_in = source.has_expires_in;
    out.expires_at = source.expires_at;
    out.has_expires_at = source.has_expires_at;
    if (!copy_field(out.access_token, out.access_token_length,
                    source.access_token, source.access_token_length) ||
        !copy_field(out.token_type, out.token_type_length,
                    source.token_type, source.token_type_length) ||
        !copy_field(out.refresh_token, out.refresh_token_length,
                    source.refresh_token, source.refresh_token_length) ||
        !copy_field(out.scope, out.scope_length, source.scope,
                    source.scope_length) ||
        !copy_field(out.id_token, out.id_token_length, source.id_token,
                    source.id_token_length)) {
        libliui_media_oauth_token_destroy(&out);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    *destination = out;
    return LIBLIUI_RESULT_OK;
}

bool fill_missing(char *&destination, std::uint32_t &destination_length,
                  const char *source, std::uint32_t source_length) {
    if (destination != nullptr && destination_length != 0) {
        return true;
    }
    return copy_field(destination, destination_length, source,
                      source_length);
}

} // namespace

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

extern "C" libliui_result
libliui_media_oauth_accounts_refresh_if_due(
    libliui_media_accounts_manager *manager, const char *id,
    std::uint32_t id_length,
    const libliui_media_oauth_accounts_refresh_request *request,
    libliui_media_oauth_token *out_token, bool *out_refreshed) {
    if (manager == nullptr || id == nullptr || id_length == 0 ||
        request == nullptr ||
        request->struct_size < sizeof(*request) ||
        out_token == nullptr || out_token->struct_size < sizeof(*out_token) ||
        std::memchr(id, '\0', id_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_media_oauth_token_destroy(out_token);
    if (out_refreshed != nullptr) {
        *out_refreshed = false;
    }
    try {
        libliui_media_accounts_account account{};
        account.struct_size = sizeof(account);
        libliui_result result = libliui_media_accounts_find(
            manager, id, id_length, &account);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const std::string account_id(account.id, account.id_length);
        const std::string provider(account.provider,
                                   account.provider_length);
        const std::string label(account.label, account.label_length);

        libliui_media_oauth_token old_token{};
        old_token.struct_size = sizeof(old_token);
        result = libliui_media_oauth_accounts_token(
            manager, id, id_length, &old_token);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (!libliui_media_oauth_token_refresh_due(
                &old_token, request->refresh_skew_seconds)) {
            result = clone_token(old_token, out_token);
            libliui_media_oauth_token_destroy(&old_token);
            return result;
        }
        if (old_token.refresh_token == nullptr ||
            old_token.refresh_token_length == 0) {
            libliui_media_oauth_token_destroy(&old_token);
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        libliui_media_oauth_refresh_request refresh{};
        refresh.struct_size = sizeof(refresh);
        refresh.token_endpoint = request->token_endpoint;
        refresh.token_endpoint_length = request->token_endpoint_length;
        refresh.client_id = request->client_id;
        refresh.client_id_length = request->client_id_length;
        refresh.client_secret = request->client_secret;
        refresh.client_secret_length = request->client_secret_length;
        refresh.refresh_token = old_token.refresh_token;
        refresh.refresh_token_length = old_token.refresh_token_length;
        if (request->scope != nullptr && request->scope_length != 0) {
            refresh.scope = request->scope;
            refresh.scope_length = request->scope_length;
        } else {
            refresh.scope = old_token.scope;
            refresh.scope_length = old_token.scope_length;
        }
        refresh.extra_parameters = request->extra_parameters;
        refresh.extra_parameters_length =
            request->extra_parameters_length;
        refresh.timeout_ms = request->timeout_ms;
        libliui_media_oauth_token refreshed{};
        refreshed.struct_size = sizeof(refreshed);
        result = libliui_media_oauth_refresh(&refresh, &refreshed);
        if (result != LIBLIUI_RESULT_OK) {
            libliui_media_oauth_token_destroy(&old_token);
            return result;
        }
        if (!fill_missing(refreshed.token_type, refreshed.token_type_length,
                          old_token.token_type, old_token.token_type_length) ||
            !fill_missing(refreshed.refresh_token,
                          refreshed.refresh_token_length,
                          old_token.refresh_token,
                          old_token.refresh_token_length) ||
            !fill_missing(refreshed.scope, refreshed.scope_length,
                          old_token.scope, old_token.scope_length) ||
            !fill_missing(refreshed.id_token, refreshed.id_token_length,
                          old_token.id_token, old_token.id_token_length)) {
            libliui_media_oauth_token_destroy(&refreshed);
            libliui_media_oauth_token_destroy(&old_token);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        libliui_media_accounts_account identity{};
        identity.struct_size = sizeof(identity);
        identity.id = account_id.data();
        identity.id_length =
            static_cast<std::uint32_t>(account_id.size());
        identity.provider = provider.data();
        identity.provider_length =
            static_cast<std::uint32_t>(provider.size());
        identity.label = label.data();
        identity.label_length =
            static_cast<std::uint32_t>(label.size());
        result = libliui_media_oauth_accounts_bind(
            manager, &identity, &refreshed);
        if (result != LIBLIUI_RESULT_OK) {
            libliui_media_oauth_token_destroy(&refreshed);
            libliui_media_oauth_token_destroy(&old_token);
            return result;
        }
        libliui_media_oauth_token_destroy(&old_token);
        *out_token = refreshed;
        if (out_refreshed != nullptr) {
            *out_refreshed = true;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
