#pragma once

#include <cstdint>
#include <expected>

#include "libliui/media/accounts.hpp"
#include "libliui/media/accounts_keyring.h"

namespace libliui::media {

inline std::expected<void, Error>
save_accounts_keyring(const Accounts &accounts) {
    if (accounts.native_handle() == nullptr) {
        return std::unexpected(
            make_accounts_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const libliui_result result =
        libliui_media_accounts_keyring_save(accounts.native_handle());
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_accounts_error(result));
    }
    return {};
}

inline std::expected<std::uint32_t, Error>
load_accounts_keyring(Accounts &accounts) {
    if (accounts.native_handle() == nullptr) {
        return std::unexpected(
            make_accounts_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    std::uint32_t loaded = 0;
    const libliui_result result = libliui_media_accounts_keyring_load(
        accounts.native_handle(), &loaded);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_accounts_error(result));
    }
    return loaded;
}

} // namespace libliui::media
