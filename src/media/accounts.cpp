// Original libliui in-memory media account registry.

#include "libliui/media/accounts.h"

#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Entry {
    std::string id;
    std::string provider;
    std::string label;
    std::string token;
};

void wipe(std::string &value) noexcept {
    volatile char *data = value.empty() ? nullptr : value.data();
    for (std::size_t i = 0; data != nullptr && i < value.size(); ++i) {
        data[i] = 0;
    }
    value.clear();
}

void wipe(Entry &entry) noexcept {
    wipe(entry.token);
    wipe(entry.id);
    wipe(entry.provider);
    wipe(entry.label);
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr && length != 0 &&
           std::memchr(text, '\0', length) == nullptr;
}

bool valid_account(const libliui_media_accounts_account *account) noexcept {
    return account != nullptr &&
           account->struct_size >= sizeof(*account) &&
           valid_text(account->id, account->id_length) &&
           valid_text(account->provider, account->provider_length) &&
           valid_text(account->label, account->label_length) &&
           valid_text(account->token, account->token_length);
}

bool valid_id(const char *id, std::uint32_t length) noexcept {
    return valid_text(id, length);
}

} // namespace

struct libliui_media_accounts_manager {
    std::vector<Entry> entries;
};

extern "C" const char *
libliui_media_accounts_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid account argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "account operation unsupported";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "account not found";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "account platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal account error";
    }
    return "unknown account error";
}

extern "C" libliui_result
libliui_media_accounts_create(libliui_media_accounts_manager **out_manager) {
    if (out_manager == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_manager = nullptr;
    try {
        auto *manager = new libliui_media_accounts_manager();
        *out_manager = manager;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_accounts_destroy(libliui_media_accounts_manager *manager) {
    if (manager == nullptr) {
        return;
    }
    for (Entry &entry : manager->entries) {
        wipe(entry);
    }
    delete manager;
}

extern "C" libliui_result
libliui_media_accounts_set(libliui_media_accounts_manager *manager,
                           const libliui_media_accounts_account *account) {
    if (manager == nullptr || !valid_account(account)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view id(account->id, account->id_length);
        const std::string_view provider(account->provider,
                                        account->provider_length);
        const std::string_view label(account->label, account->label_length);
        const std::string_view token(account->token, account->token_length);
        for (Entry &entry : manager->entries) {
            if (entry.id == id) {
                wipe(entry);
                entry.id.assign(id);
                entry.provider.assign(provider);
                entry.label.assign(label);
                entry.token.assign(token);
                return LIBLIUI_RESULT_OK;
            }
        }
        Entry entry;
        entry.id.assign(id);
        entry.provider.assign(provider);
        entry.label.assign(label);
        entry.token.assign(token);
        manager->entries.push_back(std::move(entry));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_accounts_remove(libliui_media_accounts_manager *manager,
                              const char *id, std::uint32_t id_length) {
    if (manager == nullptr || !valid_id(id, id_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view target(id, id_length);
        for (auto it = manager->entries.begin();
             it != manager->entries.end(); ++it) {
            if (it->id == target) {
                wipe(*it);
                manager->entries.erase(it);
                return LIBLIUI_RESULT_OK;
            }
        }
        return LIBLIUI_RESULT_INVALID_STATE;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_accounts_count(
    const libliui_media_accounts_manager *manager, std::uint32_t *out_count) {
    if (manager == nullptr || out_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_count = static_cast<std::uint32_t>(manager->entries.size());
    return LIBLIUI_RESULT_OK;
}

namespace {

void write_account(const Entry &entry,
                   libliui_media_accounts_account *out) noexcept {
    const std::uint32_t size = out->struct_size;
    *out = libliui_media_accounts_account{};
    out->struct_size = size;
    out->id = entry.id.data();
    out->id_length = static_cast<std::uint32_t>(entry.id.size());
    out->provider = entry.provider.data();
    out->provider_length =
        static_cast<std::uint32_t>(entry.provider.size());
    out->label = entry.label.data();
    out->label_length = static_cast<std::uint32_t>(entry.label.size());
    out->token = entry.token.data();
    out->token_length = static_cast<std::uint32_t>(entry.token.size());
}

} // namespace

extern "C" libliui_result
libliui_media_accounts_get(const libliui_media_accounts_manager *manager,
                           std::uint32_t index,
                           libliui_media_accounts_account *out_account) {
    if (manager == nullptr || out_account == nullptr ||
        out_account->struct_size < sizeof(*out_account)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (index >= manager->entries.size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    write_account(manager->entries[index], out_account);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_accounts_find(const libliui_media_accounts_manager *manager,
                            const char *id, std::uint32_t id_length,
                            libliui_media_accounts_account *out_account) {
    if (manager == nullptr || !valid_id(id, id_length) ||
        out_account == nullptr ||
        out_account->struct_size < sizeof(*out_account)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string_view target(id, id_length);
    for (const Entry &entry : manager->entries) {
        if (entry.id == target) {
            write_account(entry, out_account);
            return LIBLIUI_RESULT_OK;
        }
    }
    return LIBLIUI_RESULT_INVALID_STATE;
}
