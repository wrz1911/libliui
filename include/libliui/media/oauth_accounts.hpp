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

} // namespace libliui::media
