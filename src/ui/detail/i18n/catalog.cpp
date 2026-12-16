#include "i18n/catalog.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <utility>

#include <unicode/datefmt.h>
#include <unicode/fieldpos.h>
#include <unicode/fmtable.h>
#include <unicode/locid.h>
#include <unicode/msgfmt.h>
#include <unicode/numfmt.h>
#include <unicode/stringpiece.h>
#include <unicode/unistr.h>
#include <unicode/utypes.h>

namespace libliui::i18n {
    namespace {
        std::string trim(std::string_view text) {
            std::size_t begin = 0;
            while (begin < text.size() &&
                   std::isspace(static_cast<unsigned char>(text[begin]))) {
                ++begin;
            }
            std::size_t end = text.size();
            while (end > begin &&
                   std::isspace(static_cast<unsigned char>(text[end - 1]))) {
                --end;
            }
            return std::string(text.substr(begin, end - begin));
        }

        std::string utf8(const icu::UnicodeString &text) {
            std::string result;
            text.toUTF8String(result);
            return result;
        }

        icu::UnicodeString unicode(std::string_view text) {
            return icu::UnicodeString::fromUTF8(
                icu::StringPiece(text.data(),
                                 static_cast<int32_t>(text.size())));
        }

        std::string canonical_locale(std::string_view raw) {
            std::string tag(raw);
            const std::size_t end = tag.find_first_of(".@");
            if (end != std::string::npos) {
                tag.resize(end);
            }
            std::replace(tag.begin(), tag.end(), '_', '-');
            tag = trim(tag);
            if (tag.empty() || tag == "C" || tag == "c" || tag == "POSIX" ||
                tag == "posix") {
                return "en-US";
            }
            UErrorCode status = U_ZERO_ERROR;
            const icu::Locale locale = icu::Locale::forLanguageTag(
                icu::StringPiece(tag.data(), static_cast<int32_t>(tag.size())),
                status);
            if (U_FAILURE(status) || locale.isBogus()) {
                return "en-US";
            }
            std::string canonical = locale.toLanguageTag<std::string>(status);
            if (U_FAILURE(status)) {
                return "en-US";
            }
            return canonical.empty() ? "en-US" : canonical;
        }

        icu::Locale icu_locale(std::string_view tag) {
            UErrorCode status = U_ZERO_ERROR;
            const std::string normalized = canonical_locale(tag);
            icu::Locale locale = icu::Locale::forLanguageTag(
                icu::StringPiece(normalized.data(),
                                 static_cast<int32_t>(normalized.size())),
                status);
            if (U_FAILURE(status) || locale.isBogus()) {
                return icu::Locale::getDefault();
            }
            return locale;
        }

        bool append_utf8(std::string &out, std::uint32_t codepoint) {
            if (codepoint <= 0x7F) {
                out.push_back(static_cast<char>(codepoint));
            } else if (codepoint <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
                out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
            } else if (codepoint >= 0xD800 && codepoint <= 0xDFFF) {
                return false;
            } else if (codepoint <= 0xFFFF) {
                out.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
                out.push_back(
                    static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
            } else if (codepoint <= 0x10FFFF) {
                out.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
                out.push_back(
                    static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
                out.push_back(
                    static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
            } else {
                return false;
            }
            return true;
        }

        bool unescape(std::string_view input, std::string &output) {
            for (std::size_t i = 0; i < input.size(); ++i) {
                const char c = input[i];
                if (c != '\\') {
                    output.push_back(c);
                    continue;
                }
                if (++i >= input.size()) {
                    return false;
                }
                switch (input[i]) {
                    case 'n':
                        output.push_back('\n');
                        break;
                    case 'r':
                        output.push_back('\r');
                        break;
                    case 't':
                        output.push_back('\t');
                        break;
                    case '\\':
                    case '=':
                        output.push_back(input[i]);
                        break;
                    case 'u': {
                        if (i + 4 >= input.size()) {
                            return false;
                        }
                        std::uint32_t codepoint = 0;
                        for (std::size_t digit = 0; digit < 4; ++digit) {
                            const char h = input[i + 1 + digit];
                            codepoint <<= 4;
                            if (h >= '0' && h <= '9') {
                                codepoint += static_cast<std::uint32_t>(h - '0');
                            } else if (h >= 'a' && h <= 'f') {
                                codepoint +=
                                    static_cast<std::uint32_t>(h - 'a' + 10);
                            } else if (h >= 'A' && h <= 'F') {
                                codepoint +=
                                    static_cast<std::uint32_t>(h - 'A' + 10);
                            } else {
                                return false;
                            }
                        }
                        i += 4;
                        if (!append_utf8(output, codepoint)) {
                            return false;
                        }
                        break;
                    }
                    default:
                        return false;
                }
            }
            return true;
        }
    } // namespace

    Locale::Locale(std::string tag)
    : tag_(canonical_locale(tag)) {}

    Locale Locale::parse(std::string_view text) {
        return Locale(std::string(text));
    }

    Locale Locale::from_environment() {
        for (const char *name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
            const char *value = std::getenv(name);
            if (value != nullptr && *value != '\0') {
                return parse(value);
            }
        }
        return parse("en-US");
    }

    std::vector<std::string> Locale::fallbacks() const {
        std::vector<std::string> result;
        if (tag_.empty()) {
            return result;
        }
        result.push_back(tag_);
        std::string_view rest = tag_;
        while (true) {
            const std::size_t cut = rest.rfind('-');
            if (cut == std::string_view::npos) {
                break;
            }
            rest = rest.substr(0, cut);
            result.emplace_back(rest);
        }
        return result;
    }

    MessageArgument MessageArgument::from_text(std::string value) {
        return MessageArgument{.kind = Kind::text, .text = std::move(value)};
    }

    MessageArgument MessageArgument::from_integer(std::int64_t value) {
        return MessageArgument{.kind = Kind::integer, .integer = value};
    }

    MessageArgument MessageArgument::from_number(double value) {
        return MessageArgument{.kind = Kind::number, .number = value};
    }

    MessageArgument MessageArgument::from_date(std::int64_t epoch_ms) {
        return MessageArgument{.kind = Kind::date, .date_ms = epoch_ms};
    }

    const std::string *Catalog::find(std::string_view locale,
                                     std::string_view key) const {
        const Locale parsed = Locale::parse(locale);
        for (const std::string &tag : parsed.fallbacks()) {
            const auto language = messages_.find(tag);
            if (language == messages_.end()) {
                continue;
            }
            const auto message = language->second.find(key);
            if (message != language->second.end()) {
                return &message->second;
            }
        }
        return nullptr;
    }

    bool Catalog::load_file(std::string_view path, std::string *error) {
        if (error != nullptr) {
            error->clear();
        }
        std::ifstream input{std::string(path)};
        if (!input) {
            if (error != nullptr) {
                *error = "cannot open catalog file";
            }
            return false;
        }
        Catalog parsed;
        std::string section;
        std::string line;
        std::size_t line_number = 0;
        auto fail = [&](std::string message) {
            if (error != nullptr) {
                *error = "line " + std::to_string(line_number) + ": " +
                         std::move(message);
            }
            return false;
        };
        while (std::getline(input, line)) {
            ++line_number;
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            const std::string text = trim(line);
            if (text.empty() || text.front() == '#') {
                continue;
            }
            if (text.front() == '[') {
                const std::size_t close = text.find(']');
                if (close == std::string::npos ||
                    !trim(text.substr(close + 1)).empty()) {
                    return fail("invalid locale section");
                }
                section = Locale::parse(text.substr(1, close - 1)).tag();
                if (section.empty()) {
                    return fail("empty locale section");
                }
                continue;
            }
            if (section.empty()) {
                return fail("entry before locale section");
            }
            const std::size_t equals = text.find('=');
            if (equals == std::string::npos) {
                return fail("entry has no '='");
            }
            const std::string key = trim(text.substr(0, equals));
            if (key.empty()) {
                return fail("entry has an empty key");
            }
            const std::string raw_pattern = trim(text.substr(equals + 1));
            std::string pattern;
            pattern.reserve(raw_pattern.size());
            if (!unescape(raw_pattern, pattern)) {
                return fail("invalid escape in pattern");
            }
            parsed.messages_[section][key] = std::move(pattern);
        }
        for (auto &[language, entries] : parsed.messages_) {
            auto &destination = messages_[language];
            for (auto &[key, pattern] : entries) {
                destination[key] = std::move(pattern);
            }
        }
        return true;
    }

    void Catalog::add(std::string_view locale, std::string_view key,
                      std::string_view pattern) {
        if (key.empty()) {
            return;
        }
        const std::string tag = Locale::parse(locale).tag();
        messages_[tag][std::string(key)] = std::string(pattern);
    }

    std::string Catalog::translate(std::string_view locale,
                                   std::string_view key) const {
        const std::string *pattern = find(locale, key);
        return pattern != nullptr ? *pattern : std::string(key);
    }

    std::string Catalog::format(
        std::string_view locale, std::string_view key,
        std::span<const MessageArgument> arguments) const {
        const std::string *pattern = find(locale, key);
        if (pattern == nullptr) {
            return std::string(key);
        }
        UErrorCode status = U_ZERO_ERROR;
        icu::MessageFormat formatter(unicode(*pattern), icu_locale(locale),
                                     status);
        if (U_FAILURE(status)) {
            return std::string(key);
        }
        std::vector<icu::Formattable> values;
        values.reserve(arguments.size());
        for (const MessageArgument &argument : arguments) {
            switch (argument.kind) {
                case MessageArgument::Kind::text:
                    values.emplace_back(unicode(argument.text));
                    break;
                case MessageArgument::Kind::integer:
                    values.emplace_back(argument.integer);
                    break;
                case MessageArgument::Kind::number:
                    values.emplace_back(argument.number);
                    break;
                case MessageArgument::Kind::date:
                    values.emplace_back(static_cast<UDate>(argument.date_ms),
                                        icu::Formattable::kIsDate);
                    break;
            }
        }
        icu::UnicodeString result;
        icu::FieldPosition position(0);
        formatter.format(values.empty() ? nullptr : values.data(),
                         static_cast<int32_t>(values.size()), result, position,
                         status);
        if (U_FAILURE(status)) {
            return std::string(key);
        }
        return utf8(result);
    }

    std::string Catalog::format_number(std::string_view locale,
                                       double value) const {
        UErrorCode status = U_ZERO_ERROR;
        std::unique_ptr<icu::NumberFormat> formatter(
            icu::NumberFormat::createInstance(icu_locale(locale), status));
        if (U_FAILURE(status) || formatter == nullptr) {
            return {};
        }
        icu::UnicodeString result;
        formatter->format(value, result);
        return utf8(result);
    }

    std::string Catalog::format_date(std::string_view locale,
                                     std::int64_t epoch_ms) const {
        std::unique_ptr<icu::DateFormat> formatter(icu::DateFormat::createDateInstance(
            icu::DateFormat::kShort, icu_locale(locale)));
        if (formatter == nullptr) {
            return {};
        }
        icu::UnicodeString result;
        formatter->format(static_cast<UDate>(epoch_ms), result);
        return utf8(result);
    }

} // namespace libliui::i18n
