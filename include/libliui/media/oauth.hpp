#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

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
    std::int64_t expires_at = 0;
    bool has_expires_at = false;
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
    out.expires_at = token.expires_at;
    out.has_expires_at = token.has_expires_at;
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

struct OAuthLoopbackResult {
    bool success = false;
    std::string code;
    std::string state;
    std::string error;
    std::string error_description;
};

class OAuthLoopback {
public:
    [[nodiscard]] static std::expected<OAuthLoopback, Error> create() {
        libliui_media_oauth_loopback *loopback = nullptr;
        const libliui_result result =
            libliui_media_oauth_loopback_create(&loopback);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return OAuthLoopback{loopback};
    }

    OAuthLoopback(const OAuthLoopback &) = delete;
    OAuthLoopback &operator=(const OAuthLoopback &) = delete;

    OAuthLoopback(OAuthLoopback &&other) noexcept
        : loopback_(std::exchange(other.loopback_, nullptr)) {}

    OAuthLoopback &operator=(OAuthLoopback &&other) noexcept {
        if (this != &other) {
            if (loopback_ != nullptr) {
                libliui_media_oauth_loopback_destroy(loopback_);
            }
            loopback_ = std::exchange(other.loopback_, nullptr);
        }
        return *this;
    }

    ~OAuthLoopback() {
        if (loopback_ != nullptr) {
            libliui_media_oauth_loopback_destroy(loopback_);
        }
    }

    [[nodiscard]] std::expected<std::string, Error>
    redirect_uri() const {
        char *uri = nullptr;
        std::uint32_t length = 0;
        const libliui_result result =
            libliui_media_oauth_loopback_redirect_uri(loopback_, &uri,
                                                      &length);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        std::string output;
        if (uri != nullptr && length != 0) {
            output.assign(uri, length);
        }
        libliui_media_oauth_url_destroy(uri);
        return output;
    }

    [[nodiscard]] std::expected<OAuthLoopbackResult, Error>
    wait(std::uint32_t timeout_ms = 0) {
        libliui_media_oauth_loopback_result result{};
        result.struct_size = sizeof(result);
        const libliui_result code =
            libliui_media_oauth_loopback_wait(loopback_, timeout_ms,
                                              &result);
        if (code != LIBLIUI_RESULT_OK) {
            libliui_media_oauth_loopback_result_destroy(&result);
            return std::unexpected(make_error(code));
        }
        OAuthLoopbackResult output;
        output.success = result.success;
        if (result.code != nullptr) {
            output.code.assign(result.code, result.code_length);
        }
        if (result.state != nullptr) {
            output.state.assign(result.state, result.state_length);
        }
        if (result.error != nullptr) {
            output.error.assign(result.error, result.error_length);
        }
        if (result.error_description != nullptr) {
            output.error_description.assign(result.error_description,
                                             result.error_description_length);
        }
        libliui_media_oauth_loopback_result_destroy(&result);
        return output;
    }

private:
    explicit OAuthLoopback(libliui_media_oauth_loopback *loopback) noexcept
        : loopback_(loopback) {}

    libliui_media_oauth_loopback *loopback_ = nullptr;
};

inline std::expected<std::string, Error> generate_state() {
    char state[64]{};
    const libliui_result result =
        libliui_media_oauth_state_generate(state);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return std::string(state);
}

inline std::expected<void, Error> open_browser(std::string_view url) {
    if (url.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const libliui_result result = libliui_media_oauth_open_browser(
        url.data(), static_cast<std::uint32_t>(url.size()));
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return {};
}

inline bool state_equal(std::string_view expected,
                        std::string_view actual) noexcept {
    return libliui_media_oauth_state_equal(
        expected.data(), static_cast<std::uint32_t>(expected.size()),
        actual.data(), static_cast<std::uint32_t>(actual.size()));
}

using OAuthOpenBrowserCallback =
    std::function<libliui_result(std::string_view)>;

struct OAuthFlowRequest {
    std::string_view authorization_endpoint;
    std::string_view token_endpoint;
    std::string_view client_id;
    std::string_view client_secret;
    std::string_view scope;
    std::string_view extra_authorize_parameters;
    std::string_view extra_token_parameters;
    std::uint32_t callback_timeout_ms = 0;
    std::uint32_t http_timeout_ms = 0;
    OAuthOpenBrowserCallback open_browser;
};

namespace detail {
struct OAuthFlowState {
    const OAuthOpenBrowserCallback *callback = nullptr;
};

inline libliui_result LIBLIUI_CALL oauth_flow_open_bridge(
    void *userdata, const char *url, std::uint32_t url_length) {
    auto *state = static_cast<OAuthFlowState *>(userdata);
    if (state == nullptr || state->callback == nullptr ||
        !*state->callback) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return (*state->callback)(std::string_view(url, url_length));
}
} // namespace detail

inline std::expected<OAuthToken, Error>
run_oauth_flow(const OAuthFlowRequest &request) {
    auto check = [](std::string_view value) {
        return value.size() <= std::numeric_limits<std::uint32_t>::max();
    };
    if (!check(request.authorization_endpoint) ||
        !check(request.token_endpoint) || !check(request.client_id) ||
        !check(request.client_secret) || !check(request.scope) ||
        !check(request.extra_authorize_parameters) ||
        !check(request.extra_token_parameters)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_oauth_flow_request public_request{};
    public_request.struct_size = sizeof(public_request);
    public_request.authorization_endpoint =
        request.authorization_endpoint.data();
    public_request.authorization_endpoint_length = static_cast<std::uint32_t>(
        request.authorization_endpoint.size());
    public_request.token_endpoint = request.token_endpoint.data();
    public_request.token_endpoint_length =
        static_cast<std::uint32_t>(request.token_endpoint.size());
    public_request.client_id = request.client_id.data();
    public_request.client_id_length =
        static_cast<std::uint32_t>(request.client_id.size());
    public_request.client_secret = request.client_secret.empty()
                                       ? nullptr
                                       : request.client_secret.data();
    public_request.client_secret_length =
        static_cast<std::uint32_t>(request.client_secret.size());
    public_request.scope =
        request.scope.empty() ? nullptr : request.scope.data();
    public_request.scope_length =
        static_cast<std::uint32_t>(request.scope.size());
    public_request.extra_authorize_parameters =
        request.extra_authorize_parameters.empty()
            ? nullptr
            : request.extra_authorize_parameters.data();
    public_request.extra_authorize_parameters_length =
        static_cast<std::uint32_t>(
            request.extra_authorize_parameters.size());
    public_request.extra_token_parameters =
        request.extra_token_parameters.empty()
            ? nullptr
            : request.extra_token_parameters.data();
    public_request.extra_token_parameters_length = static_cast<std::uint32_t>(
        request.extra_token_parameters.size());
    public_request.callback_timeout_ms = request.callback_timeout_ms;
    public_request.http_timeout_ms = request.http_timeout_ms;
    detail::OAuthFlowState state{.callback = &request.open_browser};
    if (request.open_browser) {
        public_request.open_browser = &detail::oauth_flow_open_bridge;
        public_request.userdata = &state;
    }
    libliui_media_oauth_token token{};
    token.struct_size = sizeof(token);
    const libliui_result result =
        libliui_media_oauth_run_flow(&public_request, &token);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_token_destroy(&token);
        return std::unexpected(make_error(result));
    }
    OAuthToken out = detail::oauth_token_from_public(token);
    libliui_media_oauth_token_destroy(&token);
    return out;
}

namespace detail {
inline libliui_media_oauth_token
oauth_token_to_public(const OAuthToken &token) {
    libliui_media_oauth_token out{};
    out.struct_size = sizeof(out);
    out.access_token = token.access_token.empty()
                           ? nullptr
                           : const_cast<char *>(token.access_token.data());
    out.access_token_length =
        static_cast<std::uint32_t>(token.access_token.size());
    out.token_type = token.token_type.empty()
                         ? nullptr
                         : const_cast<char *>(token.token_type.data());
    out.token_type_length =
        static_cast<std::uint32_t>(token.token_type.size());
    out.refresh_token = token.refresh_token.empty()
                            ? nullptr
                            : const_cast<char *>(token.refresh_token.data());
    out.refresh_token_length =
        static_cast<std::uint32_t>(token.refresh_token.size());
    out.scope = token.scope.empty()
                    ? nullptr
                    : const_cast<char *>(token.scope.data());
    out.scope_length = static_cast<std::uint32_t>(token.scope.size());
    out.id_token = token.id_token.empty()
                       ? nullptr
                       : const_cast<char *>(token.id_token.data());
    out.id_token_length =
        static_cast<std::uint32_t>(token.id_token.size());
    out.expires_in = token.expires_in;
    out.has_expires_in = token.has_expires_in;
    out.expires_at = token.expires_at;
    out.has_expires_at = token.has_expires_at;
    return out;
}
} // namespace detail

inline std::expected<std::string, Error>
token_to_json(const OAuthToken &token) {
    const auto public_token = detail::oauth_token_to_public(token);
    char *json = nullptr;
    std::uint32_t length = 0;
    const libliui_result result = libliui_media_oauth_token_to_json(
        &public_token, &json, &length);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    std::string output;
    if (json != nullptr && length != 0) {
        output.assign(json, length);
    }
    libliui_media_oauth_json_destroy(json);
    return output;
}

inline std::expected<OAuthToken, Error>
token_from_json(std::string_view json) {
    if (json.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_oauth_token public_token{};
    public_token.struct_size = sizeof(public_token);
    const libliui_result result = libliui_media_oauth_token_from_json(
        json.data(), static_cast<std::uint32_t>(json.size()),
        &public_token);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_token_destroy(&public_token);
        return std::unexpected(make_error(result));
    }
    OAuthToken output = detail::oauth_token_from_public(public_token);
    libliui_media_oauth_token_destroy(&public_token);
    return output;
}

inline bool refresh_due(const OAuthToken &token,
                        std::uint32_t skew_seconds = 0) {
    const auto public_token = detail::oauth_token_to_public(token);
    return libliui_media_oauth_token_refresh_due(&public_token,
                                                 skew_seconds);
}

struct OAuthMetadata {
    std::string issuer;
    std::string authorization_endpoint;
    std::string token_endpoint;
    std::string registration_endpoint;
    std::string jwks_uri;
    std::string revocation_endpoint;
};

inline std::expected<OAuthMetadata, Error>
discover(std::string_view issuer, std::uint32_t timeout_ms = 0) {
    if (issuer.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_oauth_metadata public_metadata{};
    public_metadata.struct_size = sizeof(public_metadata);
    const libliui_result result = libliui_media_oauth_discover(
        issuer.data(), static_cast<std::uint32_t>(issuer.size()),
        timeout_ms, &public_metadata);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_oauth_metadata_destroy(&public_metadata);
        return std::unexpected(make_error(result));
    }
    OAuthMetadata output;
    if (public_metadata.issuer != nullptr) {
        output.issuer.assign(public_metadata.issuer,
                             public_metadata.issuer_length);
    }
    if (public_metadata.authorization_endpoint != nullptr) {
        output.authorization_endpoint.assign(
            public_metadata.authorization_endpoint,
            public_metadata.authorization_endpoint_length);
    }
    if (public_metadata.token_endpoint != nullptr) {
        output.token_endpoint.assign(public_metadata.token_endpoint,
                                     public_metadata.token_endpoint_length);
    }
    if (public_metadata.registration_endpoint != nullptr) {
        output.registration_endpoint.assign(
            public_metadata.registration_endpoint,
            public_metadata.registration_endpoint_length);
    }
    if (public_metadata.jwks_uri != nullptr) {
        output.jwks_uri.assign(public_metadata.jwks_uri,
                               public_metadata.jwks_uri_length);
    }
    if (public_metadata.revocation_endpoint != nullptr) {
        output.revocation_endpoint.assign(
            public_metadata.revocation_endpoint,
            public_metadata.revocation_endpoint_length);
    }
    libliui_media_oauth_metadata_destroy(&public_metadata);
    return output;
}

} // namespace libliui::media
