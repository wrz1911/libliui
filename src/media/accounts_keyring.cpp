#include "libliui/media/accounts_keyring.h"

#include <cstdint>
#include <cstring>

#include <gio/gio.h>
#include <libsecret/secret.h>

namespace {

const SecretSchema account_schema = {
    "org.libliui.MediaAccount",
    SECRET_SCHEMA_NONE,
    {
        {"id", SECRET_SCHEMA_ATTRIBUTE_STRING},
        {"provider", SECRET_SCHEMA_ATTRIBUTE_STRING},
        {"label", SECRET_SCHEMA_ATTRIBUTE_STRING},
        {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING},
    },
    0,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

libliui_result map_gerror(const GError *error) {
    if (error == nullptr) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    if (error->domain == SECRET_ERROR) {
        switch (error->code) {
            case SECRET_ERROR_NO_SUCH_OBJECT:
                return LIBLIUI_RESULT_INVALID_STATE;
            case SECRET_ERROR_IS_LOCKED:
                return LIBLIUI_RESULT_INVALID_STATE;
            case SECRET_ERROR_NO_MATCHING_ATTRIBUTE:
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            default:
                return LIBLIUI_RESULT_INTERNAL;
        }
    }
    if (error->domain == G_DBUS_ERROR || error->domain == G_IO_ERROR) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return LIBLIUI_RESULT_INTERNAL;
}

bool has_nul(const char *value, std::uint32_t length) noexcept {
    return value == nullptr ||
           std::memchr(value, '\0', length) != nullptr;
}

void free_retrievables(GList *list) {
    if (list != nullptr) {
        g_list_free_full(list, g_object_unref);
    }
}

} // namespace

extern "C" libliui_result
libliui_media_accounts_keyring_save(
    const libliui_media_accounts_manager *manager) {
    if (manager == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        GError *error = nullptr;
        GList *existing = secret_password_search_sync(
            &account_schema, SECRET_SEARCH_ALL, nullptr, &error, nullptr);
        if (existing == nullptr && error != nullptr) {
            const libliui_result result = map_gerror(error);
            g_clear_error(&error);
            return result;
        }
        for (GList *item = existing; item != nullptr; item = item->next) {
            auto *retrievable = SECRET_RETRIEVABLE(item->data);
            GHashTable *attributes =
                secret_retrievable_get_attributes(retrievable);
            const auto *id = static_cast<const gchar *>(
                attributes != nullptr
                    ? g_hash_table_lookup(attributes, "id")
                    : nullptr);
            if (id == nullptr) {
                continue;
            }
            GError *clear_error = nullptr;
            (void)secret_password_clear_sync(
                &account_schema, nullptr, &clear_error, "id", id,
                nullptr);
            g_clear_error(&clear_error);
        }
        free_retrievables(existing);

        std::uint32_t count = 0;
        libliui_result result =
            libliui_media_accounts_count(manager, &count);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            libliui_media_accounts_account account{};
            account.struct_size = sizeof(account);
            result =
                libliui_media_accounts_get(manager, i, &account);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            if (has_nul(account.id, account.id_length) ||
                has_nul(account.provider, account.provider_length) ||
                has_nul(account.label, account.label_length) ||
                has_nul(account.token, account.token_length)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            gchar *id = g_strndup(account.id, account.id_length);
            gchar *provider =
                g_strndup(account.provider, account.provider_length);
            gchar *label =
                g_strndup(account.label, account.label_length);
            gchar *token =
                g_strndup(account.token, account.token_length);
            GError *store_error = nullptr;
            const gboolean stored = secret_password_store_sync(
                &account_schema, SECRET_COLLECTION_DEFAULT, label, token,
                nullptr, &store_error, "id", id, "provider", provider,
                "label", label, nullptr);
            const libliui_result store_result =
                stored ? LIBLIUI_RESULT_OK : map_gerror(store_error);
            g_clear_error(&store_error);
            g_free(token);
            g_free(label);
            g_free(provider);
            g_free(id);
            if (store_result != LIBLIUI_RESULT_OK) {
                return store_result;
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_accounts_keyring_load(
    libliui_media_accounts_manager *manager, std::uint32_t *out_loaded) {
    if (manager == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (out_loaded != nullptr) {
        *out_loaded = 0;
    }
    try {
        GError *error = nullptr;
        GList *items = secret_password_search_sync(
            &account_schema,
            static_cast<SecretSearchFlags>(SECRET_SEARCH_ALL |
                                           SECRET_SEARCH_LOAD_SECRETS),
            nullptr, &error, nullptr);
        if (items == nullptr && error != nullptr) {
            const libliui_result result = map_gerror(error);
            g_clear_error(&error);
            return result;
        }
        std::uint32_t loaded = 0;
        for (GList *item = items; item != nullptr; item = item->next) {
            auto *retrievable = SECRET_RETRIEVABLE(item->data);
            GHashTable *attributes =
                secret_retrievable_get_attributes(retrievable);
            const auto *id = static_cast<const gchar *>(
                attributes != nullptr
                    ? g_hash_table_lookup(attributes, "id")
                    : nullptr);
            const auto *provider = static_cast<const gchar *>(
                attributes != nullptr
                    ? g_hash_table_lookup(attributes, "provider")
                    : nullptr);
            const auto *label = static_cast<const gchar *>(
                attributes != nullptr
                    ? g_hash_table_lookup(attributes, "label")
                    : nullptr);
            if (id == nullptr || provider == nullptr || label == nullptr) {
                continue;
            }
            GError *secret_error = nullptr;
            SecretValue *value =
                secret_retrievable_retrieve_secret_sync(
                    retrievable, nullptr, &secret_error);
            g_clear_error(&secret_error);
            if (value == nullptr) {
                continue;
            }
            const gchar *token = secret_value_get_text(value);
            if (token == nullptr) {
                secret_value_unref(value);
                continue;
            }
            libliui_media_accounts_account account{};
            account.struct_size = sizeof(account);
            account.id = id;
            account.id_length = static_cast<std::uint32_t>(std::strlen(id));
            account.provider = provider;
            account.provider_length =
                static_cast<std::uint32_t>(std::strlen(provider));
            account.label = label;
            account.label_length =
                static_cast<std::uint32_t>(std::strlen(label));
            account.token = token;
            account.token_length =
                static_cast<std::uint32_t>(std::strlen(token));
            const libliui_result result =
                libliui_media_accounts_set(manager, &account);
            secret_value_unref(value);
            if (result != LIBLIUI_RESULT_OK) {
                free_retrievables(items);
                return result;
            }
            ++loaded;
        }
        free_retrievables(items);
        if (out_loaded != nullptr) {
            *out_loaded = loaded;
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
