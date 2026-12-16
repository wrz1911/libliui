#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/media/accounts.hpp"
#include "libliui/media/oauth.hpp"
#include "libliui/media/oauth_accounts.h"

namespace libliui::media {

inline std::expected<void, Error>
bind_oauth_account(Accounts &accounts, const Account &identity,
                   const OAuthToken &token) {
    auto check = [](std::string_view value) {
        return value.size() <= std::numeric_limits<std::uint32_t>::max();
    };
    if (!check(identity.id) || !check(identity.provider) ||
        !check(identity.label) || accounts.native_handle() == nullptr) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_accounts_account public_identity{};
    public_identity.struct_size = sizeof(public_identity);
    public_identity.id = identity.id.data();
    public_identity.id_length =
        static_cast<std::uint32_t>(identity.id.size());
    public_identity.provider = identity.provider.data();
    public_identity.provider_length =
        static_cast<std::uint32_t>(identity.provider.size());
    public_identity.label = identity.label.data();
    public_identity.label_length =
        static_cast<std::uint32_t>(identity.label.size());
    const auto public_token = detail::oauth_token_to_public(token);
    const libliui_result result = libliui_media_oauth_accounts_bind(
        accounts.native_handle(), &public_identity, &public_token);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return {};
}

inline std::expected<OAuthToken, Error>
oauth_token_from_account(const Accounts &accounts, std::string_view id) {
    if (id.size() > std::numeric_limits<std::uint32_t>::max() ||
        accounts.native_handle() == nullptr) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_oauth_token public_token{};
    public_token.struct_size = sizeof(public_token);
    const libliui_result result = libliui_media_oauth_accounts_token(
        accounts.native_handle(), id.data(),
        static_cast<std::uint32_t>(id.size()), &public_token);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_token_destroy(&public_token);
        return std::unexpected(make_error(result));
    }
    OAuthToken output = detail::oauth_token_from_public(public_token);
    libliui_media_oauth_token_destroy(&public_token);
    return output;
}

struct OAuthAccountRefreshRequest {
    std::string_view token_endpoint;
    std::string_view client_id;
    std::string_view client_secret;
    std::string_view scope;
    std::string_view extra_parameters;
    std::uint32_t timeout_ms = 0;
    std::uint32_t refresh_skew_seconds = 0;
};

struct OAuthAccountRefreshResult {
    OAuthToken token;
    bool refreshed = false;
};

inline std::expected<OAuthAccountRefreshResult, Error>
refresh_account_if_due(Accounts &accounts, std::string_view id,
                       const OAuthAccountRefreshRequest &request) {
    auto check = [](std::string_view value) {
        return value.size() <= std::numeric_limits<std::uint32_t>::max();
    };
    if (!check(id) || !check(request.token_endpoint) ||
        !check(request.client_id) || !check(request.client_secret) ||
        !check(request.scope) || !check(request.extra_parameters) ||
        accounts.native_handle() == nullptr) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_oauth_accounts_refresh_request public_request{};
    public_request.struct_size = sizeof(public_request);
    public_request.token_endpoint = request.token_endpoint.data();
    public_request.token_endpoint_length =
        static_cast<std::uint32_t>(request.token_endpoint.size());
    public_request.client_id = request.client_id.data();
    public_request.client_id_length =
        static_cast<std::uint32_t>(request.client_id.size());
    public_request.client_secret =
        request.client_secret.empty() ? nullptr : request.client_secret.data();
    public_request.client_secret_length =
        static_cast<std::uint32_t>(request.client_secret.size());
    public_request.scope =
        request.scope.empty() ? nullptr : request.scope.data();
    public_request.scope_length =
        static_cast<std::uint32_t>(request.scope.size());
    public_request.extra_parameters =
        request.extra_parameters.empty() ? nullptr
                                         : request.extra_parameters.data();
    public_request.extra_parameters_length =
        static_cast<std::uint32_t>(request.extra_parameters.size());
    public_request.timeout_ms = request.timeout_ms;
    public_request.refresh_skew_seconds = request.refresh_skew_seconds;
    libliui_media_oauth_token public_token{};
    public_token.struct_size = sizeof(public_token);
    bool refreshed = false;
    const libliui_result result =
        libliui_media_oauth_accounts_refresh_if_due(
            accounts.native_handle(), id.data(),
            static_cast<std::uint32_t>(id.size()), &public_request,
            &public_token, &refreshed);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_token_destroy(&public_token);
        return std::unexpected(make_error(result));
    }
    OAuthAccountRefreshResult output;
    output.token = detail::oauth_token_from_public(public_token);
    output.refreshed = refreshed;
    libliui_media_oauth_token_destroy(&public_token);
    return output;
}

} // namespace libliui::media
