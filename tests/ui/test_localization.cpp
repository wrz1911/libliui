#include <algorithm>
#include <array>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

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
