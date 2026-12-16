#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>

#include "libliui/media/core.hpp"
#include "libliui/media/oauth.h"

namespace libliui::media {

struct Pkce {
    std::string verifier;
    std::string challenge;
};

inline std::expected<Pkce, Error> generate_pkce() {
    libliui_media_oauth_pkce public_pkce{};
    public_pkce.struct_size = sizeof(public_pkce);
    const libliui_result result =
        libliui_media_oauth_pkce_generate(&public_pkce);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return Pkce{.verifier = public_pkce.verifier,
                .challenge = public_pkce.challenge};
}

inline std::expected<std::string, Error>
pkce_challenge(std::string_view verifier) {
    if (verifier.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    char challenge[64]{};
    const libliui_result result = libliui_media_oauth_pkce_challenge(
        verifier.data(), static_cast<std::uint32_t>(verifier.size()),
        challenge);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return std::string(challenge);
}

struct OAuthAuthorizationRequest {
    std::string_view authorization_endpoint;
    std::string_view client_id;
    std::string_view redirect_uri;
    std::string_view scope;
    std::string_view state;
    std::string_view code_challenge;
    std::string_view extra_parameters;
};

inline std::expected<std::string, Error>
authorization_url(const OAuthAuthorizationRequest &request) {
    auto check = [](std::string_view value) {
        return value.size() <= std::numeric_limits<std::uint32_t>::max();
    };
    if (!check(request.authorization_endpoint) ||
        !check(request.client_id) || !check(request.redirect_uri) ||
        !check(request.scope) || !check(request.state) ||
        !check(request.code_challenge) ||
        !check(request.extra_parameters)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_oauth_authorize_request public_request{};
    public_request.struct_size = sizeof(public_request);
    public_request.authorization_endpoint =
        request.authorization_endpoint.empty()
            ? nullptr
            : request.authorization_endpoint.data();
    public_request.authorization_endpoint_length =
        static_cast<std::uint32_t>(request.authorization_endpoint.size());
    public_request.client_id = request.client_id.empty()
                                   ? nullptr
                                   : request.client_id.data();
    public_request.client_id_length =
        static_cast<std::uint32_t>(request.client_id.size());
    public_request.redirect_uri =
        request.redirect_uri.empty() ? nullptr : request.redirect_uri.data();
    public_request.redirect_uri_length =
        static_cast<std::uint32_t>(request.redirect_uri.size());
    public_request.scope =
        request.scope.empty() ? nullptr : request.scope.data();
    public_request.scope_length =
        static_cast<std::uint32_t>(request.scope.size());
    public_request.state =
        request.state.empty() ? nullptr : request.state.data();
    public_request.state_length =
        static_cast<std::uint32_t>(request.state.size());
    public_request.code_challenge =
        request.code_challenge.empty() ? nullptr
                                       : request.code_challenge.data();
    public_request.code_challenge_length =
        static_cast<std::uint32_t>(request.code_challenge.size());
    public_request.extra_parameters =
        request.extra_parameters.empty() ? nullptr
                                         : request.extra_parameters.data();
    public_request.extra_parameters_length =
        static_cast<std::uint32_t>(request.extra_parameters.size());
    char *url = nullptr;
    std::uint32_t length = 0;
    const libliui_result result = libliui_media_oauth_authorize_url(
        &public_request, &url, &length);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    std::string output;
    if (url != nullptr && length != 0) {
        output.assign(url, length);
    }
    libliui_media_oauth_url_destroy(url);
    return output;
}

struct OAuthCodeRequest {
    std::string_view token_endpoint;
    std::string_view client_id;
    std::string_view client_secret;
    std::string_view redirect_uri;
    std::string_view code;
    std::string_view code_verifier;
    std::string_view scope;
    std::string_view extra_parameters;
    std::uint32_t timeout_ms = 0;
};

struct OAuthRefreshRequest {
    std::string_view token_endpoint;
    std::string_view client_id;
    std::string_view client_secret;
    std::string_view refresh_token;
    std::string_view scope;
    std::string_view extra_parameters;
    std::uint32_t timeout_ms = 0;
};

struct OAuthToken {
    std::string access_token;
    std::string token_type;
    std::string refresh_token;
    std::string scope;
    std::string id_token;
    std::uint32_t expires_in = 0;
    bool has_expires_in = false;
};

namespace detail {
inline OAuthToken oauth_token_from_public(
    const libliui_media_oauth_token &token) {
    OAuthToken out;
    if (token.access_token != nullptr) {
        out.access_token.assign(token.access_token,
                                token.access_token_length);
    }
    if (token.token_type != nullptr) {
        out.token_type.assign(token.token_type, token.token_type_length);
    }
    if (token.refresh_token != nullptr) {
        out.refresh_token.assign(token.refresh_token,
                                 token.refresh_token_length);
    }
    if (token.scope != nullptr) {
        out.scope.assign(token.scope, token.scope_length);
    }
    if (token.id_token != nullptr) {
        out.id_token.assign(token.id_token, token.id_token_length);
    }
    out.expires_in = token.expires_in;
    out.has_expires_in = token.has_expires_in;
    return out;
}
} // namespace detail

inline std::expected<OAuthToken, Error>
exchange_code(const OAuthCodeRequest &request) {
    auto check = [](std::string_view value) {
        return value.size() <= std::numeric_limits<std::uint32_t>::max();
    };
    if (!check(request.token_endpoint) || !check(request.client_id) ||
        !check(request.client_secret) ||
        !check(request.redirect_uri) || !check(request.code) ||
        !check(request.code_verifier) || !check(request.scope) ||
        !check(request.extra_parameters)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_oauth_code_request public_request{};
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
    public_request.redirect_uri = request.redirect_uri.data();
    public_request.redirect_uri_length =
        static_cast<std::uint32_t>(request.redirect_uri.size());
    public_request.code = request.code.data();
    public_request.code_length =
        static_cast<std::uint32_t>(request.code.size());
    public_request.code_verifier = request.code_verifier.data();
    public_request.code_verifier_length =
        static_cast<std::uint32_t>(request.code_verifier.size());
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
    libliui_media_oauth_token token{};
    token.struct_size = sizeof(token);
    const libliui_result result =
        libliui_media_oauth_exchange_code(&public_request, &token);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_token_destroy(&token);
        return std::unexpected(make_error(result));
    }
    OAuthToken out = detail::oauth_token_from_public(token);
    libliui_media_oauth_token_destroy(&token);
    return out;
}

inline std::expected<OAuthToken, Error>
refresh_token(const OAuthRefreshRequest &request) {
    auto check = [](std::string_view value) {
        return value.size() <= std::numeric_limits<std::uint32_t>::max();
    };
    if (!check(request.token_endpoint) || !check(request.client_id) ||
        !check(request.client_secret) ||
        !check(request.refresh_token) || !check(request.scope) ||
        !check(request.extra_parameters)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_oauth_refresh_request public_request{};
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
    public_request.refresh_token = request.refresh_token.data();
    public_request.refresh_token_length =
        static_cast<std::uint32_t>(request.refresh_token.size());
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
    libliui_media_oauth_token token{};
    token.struct_size = sizeof(token);
    const libliui_result result =
        libliui_media_oauth_refresh(&public_request, &token);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_token_destroy(&token);
        return std::unexpected(make_error(result));
    }
    OAuthToken out = detail::oauth_token_from_public(token);
    libliui_media_oauth_token_destroy(&token);
    return out;
}

} // namespace libliui::media
