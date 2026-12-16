#include "libliui/ui/i18n.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "i18n/catalog.hpp"

struct libliui_ui_locale {
    libliui::i18n::Locale locale;
    std::vector<std::string> fallbacks;
};

struct libliui_ui_catalog {
    libliui::i18n::Catalog catalog;
};

namespace {

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr || length == 0;
}

std::string_view text_view(const char *text, std::uint32_t length) noexcept {
    return text != nullptr ? std::string_view(text, length) : std::string_view{};
}

bool has_embedded_nul(const char *text, std::uint32_t length) noexcept {
    return text != nullptr && std::memchr(text, '\0', length) != nullptr;
}

char *copy_text(const std::string &text) {
    char *result = static_cast<char *>(std::malloc(text.size() + 1));
    if (result == nullptr) {
        return nullptr;
    }
    if (!text.empty()) {
        std::memcpy(result, text.data(), text.size());
    }
    result[text.size()] = '\0';
    return result;
}

template <typename Function>
libliui_result guarded(Function &&function) noexcept {
    try {
        return function();
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result store_text(std::string text, char **out_text) {
    *out_text = copy_text(text);
    return *out_text != nullptr ? LIBLIUI_RESULT_OK
                                : LIBLIUI_RESULT_OUT_OF_MEMORY;
}

std::unique_ptr<libliui_ui_locale>
make_locale(libliui::i18n::Locale locale) {
    auto handle = std::unique_ptr<libliui_ui_locale>(
        new (std::nothrow) libliui_ui_locale{std::move(locale), {}});
    if (handle != nullptr) {
        handle->fallbacks = handle->locale.fallbacks();
    }
    return handle;
}

} // namespace

extern "C" libliui_result
libliui_ui_locale_parse(const char *tag, uint32_t tag_length,
                        libliui_ui_locale **out_locale) {
    if (out_locale == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_locale = nullptr;
    if (!valid_text(tag, tag_length) ||
        has_embedded_nul(tag, tag_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        auto handle = make_locale(
            libliui::i18n::Locale::parse(text_view(tag, tag_length)));
        if (handle == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out_locale = handle.release();
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_locale_from_environment(libliui_ui_locale **out_locale) {
    if (out_locale == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_locale = nullptr;
    return guarded([&] {
        auto handle = make_locale(libliui::i18n::Locale::from_environment());
        if (handle == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out_locale = handle.release();
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" void libliui_ui_locale_destroy(libliui_ui_locale *locale) {
    delete locale;
}

extern "C" const char *
libliui_ui_locale_tag(const libliui_ui_locale *locale) {
    return locale != nullptr ? locale->locale.tag().c_str() : nullptr;
}

extern "C" uint32_t
libliui_ui_locale_tag_length(const libliui_ui_locale *locale) {
    return locale != nullptr
               ? static_cast<uint32_t>(locale->locale.tag().size())
               : 0;
}

extern "C" uint32_t
libliui_ui_locale_fallback_count(const libliui_ui_locale *locale) {
    return locale != nullptr
               ? static_cast<uint32_t>(locale->fallbacks.size())
               : 0;
}

extern "C" const char *
libliui_ui_locale_fallback(const libliui_ui_locale *locale,
                           uint32_t index) {
    if (locale == nullptr || index >= locale->fallbacks.size()) {
        return nullptr;
    }
    return locale->fallbacks[index].c_str();
}

extern "C" libliui_result
libliui_ui_catalog_create(libliui_ui_catalog **out_catalog) {
    if (out_catalog == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_catalog = nullptr;
    auto handle = std::unique_ptr<libliui_ui_catalog>(
        new (std::nothrow) libliui_ui_catalog{});
    if (handle == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    *out_catalog = handle.release();
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_ui_catalog_destroy(libliui_ui_catalog *catalog) {
    delete catalog;
}

extern "C" libliui_result
libliui_ui_catalog_load_file(libliui_ui_catalog *catalog,
                             const char *path,
                             uint32_t path_length) {
    if (catalog == nullptr || path == nullptr || path_length == 0 ||
        has_embedded_nul(path, path_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        return catalog->catalog.load_file(
                   std::string_view(path, path_length))
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_PLATFORM;
    });
}

extern "C" libliui_result
libliui_ui_catalog_add(libliui_ui_catalog *catalog,
                       const char *locale,
                       uint32_t locale_length,
                       const char *key,
                       uint32_t key_length,
                       const char *pattern,
                       uint32_t pattern_length) {
    if (catalog == nullptr || !valid_text(locale, locale_length) ||
        !valid_text(key, key_length) ||
        !valid_text(pattern, pattern_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        catalog->catalog.add(text_view(locale, locale_length),
                             text_view(key, key_length),
                             text_view(pattern, pattern_length));
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_catalog_translate(const libliui_ui_catalog *catalog,
                             const libliui_ui_locale *locale,
                             const char *key,
                             uint32_t key_length,
                             char **out_text) {
    if (out_text != nullptr) {
        *out_text = nullptr;
    }
    if (catalog == nullptr || locale == nullptr || out_text == nullptr ||
        !valid_text(key, key_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        return store_text(
            catalog->catalog.translate(locale->locale.tag(),
                                       text_view(key, key_length)),
            out_text);
    });
}

extern "C" libliui_result
libliui_ui_catalog_format(const libliui_ui_catalog *catalog,
                          const libliui_ui_locale *locale,
                          const char *key,
                          uint32_t key_length,
                          const libliui_ui_message_argument *arguments,
                          uint32_t argument_count,
                          char **out_text) {
    if (out_text != nullptr) {
        *out_text = nullptr;
    }
    if (catalog == nullptr || locale == nullptr || out_text == nullptr ||
        !valid_text(key, key_length) ||
        (argument_count != 0 && arguments == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        std::vector<libliui::i18n::MessageArgument> converted;
        converted.reserve(argument_count);
        for (uint32_t i = 0; i < argument_count; ++i) {
            const libliui_ui_message_argument &argument = arguments[i];
            if (argument.struct_size < sizeof(argument)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            switch (argument.kind) {
                case LIBLIUI_UI_MESSAGE_ARGUMENT_TEXT:
                    if (!valid_text(argument.text, argument.text_length)) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    converted.push_back(
                        libliui::i18n::MessageArgument::from_text(
                            std::string(text_view(argument.text,
                                                  argument.text_length))));
                    break;
                case LIBLIUI_UI_MESSAGE_ARGUMENT_INTEGER:
                    converted.push_back(
                        libliui::i18n::MessageArgument::from_integer(
                            argument.integer));
                    break;
                case LIBLIUI_UI_MESSAGE_ARGUMENT_NUMBER:
                    converted.push_back(
                        libliui::i18n::MessageArgument::from_number(
                            argument.number));
                    break;
                case LIBLIUI_UI_MESSAGE_ARGUMENT_DATE:
                    converted.push_back(
                        libliui::i18n::MessageArgument::from_date(
                            argument.date_ms));
                    break;
                default:
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        return store_text(
            catalog->catalog.format(locale->locale.tag(),
                                    text_view(key, key_length),
                                    converted),
            out_text);
    });
}

extern "C" libliui_result
libliui_ui_catalog_format_number(const libliui_ui_catalog *catalog,
                                 const libliui_ui_locale *locale,
                                 double value,
                                 char **out_text) {
    if (out_text != nullptr) {
        *out_text = nullptr;
    }
    if (catalog == nullptr || locale == nullptr ||
        out_text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        return store_text(
            catalog->catalog.format_number(locale->locale.tag(), value),
            out_text);
    });
}

extern "C" libliui_result
libliui_ui_catalog_format_date(const libliui_ui_catalog *catalog,
                               const libliui_ui_locale *locale,
                               int64_t epoch_ms,
                               char **out_text) {
    if (out_text != nullptr) {
        *out_text = nullptr;
    }
    if (catalog == nullptr || locale == nullptr ||
        out_text == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        return store_text(
            catalog->catalog.format_date(locale->locale.tag(), epoch_ms),
            out_text);
    });
}

extern "C" void libliui_ui_free(char *text) {
    std::free(text);
}
