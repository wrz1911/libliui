#pragma once

#include <cstdint>
#include <expected>
#include <initializer_list>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/ui/error.hpp"
#include "libliui/ui/i18n.h"

namespace libliui::ui {

namespace detail {
    inline std::expected<std::string, Error> take_text(char *text,
                                                       libliui_result result) {
        if (result != LIBLIUI_RESULT_OK) {
            libliui_ui_free(text);
            return std::unexpected(make_error(result));
        }
        if (text == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        const std::unique_ptr<char, decltype(&libliui_ui_free)> guard(
            text, &libliui_ui_free);
        return std::string(guard.get());
    }

    inline bool text_fits(std::string_view text) noexcept {
        return text.size() <= std::numeric_limits<std::uint32_t>::max();
    }
} // namespace detail

class Locale {
public:
    Locale(Locale &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Locale &operator=(Locale &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_locale_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    Locale(const Locale &) = delete;
    Locale &operator=(const Locale &) = delete;

    ~Locale() {
        if (handle_ != nullptr) {
            libliui_ui_locale_destroy(handle_);
        }
    }

    static std::expected<Locale, Error> parse(std::string_view tag) {
        if (!detail::text_fits(tag)) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_ui_locale *handle = nullptr;
        const libliui_result result = libliui_ui_locale_parse(
            tag.empty() ? nullptr : tag.data(),
            static_cast<std::uint32_t>(tag.size()), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Locale(handle);
    }

    static std::expected<Locale, Error> from_environment() {
        libliui_ui_locale *handle = nullptr;
        const libliui_result result =
            libliui_ui_locale_from_environment(&handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Locale(handle);
    }

    std::string_view tag() const noexcept {
        if (handle_ == nullptr) {
            return {};
        }
        const char *text = libliui_ui_locale_tag(handle_);
        if (text == nullptr) {
            return {};
        }
        return {text, libliui_ui_locale_tag_length(handle_)};
    }

    std::vector<std::string> fallbacks() const {
        std::vector<std::string> result;
        if (handle_ == nullptr) {
            return result;
        }
        const std::uint32_t count =
            libliui_ui_locale_fallback_count(handle_);
        result.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            if (const char *text =
                    libliui_ui_locale_fallback(handle_, i)) {
                result.emplace_back(text);
            }
        }
        return result;
    }

    libliui_ui_locale *native_handle() const noexcept {
        return handle_;
    }

private:
    explicit Locale(libliui_ui_locale *handle) noexcept
    : handle_(handle) {}

    libliui_ui_locale *handle_ = nullptr;
};

struct MessageArgument {
    enum class Kind {
        text,
        integer,
        number,
        date,
    };

    Kind kind = Kind::text;
    std::string text;
    std::int64_t integer = 0;
    double number = 0.0;
    std::int64_t date_ms = 0;

    static MessageArgument from_text(std::string value) {
        MessageArgument argument;
        argument.kind = Kind::text;
        argument.text = std::move(value);
        return argument;
    }

    static MessageArgument from_integer(std::int64_t value) {
        MessageArgument argument;
        argument.kind = Kind::integer;
        argument.integer = value;
        return argument;
    }

    static MessageArgument from_number(double value) {
        MessageArgument argument;
        argument.kind = Kind::number;
        argument.number = value;
        return argument;
    }

    static MessageArgument from_date(std::int64_t epoch_ms) {
        MessageArgument argument;
        argument.kind = Kind::date;
        argument.date_ms = epoch_ms;
        return argument;
    }
};

class Catalog {
public:
    Catalog(Catalog &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Catalog &operator=(Catalog &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_catalog_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    Catalog(const Catalog &) = delete;
    Catalog &operator=(const Catalog &) = delete;

    ~Catalog() {
        if (handle_ != nullptr) {
            libliui_ui_catalog_destroy(handle_);
        }
    }

    static std::expected<Catalog, Error> create() {
        libliui_ui_catalog *handle = nullptr;
        const libliui_result result =
            libliui_ui_catalog_create(&handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Catalog(handle);
    }

    std::expected<void, Error> load_file(std::string_view path) const {
        if (!detail::text_fits(path)) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_catalog_load_file(
            handle_, path.empty() ? nullptr : path.data(),
            static_cast<std::uint32_t>(path.size())));
    }

    std::expected<void, Error> add(std::string_view locale,
                                   std::string_view key,
                                   std::string_view pattern) const {
        if (!detail::text_fits(locale) || !detail::text_fits(key) ||
            !detail::text_fits(pattern)) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_catalog_add(
            handle_, locale.empty() ? nullptr : locale.data(),
            static_cast<std::uint32_t>(locale.size()),
            key.empty() ? nullptr : key.data(),
            static_cast<std::uint32_t>(key.size()),
            pattern.empty() ? nullptr : pattern.data(),
            static_cast<std::uint32_t>(pattern.size())));
    }

    std::expected<std::string, Error>
    translate(const Locale &locale, std::string_view key) const {
        if (!detail::text_fits(key)) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        char *text = nullptr;
        const libliui_result result = libliui_ui_catalog_translate(
            handle_, locale.native_handle(),
            key.empty() ? nullptr : key.data(),
            static_cast<std::uint32_t>(key.size()), &text);
        return detail::take_text(text, result);
    }

    std::expected<std::string, Error>
    format(const Locale &locale, std::string_view key,
           std::span<const MessageArgument> arguments = {}) const {
        if (!detail::text_fits(key) ||
            arguments.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::vector<libliui_ui_message_argument> converted;
        converted.reserve(arguments.size());
        for (const MessageArgument &argument : arguments) {
            libliui_ui_message_argument entry{};
            entry.struct_size = sizeof(entry);
            switch (argument.kind) {
                case MessageArgument::Kind::text:
                    if (!detail::text_fits(argument.text)) {
                        return std::unexpected(
                            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
                    }
                    entry.kind = LIBLIUI_UI_MESSAGE_ARGUMENT_TEXT;
                    entry.text = argument.text.empty()
                                     ? nullptr
                                     : argument.text.data();
                    entry.text_length =
                        static_cast<std::uint32_t>(argument.text.size());
                    break;
                case MessageArgument::Kind::integer:
                    entry.kind = LIBLIUI_UI_MESSAGE_ARGUMENT_INTEGER;
                    entry.integer = argument.integer;
                    break;
                case MessageArgument::Kind::number:
                    entry.kind = LIBLIUI_UI_MESSAGE_ARGUMENT_NUMBER;
                    entry.number = argument.number;
                    break;
                case MessageArgument::Kind::date:
                    entry.kind = LIBLIUI_UI_MESSAGE_ARGUMENT_DATE;
                    entry.date_ms = argument.date_ms;
                    break;
            }
            converted.push_back(entry);
        }
        char *text = nullptr;
        const libliui_result result = libliui_ui_catalog_format(
            handle_, locale.native_handle(),
            key.empty() ? nullptr : key.data(),
            static_cast<std::uint32_t>(key.size()),
            converted.empty() ? nullptr : converted.data(),
            static_cast<std::uint32_t>(converted.size()), &text);
        return detail::take_text(text, result);
    }

    std::expected<std::string, Error>
    format(const Locale &locale, std::string_view key,
           std::initializer_list<MessageArgument> arguments) const {
        return format(
            locale, key,
            std::span<const MessageArgument>(arguments.begin(),
                                             arguments.size()));
    }

    std::expected<std::string, Error>
    format_number(const Locale &locale, double value) const {
        char *text = nullptr;
        const libliui_result result = libliui_ui_catalog_format_number(
            handle_, locale.native_handle(), value, &text);
        return detail::take_text(text, result);
    }

    std::expected<std::string, Error>
    format_date(const Locale &locale, std::int64_t epoch_ms) const {
        char *text = nullptr;
        const libliui_result result = libliui_ui_catalog_format_date(
            handle_, locale.native_handle(), epoch_ms, &text);
        return detail::take_text(text, result);
    }

    libliui_ui_catalog *native_handle() const noexcept {
        return handle_;
    }

private:
    explicit Catalog(libliui_ui_catalog *handle) noexcept
    : handle_(handle) {}

    libliui_ui_catalog *handle_ = nullptr;
};

} // namespace libliui::ui
