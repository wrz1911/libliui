#pragma once

#include <cstdint>
#include <initializer_list>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace libliui::i18n {

// A normalized BCP 47-style locale tag. Empty or C/POSIX locales map to
// en-US so that message formatting always has a usable locale.
class Locale {
public:
    Locale() = default;
    explicit Locale(std::string tag);

    static Locale parse(std::string_view text);
    // LC_ALL, then LC_MESSAGES, then LANG.
    static Locale from_environment();

    const std::string &tag() const {
        return tag_;
    }
    // zh-Hans-CN -> zh-Hans-CN, zh-Hans, zh.
    std::vector<std::string> fallbacks() const;
    bool empty() const {
        return tag_.empty();
    }

private:
    std::string tag_;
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
    std::int64_t date_ms = 0; // milliseconds since the Unix epoch

    static MessageArgument from_text(std::string value);
    static MessageArgument from_integer(std::int64_t value);
    static MessageArgument from_number(double value);
    static MessageArgument from_date(std::int64_t epoch_ms);
};

// A locale -> key -> ICU MessageFormat pattern catalog.
class Catalog {
public:
    // Parses sections and entries:
    //   [zh-CN]
    //   greeting = 你好，{0}！
    // Supports \n, \r, \t, \\ and \uXXXX escapes in patterns. Loading into an
    // existing catalog merges entries; a syntax error leaves it unchanged.
    bool load_file(std::string_view path, std::string *error = nullptr);
    void add(std::string_view locale, std::string_view key,
             std::string_view pattern);

    // Locale fallback lookup; unknown keys fall back to the key itself.
    std::string translate(std::string_view locale, std::string_view key) const;
    // Formats an ICU MessageFormat pattern with positional arguments.
    // Missing keys or invalid patterns fall back to the key.
    std::string format(std::string_view locale, std::string_view key,
                       std::span<const MessageArgument> arguments = {}) const;
    std::string format(std::string_view locale, std::string_view key,
                       std::initializer_list<MessageArgument> arguments) const {
        return format(locale, key,
                      std::span<const MessageArgument>(arguments.begin(),
                                                       arguments.size()));
    }
    std::string format_number(std::string_view locale, double value) const;
    // Short date format; dates use the process's default time zone.
    std::string format_date(std::string_view locale, std::int64_t epoch_ms) const;

private:
    const std::string *find(std::string_view locale,
                            std::string_view key) const;

    using Messages = std::map<std::string, std::string, std::less<>>;
    std::map<std::string, Messages, std::less<>> messages_;
};

} // namespace libliui::i18n
