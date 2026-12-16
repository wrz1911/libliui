#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/media/accounts.h"
#include "libliui/media/core.hpp"

namespace libliui::media {

inline Error make_accounts_error(libliui_result code) noexcept {
    return Error{
        code,
        std::string_view{libliui_media_accounts_result_message(code)}};
}

struct Account {
    std::string id;
    std::string provider;
    std::string label;
    std::string token;
};

class Accounts {
public:
    [[nodiscard]] static std::expected<Accounts, Error> create() {
        libliui_media_accounts_manager *manager = nullptr;
        const libliui_result result =
            libliui_media_accounts_create(&manager);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_accounts_error(result));
        }
        return Accounts{manager};
    }

    Accounts(const Accounts &) = delete;
    Accounts &operator=(const Accounts &) = delete;

    Accounts(Accounts &&other) noexcept
        : manager_(std::exchange(other.manager_, nullptr)) {}

    Accounts &operator=(Accounts &&other) noexcept {
        if (this != &other) {
            if (manager_ != nullptr) {
                libliui_media_accounts_destroy(manager_);
            }
            manager_ = std::exchange(other.manager_, nullptr);
        }
        return *this;
    }

    ~Accounts() {
        if (manager_ != nullptr) {
            libliui_media_accounts_destroy(manager_);
        }
    }

    [[nodiscard]] std::expected<void, Error>
    set(const Account &account) const {
        if (account.id.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            account.provider.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            account.label.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            account.token.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_accounts_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_media_accounts_account public_account{};
        public_account.struct_size = sizeof(public_account);
        public_account.id = account.id.data();
        public_account.id_length =
            static_cast<std::uint32_t>(account.id.size());
        public_account.provider = account.provider.data();
        public_account.provider_length =
            static_cast<std::uint32_t>(account.provider.size());
        public_account.label = account.label.data();
        public_account.label_length =
            static_cast<std::uint32_t>(account.label.size());
        public_account.token = account.token.data();
        public_account.token_length =
            static_cast<std::uint32_t>(account.token.size());
        const libliui_result result =
            libliui_media_accounts_set(manager_, &public_account);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_accounts_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<void, Error>
    remove(std::string_view id) const {
        if (id.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_accounts_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const libliui_result result = libliui_media_accounts_remove(
            manager_, id.data(), static_cast<std::uint32_t>(id.size()));
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_accounts_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> count() const {
        std::uint32_t value = 0;
        const libliui_result result =
            libliui_media_accounts_count(manager_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_accounts_error(result));
        }
        return value;
    }

    [[nodiscard]] std::expected<Account, Error>
    get(std::uint32_t index) const {
        libliui_media_accounts_account public_account{};
        public_account.struct_size = sizeof(public_account);
        const libliui_result result = libliui_media_accounts_get(
            manager_, index, &public_account);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_accounts_error(result));
        }
        return copy_account(public_account);
    }

    [[nodiscard]] std::expected<Account, Error>
    find(std::string_view id) const {
        if (id.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_accounts_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_media_accounts_account public_account{};
        public_account.struct_size = sizeof(public_account);
        const libliui_result result = libliui_media_accounts_find(
            manager_, id.data(), static_cast<std::uint32_t>(id.size()),
            &public_account);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_accounts_error(result));
        }
        return copy_account(public_account);
    }

    [[nodiscard]] libliui_media_accounts_manager *
    native_handle() noexcept {
        return manager_;
    }

    [[nodiscard]] const libliui_media_accounts_manager *
    native_handle() const noexcept {
        return manager_;
    }

private:
    explicit Accounts(libliui_media_accounts_manager *manager) noexcept
        : manager_(manager) {}

    static Account
    copy_account(const libliui_media_accounts_account &source) {
        Account account;
        if (source.id != nullptr) {
            account.id.assign(source.id, source.id_length);
        }
        if (source.provider != nullptr) {
            account.provider.assign(source.provider,
                                    source.provider_length);
        }
        if (source.label != nullptr) {
            account.label.assign(source.label, source.label_length);
        }
        if (source.token != nullptr) {
            account.token.assign(source.token, source.token_length);
        }
        return account;
    }

    libliui_media_accounts_manager *manager_ = nullptr;
};

} // namespace libliui::media
