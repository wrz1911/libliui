#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "i18n/catalog.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"
#include "ui/theme.hpp"
#include "ui/ui.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool asked(std::vector<std::string> &keys, std::string_view key) {
    return std::ranges::any_of(keys, [&](const std::string &requested) {
        return requested == key;
    });
}

struct EnvironmentValue {
    std::string name;
    std::optional<std::string> value;

    explicit EnvironmentValue(const char *variable)
    : name(variable) {
        if (const char *current = std::getenv(variable)) {
            value = current;
        }
    }
    ~EnvironmentValue() {
        if (value) {
            (void)setenv(name.c_str(), value->c_str(), 1);
        } else {
            (void)unsetenv(name.c_str());
        }
    }
    EnvironmentValue(const EnvironmentValue &) = delete;
    EnvironmentValue &operator=(const EnvironmentValue &) = delete;
};

} // namespace

int main() {
    using namespace libliui::ui;

    Ui ui;
    check(ui.translate("Hello") == "Hello", "translation falls back without translator");
    std::vector<std::string> requested;
    ui.set_translator([&](std::string_view key) -> std::string {
        requested.emplace_back(key);
        if (key == "Empty") {
            return {};
        }
        if (key == "Throw") {
            throw std::runtime_error("translator failure");
        }
        return "译:" + std::string(key);
    });
    check(ui.translate("Hello") == "译:Hello", "translator replaces text");
    check(ui.translate("Empty") == "Empty", "empty translation falls back to key");
    check(ui.translate("Throw") == "Throw", "translator exception falls back to key");
    check(asked(requested, "Hello") && asked(requested, "Empty") &&
              asked(requested, "Throw"),
          "translator receives the requested keys");
    ui.clear_translator();
    check(ui.translate("Hello") == "Hello", "cleared translator falls back to key");

    using namespace libliui::i18n;
    check(Locale::parse("zh_CN.UTF-8").tag() == "zh-CN",
          "locale parsing normalizes underscores and drops encoding");
    check(Locale::parse("en_US.UTF-8@euro").tag() == "en-US",
          "locale parsing drops modifiers");
    check(Locale::parse("C").tag() == "en-US",
          "C locale maps to a usable default");
    check(Locale::parse("POSIX").tag() == "en-US",
          "POSIX locale maps to a usable default");
    check(Locale::parse("zh-Hans-CN").fallbacks() ==
              std::vector<std::string>{"zh-Hans-CN", "zh-Hans", "zh"},
          "locale fallbacks drop trailing subtags");

    {
        EnvironmentValue lc_all{"LC_ALL"};
        EnvironmentValue lc_messages{"LC_MESSAGES"};
        EnvironmentValue lang{"LANG"};
        (void)setenv("LC_ALL", "fr_FR.UTF-8", 1);
        (void)setenv("LC_MESSAGES", "de_DE.UTF-8", 1);
        (void)setenv("LANG", "es_ES.UTF-8", 1);
        check(Locale::from_environment().tag() == "fr-FR",
              "LC_ALL has locale precedence");
        (void)unsetenv("LC_ALL");
        check(Locale::from_environment().tag() == "de-DE",
              "LC_MESSAGES follows LC_ALL");
        (void)unsetenv("LC_MESSAGES");
        check(Locale::from_environment().tag() == "es-ES",
              "LANG is the final locale source");
    }

    Catalog catalog;
    catalog.add("en", "greeting", "Hello, {0}!");
    catalog.add("en", "items", "{0, plural, one {# item} other {# items}}");
    catalog.add("en", "when", "{0, date, medium}");
    catalog.add("zh-CN", "greeting", "你好，{0}！");
    catalog.add("zh", "only-zh", "仅中文");
    catalog.add("en", "bad", "{0, plural,");
    check(catalog.translate("zh-CN", "greeting") == "你好，{0}！",
          "catalog translation uses the exact locale");
    check(catalog.translate("zh-CN", "only-zh") == "仅中文",
          "catalog translation falls back to the base locale");
    check(catalog.translate("fr-FR", "missing") == "missing",
          "missing catalog keys fall back to the key");
    check(catalog.format("en-US", "greeting",
                         {MessageArgument::from_text("Ada")}) ==
              "Hello, Ada!",
          "catalog formats text arguments");
    check(catalog.format("zh-CN", "greeting",
                         {MessageArgument::from_text("Ada")}) ==
              "你好，Ada！",
          "catalog formats localized text arguments");
    check(catalog.format("en-US", "items",
                         {MessageArgument::from_integer(1)}) == "1 item",
          "catalog plural selects the one form");
    check(catalog.format("en-US", "items",
                         {MessageArgument::from_integer(2)}) == "2 items",
          "catalog plural selects the other form");
    check(catalog.format("en-US", "when",
                         {MessageArgument::from_date(1718452800000)})
                  .find("2024") != std::string::npos,
          "catalog formats date arguments");
    check(catalog.format("en-US", "bad",
                         {MessageArgument::from_integer(1)}) == "bad",
          "invalid message patterns fall back to the key");
    check(catalog.format_number("de-DE", 1234.5) == "1.234,5",
          "number formatting follows the locale");
    check(catalog.format_number("en-US", 1234.5) == "1,234.5",
          "number formatting uses English separators");
    check(!catalog.format_date("en-US", 0).empty(),
          "short date formatting produces text");

    const std::filesystem::path catalog_path =
        std::filesystem::temp_directory_path() /
        "libliui-i18n-catalog.messages";
    {
        std::ofstream file(catalog_path);
        file << "# localization fixture\n"
             << "[en]\n"
             << "greeting = Hello, {0}!\n"
             << "escaped = line1\\nline2\n"
             << "unicode = \\u4f60\\u597d\n"
             << "[zh]\n"
             << "greeting = 你好\n";
    }
    Catalog loaded;
    std::string error;
    check(loaded.load_file(catalog_path.string(), &error),
          "message catalog file loads");
    check(loaded.translate("en-US", "greeting") == "Hello, {0}!" &&
              loaded.translate("en-US", "escaped") == "line1\nline2" &&
              loaded.translate("en-US", "unicode") == "你好" &&
              loaded.translate("zh-CN", "greeting") == "你好",
          "catalog file entries and escapes load correctly");
    {
        std::ofstream invalid(catalog_path);
        invalid << "[en]\nbroken line without equals\n";
    }
    check(!loaded.load_file(catalog_path.string(), &error) &&
              error.find("line 2") != std::string::npos,
          "invalid catalog files report the line number");
    std::error_code ignored;
    std::filesystem::remove(catalog_path, ignored);

    Catalog translated;
    translated.add("zh-CN", "Close", "关闭");
    const Locale zh = Locale::parse("zh-CN");
    ui.set_translator([&](std::string_view key) {
        return translated.translate(zh.tag(), key);
    });
    check(ui.translate("Close") == "关闭",
          "message catalog plugs into Ui::translate");
    ui.clear_translator();

    libliui::text::Fonts fonts{};
    libliui::text::Shaper shaper{fonts};
    Painter painter{shaper, fonts};
    const Theme theme = Theme::light();

    Ui tabs_ui;
    std::vector<std::string> tabs_requested;
    tabs_ui.set_translator([&](std::string_view key) {
        tabs_requested.emplace_back(key);
        return "译:" + std::string(key);
    });
    FrameInput tabs_input;
    painter.begin(1.0f, 0.0f, 0.0f);
    tabs_ui.begin(painter, theme, 400.0f, 300.0f, 0.0, tabs_input);
    static constexpr std::array<std::string_view, 6> long_labels{
        "First", "Second", "Third", "Fourth", "Fifth", "Sixth"};
    int selected = 0;
    (void)tabs_ui.tabs(tabs_ui.id("localization-tabs"), {0, 0, 80, 30}, long_labels,
                       selected);
    tabs_ui.end();
    check(asked(tabs_requested, "More"),
          "overflow tabs request the translated More label");

    Ui dialog_ui;
    std::vector<std::string> dialog_requested;
    dialog_ui.set_translator([&](std::string_view key) {
        dialog_requested.emplace_back(key);
        return "译:" + std::string(key);
    });
    dialog_ui.confirm("Title", "Detail", "Confirm", "", [] {});
    FrameInput dialog_input;
    for (int frame = 0; frame < 3; ++frame) {
        painter.begin(1.0f, 0.0f, 0.0f);
        dialog_ui.begin(painter, theme, 400.0f, 300.0f, static_cast<double>(frame) * 0.1,
                        dialog_input);
        dialog_ui.end();
    }
    check(asked(dialog_requested, "Cancel") && asked(dialog_requested, "Close"),
          "confirm modal requests translated Cancel and Close labels");
    check(!asked(dialog_requested, "Confirm"),
          "app-provided action label is not automatically translated");

    if (failures != 0) {
        return 1;
    }
    std::printf("UI localization test passed\n");
    return 0;
}
