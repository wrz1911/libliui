#include <cmath>
#include <cstdio>
#include <set>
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

bool near(float left, float right, float epsilon = 0.01f) {
    return std::abs(left - right) <= epsilon;
}

using JsonValue = libliui::xun::json::detail::Value;
using JsonArray = libliui::xun::json::detail::Array;
using JsonObject = libliui::xun::json::detail::Object;

std::optional<JsonValue> parse_json(std::string_view text) {
    libliui::xun::json::detail::Parser parser(text);
    auto parsed = parser.parse();
    if (!parsed) {
        return std::nullopt;
    }
    return std::move(*parsed);
}

std::set<std::string> string_set(const JsonValue &value) {
    std::set<std::string> result;
    const auto &array = std::get<JsonArray>(value.data);
    for (const JsonValue &item : array) {
        result.insert(std::get<std::string>(item.data));
    }
    return result;
}

bool matches_schema(const JsonValue &schema, const JsonObject &actual) {
    const auto &object = std::get<JsonObject>(schema.data);
    const auto required = string_set(object.at("required"));
    const auto optional = string_set(object.at("optional"));
    std::set<std::string> allowed = required;
    allowed.insert(optional.begin(), optional.end());
    for (const auto &[key, value] : actual) {
        (void)value;
        if (allowed.find(key) == allowed.end()) {
            return false;
        }
    }
    for (const std::string &key : required) {
        if (actual.find(key) == actual.end()) {
            return false;
        }
    }
    return true;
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
                    "height": {"mode": "hug"},
                    "clip": true,
                    "align_x": "center"
                },
                "style": {"radius": 4}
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
                   parsed_json->root.children[0].layout.clip &&
                   parsed_json->root.children[0].layout.align_x ==
                       Align::center &&
                   parsed_json->root.children[0].style.radius.has_value() &&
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
    const auto role_scene = libliui::xun::json::scene_from_json(
        R"({"roles":[{"name":"app.title","style":{"text_role":"title","text_color":"danger"}},{"name":"app.box","style":{"fill":"surface"},"state_style":{"hover":{"fill":"accent"}}}],"root":{"id":"r","kind":"text","role":"app.title","text":"Role","layout":{"width":{"mode":"fixed","value":100}}}})");
    if (!check(role_scene.has_value() && role_scene->roles.size() == 2 &&
                   role_scene->root.role_name == "app.title",
               "parse scene role recipes") ||
        !check(role_scene.has_value() &&
                   engine->solve(*theme, *role_scene,
                                 Viewport{200.0f, 100.0f})
                       .has_value(),
               "solve scene role recipe")) {
        return 1;
    }
    if (const auto role_plan = engine->solve(
            *theme, *role_scene, Viewport{200.0f, 100.0f});
        role_plan) {
        if (!check(role_plan->root.style.text_color ==
                       libliui::ui::ThemeColor::danger,
                   "scene role recipe resolves style")) {
            return 1;
        }
    }
    const auto image_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"image-root","kind":"image","image":"hero","layout":{"width":{"mode":"fixed","value":80},"height":{"mode":"fixed","value":40}}}})");
    if (!check(image_scene.has_value() &&
                   image_scene->root.kind == Kind::image &&
                   image_scene->root.image == "hero" &&
                   libliui::xun::json::scene_to_json(*image_scene).find(
                       "\"image\":\"hero\"") != std::string::npos,
               "parse/serialize image node") ||
        !check(image_scene.has_value() &&
                   engine->solve(*theme, *image_scene,
                                 Viewport{200.0f, 100.0f})
                       .has_value(),
               "solve image node")) {
        return 1;
    }
    const auto hit_transparent_scene =
        libliui::xun::json::scene_from_json(
            R"({"root":{"id":"hit-root","kind":"overlay","hit_transparent":true,"layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":100}}}})");
    if (!check(hit_transparent_scene.has_value() &&
                   hit_transparent_scene->root.hit_transparent &&
                   libliui::xun::json::scene_to_json(
                       *hit_transparent_scene)
                           .find("\"hit_transparent\":true") !=
                       std::string::npos,
               "parse/serialize hit_transparent")) {
        return 1;
    }
    const auto aligned_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"aligned","kind":"text","role":"body","text":"M","style":{"text_align":"center"},"layout":{"width":{"mode":"fixed","value":200},"height":{"mode":"fixed","value":40}}}})");
    if (!check(aligned_scene.has_value() &&
                   aligned_scene->root.style.text_align.has_value() &&
                   *aligned_scene->root.style.text_align ==
                       libliui::xun::Align::center &&
                   libliui::xun::json::scene_to_json(*aligned_scene)
                           .find("\"text_align\":\"center\"") !=
                       std::string::npos,
               "parse/serialize text_align")) {
        return 1;
    }
    const auto layout_exempt_scene =
        libliui::xun::json::scene_from_json(
            R"({"root":{"id":"exempt","kind":"overlay","layout_exempt":true,"layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":100}}}})");
    if (!check(layout_exempt_scene.has_value() &&
                   layout_exempt_scene->root.layout_exempt &&
                   libliui::xun::json::scene_to_json(
                       *layout_exempt_scene)
                           .find("\"layout_exempt\":true") !=
                       std::string::npos,
               "parse/serialize layout_exempt")) {
        return 1;
    }
    const auto aspect_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"aspect-root","kind":"grid","layout":{"width":{"mode":"fill"},"height":{"mode":"hug"},"aspect":1.5,"columns":3}}})");
    if (!check(aspect_scene.has_value() &&
                   aspect_scene->root.layout.aspect.has_value() &&
                   near(*aspect_scene->root.layout.aspect, 1.5f) &&
                   libliui::xun::json::scene_to_json(*aspect_scene)
                           .find("\"aspect\":1.5") !=
                       std::string::npos,
               "parse/serialize layout aspect")) {
        return 1;
    }
    const auto scale_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"scale-root","kind":"text","role":"body","text":"A","style":{"text_scale":0.5},"layout":{"width":{"mode":"fixed","value":200},"height":{"mode":"fixed","value":40}}}})");
    if (!check(scale_scene.has_value() &&
                   scale_scene->root.style.text_scale.has_value() &&
                   near(*scale_scene->root.style.text_scale, 0.5f) &&
                   libliui::xun::json::scene_to_json(*scale_scene)
                           .find("\"text_scale\":0.5") !=
                       std::string::npos,
               "parse/serialize text_scale")) {
        return 1;
    }
    const auto mix_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"mix-root","kind":"text","role":"body","text":"M","style":{"text_mix":{"from":"text","to":"accent","amount":0.5}},"layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":40}}}})");
    if (!check(mix_scene.has_value() &&
                   mix_scene->root.style.text_mix.has_value() &&
                   near(mix_scene->root.style.text_mix->amount, 0.5f) &&
                   libliui::xun::json::scene_to_json(*mix_scene)
                           .find("\"text_mix\"") != std::string::npos,
               "parse/serialize color mix")) {
        return 1;
    }
    const auto alternate_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"alternate-root","kind":"text","role":"body","text":"A","style":{"font_family":"alternate"},"layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":40}}}})");
    if (!check(alternate_scene.has_value() &&
                   alternate_scene->root.style.font_family ==
                       libliui::xun::FontFamily::alternate &&
                   libliui::xun::json::scene_to_json(*alternate_scene)
                           .find("\"font_family\":\"alternate\"") !=
                       std::string::npos,
               "parse/serialize alternate font family")) {
        return 1;
    }
    const auto custom_color_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"custom-color-root","kind":"text","role":"body","text":"A","style":{"custom_text_color":"brand","custom_fill":"brand"},"layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":40}}}})");
    if (!check(custom_color_scene.has_value() &&
                   custom_color_scene->root.style.custom_text_color ==
                       "brand" &&
                   custom_color_scene->root.style.custom_fill == "brand" &&
                   libliui::xun::json::scene_to_json(*custom_color_scene)
                           .find("\"custom_text_color\":\"brand\"") !=
                       std::string::npos,
               "parse/serialize custom theme color fields")) {
        return 1;
    }
    const auto ui_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"ui-root","kind":"ui","ui":"button","layout":{"width":{"mode":"fixed","value":80},"height":{"mode":"fixed","value":40}}}})");
    if (!check(ui_scene.has_value() && ui_scene->root.ui == "button" &&
                   libliui::xun::json::scene_to_json(*ui_scene)
                           .find("\"ui\":\"button\"") !=
                       std::string::npos,
               "parse/serialize ui control nodes")) {
        return 1;
    }
    const auto channel_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"channel-root","kind":"text","role":"body","text":"A","style":{"opacity_channel":"fade","text_mix":{"from":"text","to":"accent","amount_channel":"mix"}},"layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":40}}}})");
    if (!check(channel_scene.has_value() &&
                   channel_scene->root.style.opacity_channel == "fade" &&
                   channel_scene->root.style.text_mix &&
                   channel_scene->root.style.text_mix->amount_channel == "mix" &&
                   libliui::xun::json::scene_to_json(*channel_scene)
                           .find("\"amount_channel\":\"mix\"") !=
                       std::string::npos,
               "parse/serialize animation channel references")) {
        return 1;
    }
    const auto scroll_channel_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"scroll-root","kind":"scroll","layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":100},"scroll_axis":"vertical","scroll_y_channel":"scroll.y"}}})");
    if (!check(scroll_channel_scene.has_value() &&
                   scroll_channel_scene->root.layout.scroll_y_channel ==
                       "scroll.y" &&
                   libliui::xun::json::scene_to_json(*scroll_channel_scene)
                           .find("\"scroll_y_channel\":\"scroll.y\"") !=
                       std::string::npos,
               "parse/serialize scroll animation channel")) {
        return 1;
    }
    const auto node_scale_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"scale-root","kind":"text","style":{"scale":0.75,"scale_channel":"press.scale"},"layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":40}}}})");
    if (!check(node_scale_scene.has_value() &&
                   node_scale_scene->root.style.scale == 0.75f &&
                   node_scale_scene->root.style.scale_channel == "press.scale" &&
                   libliui::xun::json::scene_to_json(*node_scale_scene)
                           .find("\"scale\":0.75") != std::string::npos &&
                   libliui::xun::json::scene_to_json(*node_scale_scene)
                           .find("\"scale_channel\":\"press.scale\"") !=
                       std::string::npos,
               "parse/serialize node scale fields")) {
        return 1;
    }
    const auto shrink_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"shrink-root","kind":"text","role":"body","text":"A","layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":1},"shrink_text":true,"min_text_scale":0.25}}})");
    if (!check(shrink_scene.has_value() &&
                   shrink_scene->root.layout.shrink_text &&
                   shrink_scene->root.layout.min_text_scale.has_value() &&
                   near(*shrink_scene->root.layout.min_text_scale, 0.25f) &&
                   libliui::xun::json::scene_to_json(*shrink_scene)
                           .find("\"shrink_text\":true") !=
                       std::string::npos,
               "parse/serialize text shrink layout")) {
        return 1;
    }
    const auto span_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"span-root","kind":"text","role":"body","spans":[{"text":"A","text_color":"danger","text_role":"caption"},{"text":"B","text_color":"accent","text_role":"display"}],"layout":{"width":{"mode":"fixed","value":200},"height":{"mode":"fixed","value":40}}}})");
    if (!check(span_scene.has_value() &&
                   span_scene->root.spans.size() == 2 &&
                   span_scene->root.spans[0].text_color.has_value() &&
                   *span_scene->root.spans[0].text_color ==
                       libliui::ui::ThemeColor::danger &&
                   span_scene->root.spans[0].text_role ==
                       libliui::ui::TextRole::caption &&
                   libliui::xun::json::scene_to_json(*span_scene)
                           .find("\"text_role\":\"caption\"") !=
                       std::string::npos,
               "parse/serialize text spans")) {
        return 1;
    }
    const auto span_plan =
        engine->solve(*theme, *span_scene, Viewport{200.0f, 100.0f});
    if (!check(span_plan.has_value() &&
                   libliui::xun::json::plan_to_json(*span_plan)
                           .find("\"text_role\":\"caption\"") !=
                       std::string::npos &&
                   libliui::xun::json::plan_to_json(*span_plan)
                           .find("\"style\"") != std::string::npos,
               "plan JSON reports text_spans")) {
        return 1;
    }
    const auto limited_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"limit","kind":"text","role":"body","text":"This is a long enough sentence to need truncation when the width is narrow","layout":{"width":{"mode":"fixed","value":120},"height":{"mode":"hug"},"max_lines":1,"overflow":"ellipsis"}}})");
    if (!check(limited_scene.has_value() &&
                   limited_scene->root.layout.max_lines == 1 &&
                   limited_scene->root.layout.overflow ==
                       TextOverflow::ellipsis,
               "parse max_lines and ellipsis")) {
        return 1;
    }
    if (limited_scene) {
        const auto limited_plan = engine->solve(
            *theme, *limited_scene, Viewport{200.0f, 100.0f});
        if (!check(limited_plan.has_value() &&
                       limited_plan->root.text.has_value() &&
                       limited_plan->root.text->lines.size() == 1 &&
                       limited_plan->root.text->truncated &&
                       !limited_plan->root.text_display.empty() &&
                       libliui::xun::json::plan_to_json(*limited_plan).find(
                           "\"truncated\":true") != std::string::npos &&
                       libliui::xun::json::plan_to_json(*limited_plan).find(
                           "\"text_display\"") != std::string::npos,
                   "plan JSON reports truncated display text")) {
            return 1;
        }
    }
    const auto rich_limited_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"rich-limit","kind":"text","role":"body","spans":[{"text":"AAAA AAAA ","text_role":"caption"},{"text":"BBBB BBBB ","text_role":"display"}],"layout":{"width":{"mode":"fixed","value":80},"height":{"mode":"fixed","value":40},"max_lines":1,"overflow":"ellipsis"}}})");
    if (rich_limited_scene) {
        const auto rich_limited_plan = engine->solve(
            *theme, *rich_limited_scene, Viewport{80.0f, 100.0f});
        if (!check(rich_limited_plan.has_value() &&
                       libliui::xun::json::plan_to_json(*rich_limited_plan)
                               .find("\"text_display_spans\"") !=
                           std::string::npos,
                   "plan JSON reports rich ellipsis display spans")) {
            return 1;
        }
    } else if (!check(false, "parse rich ellipsis scene")) {
        return 1;
    }
    const auto scroll_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"scroll","kind":"scroll","layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"fixed","value":50},"scroll_axis":"horizontal","scroll_x":20,"gap":10},"children":[{"id":"a","kind":"text","role":"body","text":"one","layout":{"width":{"mode":"fixed","value":60},"height":{"mode":"fill"}}},{"id":"b","kind":"text","role":"body","text":"two","layout":{"width":{"mode":"fixed","value":60},"height":{"mode":"fill"}}}]}})");
    if (!check(scroll_scene.has_value() &&
                   scroll_scene->root.layout.scroll_axis ==
                       ScrollAxis::horizontal &&
                   near(scroll_scene->root.layout.scroll_x, 20.0f),
               "parse scroll layout")) {
        return 1;
    }
    if (scroll_scene) {
        const auto scroll_plan = engine->solve(
            *theme, *scroll_scene, Viewport{100.0f, 50.0f});
        if (!check(scroll_plan.has_value() &&
                       scroll_plan->root.clip &&
                       near(scroll_plan->root.scroll_x, 20.0f) &&
                       near(scroll_plan->root.scroll_extent_width, 130.0f) &&
                       libliui::xun::json::plan_to_json(*scroll_plan).find(
                           "\"scroll_extent_width\":130") !=
                           std::string::npos,
                   "plan JSON reports scroll viewport")) {
            return 1;
        }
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
        libliui::xun::json::catalog_to_json(catalog(),
                                            &engine->tokens());
    if (!check(catalog_text.find("\"schema_version\":\"xun-0.1\"") !=
                   std::string::npos &&
                   catalog_text.find("\"states\"") != std::string::npos &&
                   catalog_text.find("\"colors\"") != std::string::npos &&
                   catalog_text.find("\"text_roles\"") != std::string::npos &&
                   catalog_text.find("\"overflows\"") != std::string::npos &&
                   catalog_text.find("\"scroll_axes\"") != std::string::npos &&
                   catalog_text.find("\"space_values\"") !=
                       std::string::npos &&
                   catalog_text.find("\"lg\":16") != std::string::npos,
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

    const std::string scene_json(text);
    const std::string viewport_json =
        R"({"width":360,"height":480})";
    const std::string catalog_response = libliui::xun::json::run_tool(
        *engine, *theme, R"({"tool":"xun.catalog"})");
    if (!check(catalog_response.find("\"ok\":true") != std::string::npos &&
                   catalog_response.find("\"schema_version\"") !=
                       std::string::npos &&
                   catalog_response.find("\"space_values\"") !=
                       std::string::npos &&
                   catalog_response.find("\"tools\"") !=
                       std::string::npos &&
                   catalog_response.find("\"patch_ops\"") !=
                       std::string::npos &&
                   catalog_response.find("\"set_roles\"") !=
                       std::string::npos &&
                   catalog_response.find("\"required\"") !=
                       std::string::npos &&
                   catalog_response.find("\"types\"") !=
                       std::string::npos &&
                   catalog_response.find("\"min_contrast\":\"number\"") !=
                       std::string::npos &&
                   catalog_response.find("\"patch_op_schema\"") !=
                       std::string::npos &&
                   catalog_response.find("\"insert_child\"") !=
                       std::string::npos &&
                   catalog_response.find("\"returns\":\"Plan\"") !=
                       std::string::npos &&
                   catalog_response.find("\"returns\":\"Scene\"") !=
                       std::string::npos &&
                   catalog_response.find("\"scene_schema\"") !=
                       std::string::npos &&
                   catalog_response.find("\"SizeSpec\"") !=
                       std::string::npos &&
                   catalog_response.find("\"suggestions\"") !=
                       std::string::npos &&
                   catalog_response.find("give the parent axis") !=
                       std::string::npos &&
                   catalog_response.find("\"result_schemas\"") !=
                       std::string::npos &&
                   catalog_response.find("\"SolvedNode\"") !=
                       std::string::npos &&
                   catalog_response.find("\"HitResult\"") !=
                       std::string::npos &&
                   catalog_response.find("\"tool_envelopes\"") !=
                       std::string::npos &&
                   catalog_response.find("\"ToolError\"") !=
                       std::string::npos &&
                   catalog_response.find("\"code_values\"") !=
                       std::string::npos &&
                   catalog_response.find("\"missing_tool\"") !=
                       std::string::npos,
               "xun.catalog JSON tool")) {
        return 1;
    }
    const auto parsed_catalog = parse_json(catalog_response);
    const auto parsed_plan =
        parse_json(libliui::xun::json::plan_to_json(*plan));
    if (!check(parsed_catalog.has_value() && parsed_plan.has_value(),
               "schema self-check parses JSON")) {
        return 1;
    }
    const auto &catalog_object =
        std::get<JsonObject>(
            std::get<JsonObject>(parsed_catalog->data).at("result").data);
    const auto &result_schemas = std::get<JsonObject>(
        catalog_object.at("result_schemas").data);
    const auto &plan_object = std::get<JsonObject>(parsed_plan->data);
    const auto &root_object =
        std::get<JsonObject>(plan_object.at("root").data);
    if (!check(matches_schema(result_schemas.at("Plan"), plan_object) &&
                   matches_schema(result_schemas.at("SolvedNode"),
                                  root_object),
               "result_schemas match actual Plan/SolvedNode keys")) {
        return 1;
    }
    const auto parsed_input_scene = parse_json(scene_json);
    if (!check(parsed_input_scene.has_value(),
               "schema self-check parses Scene JSON")) {
        return 1;
    }
    const auto &scene_schema =
        std::get<JsonObject>(catalog_object.at("scene_schema").data);
    const auto &scene_input =
        std::get<JsonObject>(parsed_input_scene->data);
    const auto &scene_root_input =
        std::get<JsonObject>(scene_input.at("root").data);
    const auto &tool_envelopes =
        std::get<JsonObject>(catalog_object.at("tool_envelopes").data);
    if (!check(matches_schema(scene_schema.at("Scene"), scene_input) &&
                   matches_schema(scene_schema.at("Node"),
                                  scene_root_input) &&
                   matches_schema(
                       tool_envelopes.at("success"),
                       std::get<JsonObject>(parsed_catalog->data)),
               "scene_schema/tool_envelopes match actual shapes")) {
        return 1;
    }
    if (image_scene) {
        const auto image_input_json =
            parse_json(libliui::xun::json::scene_to_json(*image_scene));
        const auto image_plan = engine->solve(
            *theme, *image_scene, Viewport{200.0f, 100.0f});
        const auto image_plan_json = image_plan
            ? parse_json(libliui::xun::json::plan_to_json(*image_plan))
            : std::optional<JsonValue>{};
        if (!check(image_input_json.has_value() &&
                       image_plan_json.has_value(),
                   "image schema self-check parses JSON")) {
            return 1;
        }
        const auto &image_scene_object =
            std::get<JsonObject>(image_input_json->data);
        const auto &image_root_object =
            std::get<JsonObject>(image_scene_object.at("root").data);
        const auto &image_plan_object =
            std::get<JsonObject>(image_plan_json->data);
        if (!check(
                matches_schema(scene_schema.at("Node"),
                               image_root_object) &&
                    matches_schema(
                        result_schemas.at("SolvedNode"),
                        std::get<JsonObject>(
                            image_plan_object.at("root").data)),
                "image fields match scene/solved schemas")) {
            return 1;
        }
    }
    const auto &tools_array =
        std::get<JsonArray>(catalog_object.at("tools").data);
    for (const JsonValue &tool_value : tools_array) {
        const auto &tool = std::get<JsonObject>(tool_value.data);
        const auto required = string_set(tool.at("required"));
        const auto optional = string_set(tool.at("optional"));
        const auto fields = string_set(tool.at("fields"));
        const auto &types = std::get<JsonObject>(tool.at("types").data);
        std::set<std::string> type_fields;
        for (const auto &[field, type] : types) {
            (void)type;
            type_fields.insert(field);
        }
        std::set<std::string> union_fields = required;
        union_fields.insert(optional.begin(), optional.end());
        bool disjoint = true;
        for (const std::string &field : required) {
            if (optional.find(field) != optional.end()) {
                disjoint = false;
            }
        }
        if (!check(disjoint && union_fields == fields &&
                       type_fields == fields,
                   "tool schema fields/required/optional/types agree")) {
            return 1;
        }
    }
    const auto &patch_ops =
        std::get<JsonArray>(catalog_object.at("patch_ops").data);
    const auto &patch_schema =
        std::get<JsonObject>(catalog_object.at("patch_op_schema").data);
    std::set<std::string> patch_names;
    for (const JsonValue &op : patch_ops) {
        patch_names.insert(std::get<std::string>(op.data));
    }
    std::set<std::string> schema_names;
    for (const auto &[name, schema] : patch_schema) {
        (void)schema;
        schema_names.insert(name);
    }
    if (!check(patch_names == schema_names,
               "patch_ops and patch_op_schema agree")) {
        return 1;
    }
    const std::string solve_request =
        R"({"tool":"xun.solve","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json + "}";
    const std::string solve_response =
        libliui::xun::json::run_tool(*engine, *theme, solve_request);
    if (!check(solve_response.find("\"ok\":true") != std::string::npos &&
                   solve_response.find("\"diagnostics\"") !=
                       std::string::npos,
               "xun.solve JSON tool")) {
        return 1;
    }
    const std::string validate_request =
        R"({"tool":"xun.validate","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json + "}";
    const std::string validate_response =
        libliui::xun::json::run_tool(*engine, *theme, validate_request);
    if (!check(validate_response.find("\"ok\":true") != std::string::npos &&
                   validate_response.find("\"diagnostics\"") !=
                       std::string::npos,
               "xun.validate JSON tool")) {
        return 1;
    }
    const std::string contrast_request =
        R"({"tool":"xun.validate","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json +
        R"(,"min_contrast":21})";
    const std::string contrast_response =
        libliui::xun::json::run_tool(*engine, *theme, contrast_request);
    if (!check(contrast_response.find("\"ok\":true") != std::string::npos &&
                   contrast_response.find("\"suggestions\"") !=
                       std::string::npos,
               "validate diagnostics carry repair suggestions")) {
        return 1;
    }
    const std::string inspect_request =
        R"({"tool":"xun.inspect","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json + R"(,"id":"title"})";
    const std::string inspect_response =
        libliui::xun::json::run_tool(*engine, *theme, inspect_request);
    if (!check(inspect_response.find("\"ok\":true") != std::string::npos &&
                   inspect_response.find("\"id\":\"title\"") !=
                       std::string::npos,
               "xun.inspect JSON tool")) {
        return 1;
    }
    const std::string inspect_extra =
        R"({"tool":"xun.inspect","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json +
        R"(,"id":"title","min_contrast":4.5})";
    const std::string validate_extra =
        R"({"tool":"xun.validate","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json +
        R"(,"id":"title"})";
    if (!check(libliui::xun::json::run_tool(*engine, *theme, inspect_extra)
                       .find("\"ok\":false") != std::string::npos &&
                   libliui::xun::json::run_tool(*engine, *theme,
                                                validate_extra)
                           .find("\"ok\":false") !=
                       std::string::npos,
               "JSON tools reject foreign parameters")) {
        return 1;
    }
    const std::string patch_request =
        R"({"tool":"xun.patch","scene":)" + scene_json +
        R"(,"expected_revision":3,"ops":[{"op":"set_text","id":"title","text":"Patched"}]})";
    const std::string patch_response =
        libliui::xun::json::run_tool(*engine, *theme, patch_request);
    if (!check(patch_response.find("\"ok\":true") != std::string::npos &&
                   patch_response.find("\"text\":\"Patched\"") !=
                       std::string::npos &&
                   patch_response.find("\"revision\":4") !=
                       std::string::npos,
               "xun.patch JSON tool")) {
        return 1;
    }
    const std::string patch_error_request =
        R"({"tool":"xun.patch","scene":)" + scene_json +
        R"(,"expected_revision":999,"ops":[]})";
    const std::string patch_error_response =
        libliui::xun::json::run_tool(*engine, *theme,
                                     patch_error_request);
    if (!check(patch_error_response.find("\"ok\":false") !=
                   std::string::npos &&
                   patch_error_response.find("\"code\":\"revision_mismatch\"") !=
                       std::string::npos &&
                   patch_error_response.find("\"suggestions\"") !=
                       std::string::npos,
               "JSON tool errors carry diagnostic context")) {
        return 1;
    }
    const std::string patch_ops_error_request =
        R"({"tool":"xun.patch","scene":)" + scene_json +
        R"(,"expected_revision":3,"ops":[)"
        R"({"op":"set_text","id":"title","text":"ok"},)"
        R"({"op":"set_text","id":"missing","text":"no"}]})";
    const std::string patch_ops_error_response =
        libliui::xun::json::run_tool(*engine, *theme,
                                     patch_ops_error_request);
    if (!check(patch_ops_error_response.find("\"ok\":false") !=
                   std::string::npos &&
                   patch_ops_error_response.find("\"operation\":1") !=
                       std::string::npos &&
                   patch_ops_error_response.find(
                       "\"path\":\"patch.ops[1].missing\"") !=
                       std::string::npos,
               "patch errors identify the failing operation")) {
        return 1;
    }
    const std::string layout_patch_request =
        R"({"tool":"xun.patch","scene":)" + scene_json +
        R"(,"expected_revision":3,"ops":[)"
        R"({"op":"set_layout","id":"root","layout":{"width":{"mode":"fill"},"height":{"mode":"hug"},"padding":{"token":"lg"},"gap":{"token":"md"},"clip":true,"align_x":"center"}},)"
        R"({"op":"set_state_style","id":"title","state_style":{"hover":{"fill":"accent"}}},)"
        R"({"op":"set_leaf","id":"title","leaf":"app.title"},)"
        R"({"op":"set_role_name","id":"title","role_name":"app.title"},)"
        R"({"op":"set_roles","roles":[{"name":"app.title","style":{"text_color":"danger"}}]}]})";
    const std::string layout_patch_response =
        libliui::xun::json::run_tool(*engine, *theme,
                                     layout_patch_request);
    if (!check(layout_patch_response.find("\"ok\":true") !=
                   std::string::npos &&
                   layout_patch_response.find("\"clip\":true") !=
                       std::string::npos &&
                   layout_patch_response.find("\"align_x\":\"center\"") !=
                       std::string::npos &&
                   layout_patch_response.find("\"leaf\":\"app.title\"") !=
                       std::string::npos &&
                   layout_patch_response.find("\"role\":\"app.title\"") !=
                       std::string::npos &&
                   layout_patch_response.find("\"roles\"") !=
                       std::string::npos &&
                   layout_patch_response.find(
                       "\"name\":\"app.title\"") != std::string::npos,
               "xun.patch layout/state_style/leaf JSON ops")) {
        return 1;
    }
    Scene after_scene = *parsed_json;
    after_scene.root.children[0].text = "After";
    const std::string diff_request =
        R"({"tool":"xun.diff","before":)" + scene_json +
        R"(,"after":)" +
        libliui::xun::json::scene_to_json(after_scene) +
        R"(,"viewport":)" + viewport_json + "}";
    const std::string diff_response =
        libliui::xun::json::run_tool(*engine, *theme, diff_request);
    if (!check(diff_response.find("\"ok\":true") != std::string::npos &&
                   diff_response.find("\"text_changed\":true") !=
                       std::string::npos,
               "xun.diff JSON tool")) {
        return 1;
    }
    const std::string unknown_tool = libliui::xun::json::run_tool(
        *engine, *theme, R"({"tool":"xun.unknown"})");
    if (!check(unknown_tool.find("\"ok\":false") != std::string::npos &&
                   unknown_tool.find("\"code\":\"unknown_tool\"") !=
                       std::string::npos &&
                   unknown_tool.find("\"suggestions\"") !=
                       std::string::npos,
               "JSON tools reject unknown tool")) {
        return 1;
    }
    const auto parsed_error = parse_json(unknown_tool);
    if (!check(parsed_error.has_value() &&
                   matches_schema(
                       tool_envelopes.at("error"),
                       std::get<JsonObject>(parsed_error->data)) &&
                   matches_schema(
                       tool_envelopes.at("ToolError"),
                       std::get<JsonObject>(
                           std::get<JsonObject>(parsed_error->data)
                               .at("error")
                               .data)),
               "tool_envelopes match actual error shape")) {
        return 1;
    }
    const std::string missing_tool = libliui::xun::json::run_tool(
        *engine, *theme, R"({})");
    if (!check(missing_tool.find("\"ok\":false") != std::string::npos &&
                   missing_tool.find("\"code\":\"missing_tool\"") !=
                       std::string::npos,
               "JSON tools require a tool field")) {
        return 1;
    }
    const std::string inspect_missing =
        R"({"tool":"xun.inspect","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json + R"(,"id":"missing"})";
    const std::string inspect_missing_response =
        libliui::xun::json::run_tool(*engine, *theme, inspect_missing);
    if (!check(inspect_missing_response.find("\"ok\":false") !=
                   std::string::npos &&
                   inspect_missing_response.find(
                       "\"code\":\"node_not_found\"") !=
                       std::string::npos &&
                   inspect_missing_response.find("\"suggestions\"") !=
                       std::string::npos,
               "xun.inspect errors carry node context")) {
        return 1;
    }
    const std::string measure_response = libliui::xun::json::run_tool(
        *engine, *theme,
        R"({"tool":"xun.measure","node":{"id":"m","kind":"text","role":"title","text":"Hello","layout":{"width":{"mode":"fixed","value":100},"height":{"mode":"hug"}}},"viewport":{"width":300,"height":200}})");
    if (!check(measure_response.find("\"ok\":true") != std::string::npos &&
                   measure_response.find("\"box\"") != std::string::npos &&
                   measure_response.find("\"text\"") != std::string::npos,
               "xun.measure JSON tool")) {
        return 1;
    }
    const std::string hit_request =
        R"({"tool":"xun.hit","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json +
        R"(,"x":20,"y":20})";
    const std::string hit_response =
        libliui::xun::json::run_tool(*engine, *theme, hit_request);
    if (!check(hit_response.find("\"ok\":true") != std::string::npos &&
                   hit_response.find("\"hit\":true") != std::string::npos &&
                   hit_response.find("\"node\":\"title\"") !=
                       std::string::npos &&
                   hit_response.find("\"chain\":[") !=
                       std::string::npos &&
                   hit_response.find("\"byte_offset\"") !=
                       std::string::npos,
               "xun.hit JSON tool")) {
        return 1;
    }
    const std::string caret_request =
        R"({"tool":"xun.caret","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json +
        R"(,"id":"title","byte_offset":0})";
    const std::string caret_response =
        libliui::xun::json::run_tool(*engine, *theme, caret_request);
    if (!check(caret_response.find("\"ok\":true") != std::string::npos &&
                   caret_response.find("\"caret\"") != std::string::npos &&
                   caret_response.find("\"rect\"") != std::string::npos,
               "xun.caret JSON tool")) {
        return 1;
    }
    const std::string selection_request =
        R"({"tool":"xun.selection","scene":)" + scene_json +
        R"(,"viewport":)" + viewport_json +
        R"(,"id":"title","start_byte":0,"end_byte":2})";
    const std::string selection_response =
        libliui::xun::json::run_tool(*engine, *theme, selection_request);
    if (!check(selection_response.find("\"ok\":true") != std::string::npos &&
                   selection_response.find("\"rects\":[") !=
                       std::string::npos,
               "xun.selection JSON tool")) {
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

    const auto text_style_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"style","kind":"text","role":"body","text":"Styled","style":{"text_style":{"weight":700,"italic":true,"line_height":32,"letter_spacing":1.5,"decoration_color":"accent","decoration_thickness":2,"underline":true,"strikethrough":true}},"spans":[{"text":"Span","text_style":{"weight":500,"underline":false}}]}})");
    if (!text_style_scene.has_value()) {
        std::fprintf(stderr, "text style JSON error: %s\n",
                     text_style_scene.error().message.c_str());
    }
    if (!check(text_style_scene.has_value() &&
                   text_style_scene->root.style.text_style.weight == 700 &&
                   text_style_scene->root.style.text_style.italic == true &&
                   text_style_scene->root.style.text_style.line_height == 32.0f &&
                   text_style_scene->root.style.text_style.letter_spacing == 1.5f &&
                   text_style_scene->root.style.text_style.decoration_color ==
                       libliui::ui::ThemeColor::accent &&
                   text_style_scene->root.style.text_style.underline == true &&
                   text_style_scene->root.spans.size() == 1 &&
                   text_style_scene->root.spans[0].text_style.weight == 500 &&
                   text_style_scene->root.spans[0].text_style.underline == false,
               "JSON parses node and span text style overrides")) {
        return 1;
    }
    const std::string text_style_json =
        libliui::xun::json::scene_to_json(*text_style_scene);
    const auto text_style_roundtrip =
        libliui::xun::json::scene_from_json(text_style_json);
    if (!check(text_style_json.find("\"text_style\"") != std::string::npos &&
                   text_style_json.find("\"decoration_thickness\":2") !=
                       std::string::npos &&
                   text_style_roundtrip.has_value() &&
                   text_style_roundtrip->root.style.text_style.weight == 700 &&
                   text_style_roundtrip->root.spans[0].text_style.weight == 500,
               "text style overrides survive JSON roundtrip")) {
        return 1;
    }

    const auto constraint_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"constraints","kind":"custom","leaf":"test","layout":{"min_width":{"px":220},"max_width":250,"min_height":20,"max_height":80}}})");
    if (!constraint_scene.has_value()) {
        std::fprintf(stderr, "constraint JSON error: %s\n",
                     constraint_scene.error().message.c_str());
    }
    if (!check(constraint_scene.has_value() &&
                   constraint_scene->root.layout.min_width.has_value() &&
                   constraint_scene->root.layout.max_width.has_value() &&
                   constraint_scene->root.layout.min_height.has_value() &&
                   constraint_scene->root.layout.max_height.has_value(),
               "JSON parses layout min/max Length constraints")) {
        return 1;
    }
    const std::string constraint_json =
        libliui::xun::json::scene_to_json(*constraint_scene);
    const auto constraint_roundtrip =
        libliui::xun::json::scene_from_json(constraint_json);
    if (!check(constraint_json.find("\"min_width\"") != std::string::npos &&
                   constraint_json.find("\"max_height\":80") !=
                       std::string::npos &&
                   constraint_roundtrip.has_value() &&
                   constraint_roundtrip->root.layout.max_width.has_value(),
               "layout constraints survive JSON roundtrip")) {
        return 1;
    }

    const auto wrap_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"wrap","kind":"row","layout":{"wrap":true,"gap":10}}})");
    if (!check(wrap_scene.has_value() && wrap_scene->root.layout.wrap,
               "JSON parses row wrap")) {
        return 1;
    }
    const std::string wrap_json = libliui::xun::json::scene_to_json(*wrap_scene);
    const auto wrap_roundtrip = libliui::xun::json::scene_from_json(wrap_json);
    if (!check(wrap_json.find("\"wrap\":true") != std::string::npos &&
                   wrap_roundtrip.has_value() &&
                   wrap_roundtrip->root.layout.wrap,
               "row wrap survives JSON roundtrip")) {
        return 1;
    }

    {
    const auto span_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"spans","kind":"grid","layout":{"columns":2},"children":[{"id":"a","kind":"custom","leaf":"test","layout":{"row_span":2,"column_span":2,"grid_row":0,"grid_column":0}}]}})");
    if (!check(span_scene.has_value() &&
                   span_scene->root.children[0].layout.row_span == 2 &&
                   span_scene->root.children[0].layout.column_span == 2 &&
                   span_scene->root.children[0].layout.grid_row == 0 &&
                   span_scene->root.children[0].layout.grid_column == 0,
               "JSON parses grid spans and explicit positions")) {
        return 1;
    }
    const std::string span_json = libliui::xun::json::scene_to_json(*span_scene);
    const auto span_roundtrip = libliui::xun::json::scene_from_json(span_json);
    if (!check(span_json.find("\"column_span\":2") != std::string::npos &&
                   span_roundtrip.has_value() &&
                   span_roundtrip->root.children[0].layout.row_span == 2,
               "grid spans survive JSON roundtrip")) {
        return 1;
    }
    }

    const auto virtual_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"virtual","kind":"scroll","layout":{"scroll_y":250,"virtual_item_extent":20,"virtual_overscan":0}}})");
    if (!check(virtual_scene.has_value() &&
                   virtual_scene->root.layout.virtual_item_extent.has_value() &&
                   virtual_scene->root.layout.virtual_overscan == 0,
               "JSON parses scroll virtualization fields")) {
        return 1;
    }
    const std::string virtual_json =
        libliui::xun::json::scene_to_json(*virtual_scene);
    const auto virtual_roundtrip =
        libliui::xun::json::scene_from_json(virtual_json);
    if (!check(virtual_json.find("\"virtual_item_extent\":20") !=
                   std::string::npos &&
                   virtual_roundtrip.has_value() &&
                   virtual_roundtrip->root.layout.virtual_overscan == 0,
               "scroll virtualization survives JSON roundtrip")) {
        return 1;
    }

    const auto interaction_scene = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"interaction","kind":"custom","leaf":"test","interaction":{"kind":"toggle","event":"toggle","item_count":0,"step":0.1}}})");
    if (!check(interaction_scene.has_value() &&
                   interaction_scene->root.interaction.has_value() &&
                   interaction_scene->root.interaction->kind ==
                       libliui::ui::BehaviorKind::toggle &&
                   interaction_scene->root.interaction->event == "toggle" &&
                   interaction_scene->root.interaction->item_count == 0,
               "JSON parses native Node interaction binding")) {
        return 1;
    }
    const std::string interaction_json =
        libliui::xun::json::scene_to_json(*interaction_scene);
    const auto interaction_roundtrip =
        libliui::xun::json::scene_from_json(interaction_json);
    if (!check(interaction_json.find("\"interaction\"") != std::string::npos &&
                   interaction_roundtrip.has_value() &&
                   interaction_roundtrip->root.interaction.has_value() &&
                   interaction_roundtrip->root.interaction->step == 0.1f,
               "Node interaction binding survives JSON roundtrip")) {
        return 1;
    }

    const std::string why_tool = libliui::xun::json::run_tool(
        *engine, *theme,
        std::string("{\"tool\":\"xun.why\",\"scene\":") + scene_json +
            ",\"viewport\":{\"width\":360,\"height\":480},\"id\":\"title\"}");
    const std::string where_tool = libliui::xun::json::run_tool(
        *engine, *theme,
        std::string("{\"tool\":\"xun.where\",\"scene\":") + scene_json +
            ",\"viewport\":{\"width\":360,\"height\":480},\"x\":0,\"y\":0,"
            "\"width\":20,\"height\":20}");
    if (!check(why_tool.find("\"ok\":true") != std::string::npos &&
                   why_tool.find("\"chain\"") != std::string::npos &&
                   why_tool.find("\"inspection\"") != std::string::npos &&
                   where_tool.find("\"ok\":true") != std::string::npos &&
                   where_tool.find("\"matches\"") != std::string::npos,
               "xun.why and xun.where JSON tools share Plan diagnostics")) {
        return 1;
    }

    const std::string interaction_patch = libliui::xun::json::run_tool(
        *engine, *theme,
        std::string("{\"tool\":\"xun.patch\",\"scene\":") + scene_json +
            ",\"ops\":[{\"op\":\"set_interaction\",\"id\":\"title\","
            "\"interaction\":{\"kind\":\"button\",\"event\":\"repaired\"}}]}");
    const std::string interaction_clear = libliui::xun::json::run_tool(
        *engine, *theme,
        std::string("{\"tool\":\"xun.patch\",\"scene\":") + scene_json +
            ",\"ops\":[{\"op\":\"set_interaction\",\"id\":\"title\","
            "\"interaction\":null}]}");
    const std::string interaction_bad = libliui::xun::json::run_tool(
        *engine, *theme,
        std::string("{\"tool\":\"xun.patch\",\"scene\":") + scene_json +
            ",\"ops\":[{\"op\":\"set_interaction\",\"id\":\"title\"}]}");
    if (!check(interaction_patch.find("\"ok\":true") != std::string::npos &&
                   interaction_patch.find("\"event\":\"repaired\"") !=
                       std::string::npos &&
                   interaction_clear.find("\"ok\":true") != std::string::npos &&
                   interaction_bad.find("\"ok\":false") != std::string::npos &&
                   interaction_bad.find("suggestions") != std::string::npos &&
                   catalog_text.find("set_interaction") != std::string::npos,
               "JSON set_interaction patches, clears and reports repair hints")) {
        return 1;
    }

    const std::string invalid_tabs_json =
        R"({"root":{"id":"tabs","kind":"row","interaction":{"kind":"tabs","event":"tabs","item_count":3},"children":[{"id":"a","kind":"text","text":"A"},{"id":"b","kind":"text","text":"B"}]}})";
    const auto invalid_tabs = libliui::xun::json::scene_from_json(
        invalid_tabs_json);
    std::string auto_tabs_json = invalid_tabs_json;
    const std::string old_count = "\"item_count\":3";
    auto_tabs_json.replace(auto_tabs_json.find(old_count), old_count.size(),
                           "\"item_count\":0");
    const auto auto_tabs = libliui::xun::json::scene_from_json(auto_tabs_json);
    const auto empty_tabs = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"empty-tabs","kind":"row","interaction":{"kind":"tabs","event":"tabs"}}})");
    if (!check(!invalid_tabs.has_value() &&
                   invalid_tabs.error().code == "interaction_invalid" &&
                   !invalid_tabs.error().suggestions.empty() &&
                   auto_tabs.has_value() &&
                   auto_tabs->root.interaction->item_count == 0 &&
                   !empty_tabs.has_value(),
               "parse rejects mismatch/empty items and accepts automatic counts")) {
        return 1;
    }

    const auto huge_span = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"grid","kind":"grid","children":[{"id":"a","kind":"custom","leaf":"test","layout":{"row_span":1000000000000}}]}})");
    const auto bounded_span = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"grid","kind":"grid","children":[{"id":"a","kind":"custom","leaf":"test","layout":{"row_span":1024}}]}})");
    if (!check(!huge_span.has_value() &&
                   huge_span.error().code == "grid_span_invalid" &&
                   !huge_span.error().suggestions.empty() &&
                   bounded_span.has_value(),
               "JSON row_span limit rejects huge allocations with suggestions")) {
        return 1;
    }

    const auto exempt_tabs = libliui::xun::json::scene_from_json(
        R"({"root":{"id":"tabs","kind":"row","interaction":{"kind":"tabs","event":"tabs"},"children":[{"id":"a","kind":"text","text":"A"},{"id":"b","kind":"text","text":"B"},{"id":"indicator","kind":"custom","leaf":"indicator","layout_exempt":true}]}})");
    if (!check(!exempt_tabs.has_value() &&
                   exempt_tabs.error().code == "interaction_invalid" &&
                   !exempt_tabs.error().suggestions.empty(),
               "JSON itemized controls reject exempt decorative children")) {
        return 1;
    }

    std::printf("xun JSON test passed\n");
    return 0;
}
