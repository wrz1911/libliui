#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <cstdio>

#include "libliui/ui/i18n.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    using namespace libliui::ui;

    auto locale = Locale::parse("zh_CN.UTF-8");
    check(locale.has_value(), "parse locale");
    if (!locale) {
        return 1;
    }
    check(locale->tag() == "zh-CN", "normalize locale tag");
    const auto fallbacks = locale->fallbacks();
    check(fallbacks == std::vector<std::string>{"zh-CN", "zh"},
          "locale fallbacks");

    auto catalog = Catalog::create();
    check(catalog.has_value(), "create catalog");
    if (!catalog) {
        return 1;
    }
    check(catalog->add("en", "greeting", "Hello, {0}!").has_value(),
          "add English greeting");
    check(catalog->add("zh-CN", "greeting", "你好，{0}！").has_value(),
          "add Chinese greeting");
    check(catalog->add("en", "items",
                       "{0, plural, one {# item} other {# items}}")
              .has_value(),
          "add plural pattern");

    auto translated = catalog->translate(*locale, "greeting");
    check(translated.has_value() && *translated == "你好，{0}！",
          "translate greeting");
    auto missing = catalog->translate(*locale, "missing");
    check(missing.has_value() && *missing == "missing",
          "missing key falls back to key");

    const std::array<MessageArgument, 1> arguments{
        MessageArgument::from_text("Ada")};
    auto formatted = catalog->format(
        *locale, "greeting",
        std::span<const MessageArgument>(arguments));
    check(formatted.has_value() && *formatted == "你好，Ada！",
          "format greeting");
    auto english = Locale::parse("en-US");
    check(english.has_value(), "parse English locale");
    if (english) {
        auto plural = catalog->format(
            *english, "items",
            {MessageArgument::from_integer(2)});
        check(plural.has_value() && *plural == "2 items",
              "format plural argument");
    }

    auto german = Locale::parse("de-DE");
    check(german.has_value(), "parse German locale");
    if (german) {
        auto number = catalog->format_number(*german, 1234.5);
        check(number.has_value() && *number == "1.234,5",
              "localized number");
        auto date = catalog->format_date(*german, 0);
        check(date.has_value() && !date->empty(),
              "localized date");
    }

    check(!catalog->load_file("/definitely/not/a/catalog").has_value(),
          "load_file reports a missing file");
    return failures == 0 ? 0 : 1;
}
