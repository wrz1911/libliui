#include <cstdio>
#include <string>

#include "libliui/ui/theme.hpp"
#include "libliui/xun.hpp"
#include "libliui/xun_json.hpp"

namespace {

bool check(bool value, const char *message) {
    if (!value) {
        std::fprintf(stderr, "xun json test: %s\n", message);
    }
    return value;
}

} // namespace

int main() {
    using namespace libliui::xun;
    using libliui::xun::json::Error;

    const char *text = R"({
        "revision": 3,
        "root": {
            "id": "root",
            "kind": "column",
            "role": "panel",
            "layout": {
                "width": {"mode": "fill"},
                "height": {"mode": "hug"},
                "padding": {"token": "lg"},
                "gap": {"token": "md"}
            },
            "children": [{
                "id": "title",
                "kind": "text",
                "role": "title",
                "state": "hover",
                "state_style": {"hover": {"text_color": "danger"}},
                "text": "Hello",
                "layout": {
                    "width": {"mode": "fill"},
                    "height": {"mode": "hug"}
                }
            }]
        }
    })";
    const auto parsed_json = libliui::xun::json::scene_from_json(text);
    if (!check(parsed_json.has_value(), "parse scene JSON") ||
        !check(parsed_json->revision == 3 &&
                   parsed_json->root.id == "root" &&
                   parsed_json->root.children.size() == 1 &&
                   parsed_json->root.children[0].state == State::hover &&
                   parsed_json->root.children[0].state_style.hover.has_value() &&
                   parsed_json->root.layout.padding.left.token ==
                       SpaceToken::lg,
               "parsed scene fields")) {
        return 1;
    }

    auto theme = libliui::ui::Theme::create(libliui::ui::ThemeKind::dark);
    auto engine = Engine::create();
    if (!check(theme.has_value() && engine.has_value(),
               "create theme and engine")) {
        return 1;
    }
    const auto plan =
        engine->solve(*theme, *parsed_json, Viewport{360.0f, 480.0f});
    if (!check(plan.has_value() && plan->root.children.size() == 1 &&
                   plan->root.children[0].style.text_color ==
                       libliui::ui::ThemeColor::danger,
               "state style resolves through JSON")) {
        return 1;
    }

    const std::string scene_text =
        libliui::xun::json::scene_to_json(*parsed_json);
    if (!check(scene_text.find("\"kind\":\"column\"") != std::string::npos,
               "scene JSON output") ||
        !check(libliui::xun::json::scene_from_json(scene_text).has_value(),
               "scene JSON round trips")) {
        return 1;
    }
    const std::string catalog_text =
        libliui::xun::json::catalog_to_json(catalog());
    if (!check(catalog_text.find("\"schema_version\":\"xun-0.1\"") !=
                   std::string::npos &&
                   catalog_text.find("\"states\"") != std::string::npos,
               "catalog JSON output")) {
        return 1;
    }
    const std::string plan_text = libliui::xun::json::plan_to_json(*plan);
    if (!check(plan_text.find("\"revision\":3") != std::string::npos &&
                   plan_text.find("\"diagnostics\"") != std::string::npos &&
                   plan_text.find("\"text\"") != std::string::npos,
               "plan JSON output")) {
        return 1;
    }
    const std::string validation_text =
        libliui::xun::json::validation_to_json(validate(*plan));
    if (!check(validation_text.find("\"ok\":true") != std::string::npos,
               "validation JSON output")) {
        return 1;
    }

    const auto bad = libliui::xun::json::scene_from_json("{");
    const auto unknown_kind = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"x","kind":"bogus"}})");
    const auto unknown_field = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"x","kind":"column"},"junk":1})");
    if (!check(!bad.has_value() && !unknown_kind.has_value() &&
                   unknown_kind.error().message.find("unknown kind") !=
                       std::string::npos &&
                   !unknown_field.has_value() &&
                   unknown_field.error().message.find("unknown JSON field") !=
                       std::string::npos,
               "JSON errors reject malformed scenes")) {
        return 1;
    }

    std::printf("xun JSON test passed\n");
    return 0;
}
