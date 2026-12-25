#include <cmath>
#include <cstdio>
#include <string>

#include "libliui/core/text_layout.hpp"
#include "libliui/xun.hpp"

namespace {

bool near(float left, float right, float epsilon = 0.01f) {
    return std::abs(left - right) <= epsilon;
}

bool check(bool value, const char *message) {
    if (!value) {
        std::fprintf(stderr, "xun test: %s\n", message);
    }
    return value;
}

bool has_code(const libliui::xun::Plan &plan,
              libliui::xun::DiagnosticCode code) {
    for (const auto &diagnostic : plan.diagnostics) {
        if (diagnostic.code == code) {
            return true;
        }
    }
    return false;
}

bool has_code(const std::vector<libliui::xun::Diagnostic> &diagnostics,
              libliui::xun::DiagnosticCode code) {
    for (const auto &diagnostic : diagnostics) {
        if (diagnostic.code == code) {
            return true;
        }
    }
    return false;
}

const libliui::xun::NodeDelta *
find_delta(const libliui::xun::PlanDiff &diff, std::string_view id) {
    for (const auto &delta : diff.nodes) {
        if (delta.id == id) {
            return &delta;
        }
    }
    return nullptr;
}

} // namespace

int main() {
    using namespace libliui::xun;

    auto theme = libliui::ui::Theme::create(libliui::ui::ThemeKind::dark);
    if (!check(theme.has_value(), "theme creation")) {
        return 1;
    }
    auto engine = Engine::create();
    if (!check(engine.has_value(), "engine creation")) {
        return 1;
    }

    Scene scene;
    scene.revision = 7;
    scene.root.id = "root";
    scene.root.kind = Kind::column;
    scene.root.role = Role::panel;
    scene.root.layout.width = SizeSpec::fill();
    scene.root.layout.height = SizeSpec::hug();
    scene.root.layout.padding =
        Insets::all(Length::space(SpaceToken::lg));
    scene.root.layout.gap = Length::space(SpaceToken::md);

    Node title;
    title.id = "title";
    title.kind = Kind::text;
    title.role = Role::title;
    title.layout.width = SizeSpec::fill();
    title.layout.height = SizeSpec::hug();
    title.text = "Deploy";

    Node body;
    body.id = "body";
    body.kind = Kind::text;
    body.role = Role::body;
    body.layout.width = SizeSpec::fill();
    body.layout.height = SizeSpec::hug();
    body.text = "The new build will be published to the stable channel.";

    scene.root.children.push_back(title);
    scene.root.children.push_back(body);

    const auto solved = engine->solve(*theme, scene, Viewport{360.0f, 480.0f});
    if (!check(solved.has_value(), "solve card")) {
        return 1;
    }
    const Plan &plan = *solved;
    if (!check(plan.diagnostics.empty(),
               "card should not produce diagnostics") ||
        !check(near(plan.root.box.width, 360.0f),
               "root fills viewport width") ||
        !check(plan.root.children.size() == 2,
               "root has two children") ||
        !check(plan.root.style.fill.has_value(),
               "panel role resolves fill token")) {
        return 1;
    }
    const SolvedNode &solved_title = plan.root.children[0];
    const SolvedNode &solved_body = plan.root.children[1];
    if (!check(solved_title.style.text.has_value(),
               "title resolves a text style") ||
        !check(solved_title.text.has_value() &&
                   solved_title.text->line_count > 0 &&
                   solved_title.text->lines.size() ==
                       solved_title.text->line_count &&
                   solved_title.text->lines.front().height > 0.0f &&
                   solved_title.text->lines.front().baseline > 0.0f,
               "title exposes headless line boxes") ||
        !check(near(solved_title.box.x, 16.0f),
               "title starts at root padding") ||
        !check(near(solved_title.box.width, 328.0f),
               "title fills available width") ||
        !check(near(solved_body.box.y,
                    solved_title.box.y + solved_title.box.height + 12.0f),
               "body follows title with gap") ||
        !check(near(plan.root.box.height,
                    solved_title.box.height + solved_body.box.height + 44.0f),
               "root height hugs content and padding")) {
        return 1;
    }
    if (!check(find_node(plan.root, "body") == &solved_body,
               "find_node finds nested id")) {
        return 1;
    }
    const Catalog listed = catalog();
    if (!check(listed.schema_version == "xun-0.1" &&
                   listed.kinds.size() == 9 && listed.roles.size() == 7 &&
                   listed.diagnostics.size() == 42 &&
                   listed.features.size() == 62 &&
                   listed.states.size() == 8 &&
                   listed.alignments.size() == 3 &&
                   listed.overflows.size() == 2 &&
                   listed.scroll_axes.size() == 2 &&
                   listed.colors.size() == 22 &&
                   listed.text_roles.size() == 9 &&
                   listed.space_tokens.size() == 6 &&
                   listed.limitations.size() == 4 &&
                   !listed.features.empty() &&
                   !listed.limitations.empty(),
               "catalog lists the current vocabulary") ||
        !check(!catalog().kinds.empty(),
               "catalog is repeatable")) {
        return 1;
    }
    const auto inspected = inspect(plan, "title");
    if (!check(inspected.has_value() &&
                   inspected->revision == 7 &&
                   inspected->node.id == "title" &&
                   inspected->node.text.has_value() &&
                   !inspected->node.text->lines.empty() &&
                   inspected->diagnostics.empty(),
               "inspect returns node boxes, text lines and diagnostics") ||
        !check(!inspect(plan, "missing").has_value(),
               "inspect misses unknown ids")) {
        return 1;
    }
    const Validation validation = validate(plan);
    if (!check(validation.ok() && validation.diagnostics.empty(),
               "validate accepts the readable panel card")) {
        return 1;
    }
    const auto measured =
        engine->measure(*theme, title, Viewport{328.0f, 480.0f});
    const HitResult title_hit = hit_test(plan, 20.0f, 20.0f);
    const HitResult engine_title_hit =
        engine->hit_test(plan, 20.0f, 20.0f);
    const HitResult outside_hit =
        hit_test(plan, 0.0f, plan.root.box.height + 10.0f);
    if (!check(measured.has_value() &&
                   near(measured->box.width, 328.0f) &&
                   measured->text.has_value(),
               "measure a single text node") ||
        !check(title_hit.hit && title_hit.node == "title",
               "hit_test finds the deepest text node") ||
        !check(engine_title_hit.hit && engine_title_hit.node == "title" &&
                   engine_title_hit.byte_offset.has_value(),
               "Engine::hit_test reports a text byte offset") ||
        !check(!outside_hit.hit, "hit_test misses outside the plan")) {
        return 1;
    }
    Scene hit_scene;
    hit_scene.root.id = "hit-root";
    hit_scene.root.kind = Kind::overlay;
    hit_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    hit_scene.root.layout.height =
        SizeSpec::fixed(Length::px(100.0f));
    Node hit_target;
    hit_target.id = "hit-target";
    hit_target.kind = Kind::text;
    hit_target.role = Role::body;
    hit_target.text = "hit";
    hit_target.layout.width = SizeSpec::fixed(Length::px(100.0f));
    hit_target.layout.height = SizeSpec::fixed(Length::px(100.0f));
    Node hit_cover;
    hit_cover.id = "hit-cover";
    hit_cover.kind = Kind::column;
    hit_cover.layout.width = SizeSpec::fixed(Length::px(100.0f));
    hit_cover.layout.height = SizeSpec::fixed(Length::px(100.0f));
    hit_scene.root.children = {hit_target, hit_cover};
    const auto solid_hit_plan =
        engine->solve(*theme, hit_scene, Viewport{100.0f, 100.0f});
    hit_cover.hit_transparent = true;
    hit_scene.root.children = {hit_target, hit_cover};
    const auto transparent_hit_plan =
        engine->solve(*theme, hit_scene, Viewport{100.0f, 100.0f});
    const auto solid_hit = solid_hit_plan
        ? std::optional<HitResult>(
              hit_test(*solid_hit_plan, 50.0f, 50.0f))
        : std::optional<HitResult>{};
    const auto transparent_hit = transparent_hit_plan
        ? std::optional<HitResult>(
              hit_test(*transparent_hit_plan, 50.0f, 50.0f))
        : std::optional<HitResult>{};
    if (!check(solid_hit_plan.has_value() &&
                   solid_hit.has_value() &&
                   solid_hit->node == "hit-cover" &&
                   solid_hit->chain ==
                       std::vector<std::string>{"hit-cover", "hit-root"} &&
                   transparent_hit_plan.has_value() &&
                   transparent_hit.has_value() &&
                   transparent_hit->node == "hit-target" &&
                   transparent_hit->chain ==
                       std::vector<std::string>{"hit-target", "hit-root"},
               "hit_transparent skips a covering node")) {
        return 1;
    }
    Scene align_scene;
    align_scene.root.id = "align-root";
    align_scene.root.kind = Kind::column;
    align_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    align_scene.root.layout.height = SizeSpec::hug();
    Node center_text;
    center_text.id = "center-text";
    center_text.kind = Kind::text;
    center_text.role = Role::body;
    center_text.text = "M";
    center_text.style.text_align = Align::center;
    center_text.layout.width = SizeSpec::fixed(Length::px(200.0f));
    center_text.layout.height = SizeSpec::fixed(Length::px(40.0f));
    Node end_text = center_text;
    end_text.id = "end-text";
    end_text.style.text_align = Align::end;
    align_scene.root.children = {center_text, end_text};
    const auto align_plan =
        engine->solve(*theme, align_scene, Viewport{200.0f, 100.0f});
    if (!check(align_plan.has_value() &&
                   align_plan->root.children.size() == 2,
               "solve aligned text")) {
        return 1;
    }
    const SolvedNode &center_node = align_plan->root.children[0];
    const SolvedNode &end_node = align_plan->root.children[1];
    const HitResult centered_hit = hit_test(
        *align_plan, center_node.content.x + 1.0f,
        center_node.content.y +
            (center_node.text && !center_node.text->lines.empty()
                 ? center_node.text->lines[0].y +
                       center_node.text->lines[0].height * 0.5f
                 : 0.0f));
    if (!check(center_node.style.text_align == Align::center &&
                   end_node.style.text_align == Align::end &&
                   center_node.content.x > center_node.box.x &&
                   center_node.content.width < center_node.box.width &&
                   near(end_node.content.x + end_node.content.width,
                        end_node.box.x + end_node.box.width) &&
                   centered_hit.node == "center-text" &&
                   centered_hit.line.has_value(),
               "text alignment adjusts text content and hit geometry")) {
        return 1;
    }
    Scene exempt_scene;
    exempt_scene.root.id = "exempt-root";
    exempt_scene.root.kind = Kind::column;
    exempt_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    exempt_scene.root.layout.height = SizeSpec::hug();
    Node exempt_content;
    exempt_content.id = "exempt-content";
    exempt_content.kind = Kind::text;
    exempt_content.role = Role::body;
    exempt_content.text = "content";
    exempt_content.layout.width = SizeSpec::fill();
    exempt_content.layout.height = SizeSpec::fixed(Length::px(40.0f));
    Node exempt_popup;
    exempt_popup.id = "exempt-popup";
    exempt_popup.kind = Kind::overlay;
    exempt_popup.layout_exempt = true;
    exempt_popup.layout.width = SizeSpec::fill();
    exempt_popup.layout.height = SizeSpec::fill();
    exempt_scene.root.children = {exempt_content, exempt_popup};
    const auto exempt_plan =
        engine->solve(*theme, exempt_scene, Viewport{200.0f, 100.0f});
    if (!check(exempt_plan.has_value() && exempt_plan->diagnostics.empty() &&
                   exempt_plan->root.children.size() == 2 &&
                   near(exempt_plan->root.box.height, 40.0f) &&
                   exempt_plan->root.children[1].layout_exempt &&
                   near(exempt_plan->root.children[1].box.width, 200.0f) &&
                   near(exempt_plan->root.children[1].box.height, 40.0f),
               "layout_exempt child does not consume parent flow")) {
        return 1;
    }
    Scene span_scene;
    span_scene.root.id = "span-root";
    span_scene.root.kind = Kind::column;
    span_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    span_scene.root.layout.height = SizeSpec::hug();
    Node span_text;
    span_text.id = "span-text";
    span_text.kind = Kind::text;
    span_text.role = Role::body;
    span_text.layout.width = SizeSpec::fixed(Length::px(200.0f));
    span_text.layout.height = SizeSpec::fixed(Length::px(40.0f));
    span_text.spans = {
        TextSpan{.text = "A", .text_color =
                                  libliui::ui::ThemeColor::danger},
        TextSpan{.text = "B", .text_color =
                                  libliui::ui::ThemeColor::accent},
    };
    span_scene.root.children = {span_text};
    const auto span_plan =
        engine->solve(*theme, span_scene, Viewport{200.0f, 100.0f});
    if (!check(span_plan.has_value() && span_plan->diagnostics.empty() &&
                   span_plan->root.children.size() == 1 &&
                   span_plan->root.children[0].text_content == "AB" &&
                   span_plan->root.children[0].text_spans.size() == 2 &&
                   span_plan->root.children[0].text_spans[0].text == "A" &&
                   span_plan->root.children[0].text_spans[1].text == "B",
               "rich text spans keep colors and content")) {
        return 1;
    }
    Scene rich_role_scene;
    rich_role_scene.root.id = "rich-role-root";
    rich_role_scene.root.kind = Kind::column;
    rich_role_scene.root.layout.width =
        SizeSpec::fixed(Length::px(300.0f));
    rich_role_scene.root.layout.height = SizeSpec::hug();
    Node rich_role_text;
    rich_role_text.id = "rich-role-text";
    rich_role_text.kind = Kind::text;
    rich_role_text.role = Role::body;
    rich_role_text.layout.width = SizeSpec::fixed(Length::px(300.0f));
    rich_role_text.layout.height = SizeSpec::fixed(Length::px(80.0f));
    rich_role_text.spans = {
        TextSpan{.text = "A",
                 .text_role = libliui::ui::TextRole::caption},
        TextSpan{.text = "B",
                 .text_role = libliui::ui::TextRole::display},
    };
    rich_role_scene.root.children = {rich_role_text};
    const auto rich_role_plan =
        engine->solve(*theme, rich_role_scene, Viewport{300.0f, 100.0f});
    if (!check(rich_role_plan.has_value() &&
                   rich_role_plan->diagnostics.empty() &&
                   rich_role_plan->root.children.size() == 1 &&
                   rich_role_plan->root.children[0].text_spans.size() == 2 &&
                   rich_role_plan->root.children[0].text_spans[0].text_role ==
                       libliui::ui::TextRole::caption &&
                   rich_role_plan->root.children[0].text_spans[1].text_role ==
                       libliui::ui::TextRole::display &&
                   rich_role_plan->root.children[0].text_spans[1].style.size >
                       rich_role_plan->root.children[0].text_spans[0].style.size,
               "rich runs resolve per-span TextRole sizes")) {
        return 1;
    }
    if (!check(rich_role_plan.has_value() &&
                   engine->text_caret(*rich_role_plan, "rich-role-text", 1)
                       .has_value(),
               "rich runs feed text caret geometry")) {
        return 1;
    }
    Scene rich_ellipsis_scene;
    rich_ellipsis_scene.root.id = "rich-ellipsis-root";
    rich_ellipsis_scene.root.kind = Kind::column;
    rich_ellipsis_scene.root.layout.width =
        SizeSpec::fixed(Length::px(80.0f));
    rich_ellipsis_scene.root.layout.height = SizeSpec::hug();
    Node rich_ellipsis;
    rich_ellipsis.id = "rich-ellipsis-text";
    rich_ellipsis.kind = Kind::text;
    rich_ellipsis.role = Role::body;
    rich_ellipsis.layout.width = SizeSpec::fixed(Length::px(80.0f));
    rich_ellipsis.layout.height = SizeSpec::fixed(Length::px(40.0f));
    rich_ellipsis.layout.max_lines = 1;
    rich_ellipsis.layout.overflow = TextOverflow::ellipsis;
    rich_ellipsis.spans = {
        TextSpan{.text = "AAAA AAAA ",
                 .text_role = libliui::ui::TextRole::caption},
        TextSpan{.text = "BBBB BBBB ",
                 .text_role = libliui::ui::TextRole::display},
    };
    rich_ellipsis_scene.root.children = {rich_ellipsis};
    const auto rich_ellipsis_plan = engine->solve(
        *theme, rich_ellipsis_scene, Viewport{80.0f, 100.0f});
    std::string rich_display_spans_text;
    if (rich_ellipsis_plan.has_value() &&
        !rich_ellipsis_plan->root.children.empty()) {
        for (const SolvedTextSpan &span :
             rich_ellipsis_plan->root.children[0].text_display_spans) {
            rich_display_spans_text += span.text;
        }
    }
    if (!check(rich_ellipsis_plan.has_value() &&
                   !rich_ellipsis_plan->root.children[0].text_display.empty() &&
                   !rich_ellipsis_plan->root.children[0]
                        .text_display_spans.empty() &&
                   rich_display_spans_text ==
                       rich_ellipsis_plan->root.children[0].text_display,
               "rich runs retain styles in ellipsis display spans")) {
        return 1;
    }
    Scene rich_shrink_base_scene;
    rich_shrink_base_scene.root.id = "rich-shrink-root";
    rich_shrink_base_scene.root.kind = Kind::column;
    rich_shrink_base_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    rich_shrink_base_scene.root.layout.height = SizeSpec::hug();
    Node rich_shrink;
    rich_shrink.id = "rich-shrink-text";
    rich_shrink.kind = Kind::text;
    rich_shrink.role = Role::body;
    rich_shrink.layout.width = SizeSpec::fixed(Length::px(100.0f));
    rich_shrink.layout.height = SizeSpec::fixed(Length::px(40.0f));
    rich_shrink.spans = {
        TextSpan{.text = "A",
                 .text_role = libliui::ui::TextRole::caption},
        TextSpan{.text = "B",
                 .text_role = libliui::ui::TextRole::display},
    };
    rich_shrink_base_scene.root.children = {rich_shrink};
    const auto rich_shrink_base_plan = engine->solve(
        *theme, rich_shrink_base_scene, Viewport{100.0f, 100.0f});
    rich_shrink_base_scene.root.children[0].layout.height =
        SizeSpec::fixed(Length::px(1.0f));
    rich_shrink_base_scene.root.children[0].layout.shrink_text = true;
    rich_shrink_base_scene.root.children[0].layout.min_text_scale = 0.25f;
    const auto rich_shrink_plan = engine->solve(
        *theme, rich_shrink_base_scene, Viewport{100.0f, 100.0f});
    if (!check(rich_shrink_base_plan.has_value() &&
                   rich_shrink_plan.has_value() &&
                   rich_shrink_base_plan->root.children.size() == 1 &&
                   rich_shrink_plan->root.children.size() == 1 &&
                   rich_shrink_plan->root.children[0].text_spans.size() == 2 &&
                   near(rich_shrink_plan->root.children[0]
                            .text_spans[0]
                            .style.size,
                        rich_shrink_base_plan->root.children[0]
                                .text_spans[0]
                                .style.size *
                            0.25f),
               "shrink_text scales every rich span")) {
        return 1;
    }
    Scene mix_scene;
    mix_scene.root.id = "mix-root";
    mix_scene.root.kind = Kind::text;
    mix_scene.root.role = Role::body;
    mix_scene.root.text = "M";
    mix_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    mix_scene.root.layout.height =
        SizeSpec::fixed(Length::px(40.0f));
    mix_scene.root.style.text_mix = ColorMix{
        .from = libliui::ui::ThemeColor::text,
        .to = libliui::ui::ThemeColor::accent,
        .amount = 0.5f,
    };
    const auto mix_plan =
        engine->solve(*theme, mix_scene, Viewport{100.0f, 100.0f});
    const auto mix_from = theme->color(libliui::ui::ThemeColor::text);
    const auto mix_to = theme->color(libliui::ui::ThemeColor::accent);
    if (!check(mix_plan.has_value() && mix_plan->diagnostics.empty() &&
                   mix_plan->root.style.text.has_value() && mix_from &&
                   mix_to &&
                   near(mix_plan->root.style.text->color.r,
                        (mix_from->r + mix_to->r) * 0.5f) &&
                   near(mix_plan->root.style.text->color.b,
                        (mix_from->b + mix_to->b) * 0.5f),
               "color mix interpolates resolved text color")) {
        return 1;
    }
    mix_scene.root.style.text_mix->amount = 1.5f;
    const auto bad_mix_plan =
        engine->solve(*theme, mix_scene, Viewport{100.0f, 100.0f});
    if (!check(bad_mix_plan.has_value() &&
                   has_code(*bad_mix_plan,
                            DiagnosticCode::color_mix_invalid),
               "invalid color mix amount is diagnosed")) {
        return 1;
    }
    Scene alternate_scene;
    alternate_scene.root.id = "alternate-root";
    alternate_scene.root.kind = Kind::text;
    alternate_scene.root.role = Role::body;
    alternate_scene.root.text = "A";
    alternate_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    alternate_scene.root.layout.height =
        SizeSpec::fixed(Length::px(40.0f));
    alternate_scene.root.style.font_family = FontFamily::alternate;
    const auto alternate_plan = engine->solve(
        *theme, alternate_scene, Viewport{100.0f, 100.0f});
    if (!check(alternate_plan.has_value() &&
                   alternate_plan->diagnostics.empty() &&
                   alternate_plan->root.style.font_family ==
                       FontFamily::alternate &&
                   alternate_plan->root.style.text.has_value() &&
                   alternate_plan->root.style.text->alternate,
               "alternate font family reaches resolved text style")) {
        return 1;
    }
    auto custom_theme = theme->with_custom_color(
        "brand", libliui::core::Color{0.10f, 0.20f, 0.30f, 1.0f});
    Scene custom_color_scene;
    custom_color_scene.root.id = "custom-color-root";
    custom_color_scene.root.kind = Kind::text;
    custom_color_scene.root.role = Role::body;
    custom_color_scene.root.text = "A";
    custom_color_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    custom_color_scene.root.layout.height =
        SizeSpec::fixed(Length::px(40.0f));
    custom_color_scene.root.style.custom_text_color = "brand";
    custom_color_scene.root.style.custom_fill = "brand";
    const auto custom_color_plan = custom_theme
        ? engine->solve(*custom_theme, custom_color_scene,
                        Viewport{100.0f, 100.0f})
        : std::expected<Plan, libliui::ui::Error>{
              std::unexpected(
                  libliui::ui::make_error(LIBLIUI_RESULT_INTERNAL))};
    if (!check(custom_theme.has_value() && custom_color_plan.has_value() &&
                   custom_color_plan->diagnostics.empty() &&
                   custom_color_plan->root.style.text.has_value() &&
                   near(custom_color_plan->root.style.text->color.r, 0.10f) &&
                   custom_color_plan->root.style.fill.has_value() &&
                   near(custom_color_plan->root.style.fill->b, 0.30f),
               "custom theme color reaches xun text and fill")) {
        return 1;
    }
    custom_color_scene.root.style.custom_text_color = "missing";
    const auto missing_color_plan = custom_theme
        ? engine->solve(*custom_theme, custom_color_scene,
                        Viewport{100.0f, 100.0f})
        : std::expected<Plan, libliui::ui::Error>{
              std::unexpected(
                  libliui::ui::make_error(LIBLIUI_RESULT_INTERNAL))};
    if (!check(missing_color_plan.has_value() &&
                   has_code(*missing_color_plan,
                            DiagnosticCode::custom_color_missing),
               "missing custom theme color is diagnosed")) {
        return 1;
    }
    Scene channel_scene;
    channel_scene.root.id = "channel-root";
    channel_scene.root.kind = Kind::text;
    channel_scene.root.role = Role::body;
    channel_scene.root.text = "A";
    channel_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    channel_scene.root.layout.height =
        SizeSpec::fixed(Length::px(40.0f));
    ColorMix channel_mix;
    channel_mix.from = libliui::ui::ThemeColor::text;
    channel_mix.to = libliui::ui::ThemeColor::accent;
    channel_mix.amount_channel = "mix";
    channel_scene.root.style.text_mix = channel_mix;
    channel_scene.root.style.opacity_channel = "fade";
    channel_scene.animations["mix"].snap(0.5);
    channel_scene.animations["fade"].snap(0.25);
    const auto channel_plan =
        engine->solve(*theme, channel_scene, Viewport{100.0f, 100.0f});
    const auto channel_from = theme->color(libliui::ui::ThemeColor::text);
    const auto channel_to = theme->color(libliui::ui::ThemeColor::accent);
    if (!check(channel_plan.has_value() &&
                   channel_plan->diagnostics.empty() &&
                   channel_plan->root.style.text.has_value() &&
                   channel_from && channel_to &&
                   near(channel_plan->root.style.text->color.r,
                        (channel_from->r + channel_to->r) * 0.5f) &&
                   near(channel_plan->root.style.opacity, 0.25f),
               "scene animation channels drive mix amount and opacity")) {
        return 1;
    }
    channel_scene.animations.erase("mix");
    const auto missing_channel_plan =
        engine->solve(*theme, channel_scene, Viewport{100.0f, 100.0f});
    if (!check(missing_channel_plan.has_value() &&
                   has_code(*missing_channel_plan,
                            DiagnosticCode::animation_channel_missing),
               "missing scene animation channel is diagnosed")) {
        return 1;
    }
    Scene auto_scene;
    auto &auto_channel = auto_scene.animations["pulse"];
    auto_channel.response = 0.2;
    auto_channel.snap(0.0);
    auto_channel.set_target(1.0);
    auto_scene.advance(0.1);
    const double after_one = auto_channel.value();
    auto_scene.advance(2.0);
    if (!check(after_one > 0.0 && after_one < 1.0 &&
                   near(auto_channel.value(), 1.0),
               "Scene::advance advances named channels automatically")) {
        return 1;
    }
    Scene clock_scene;
    auto &clock_channel = clock_scene.animations["clock.fade"];
    clock_channel.response = 0.2;
    clock_channel.snap(0.0);
    clock_channel.set_target(1.0);
    clock_scene.root.id = "clock-root";
    clock_scene.root.kind = Kind::text;
    clock_scene.root.role = Role::body;
    clock_scene.root.text = "A";
    clock_scene.root.layout.width = SizeSpec::fixed(Length::px(50.0f));
    clock_scene.root.layout.height = SizeSpec::fixed(Length::px(20.0f));
    clock_scene.root.style.opacity_channel = "clock.fade";
    const auto clock_first = engine->solve_animated(
        *theme, clock_scene, Viewport{100.0f, 100.0f}, 10.0);
    const auto clock_second = engine->solve_animated(
        *theme, clock_scene, Viewport{100.0f, 100.0f}, 10.1);
    if (!check(clock_first.has_value() && clock_second.has_value() &&
                   near(clock_first->root.style.opacity, 0.0f) &&
                   clock_second->root.style.opacity > 0.0f &&
                   clock_second->root.style.opacity < 1.0f &&
                   clock_scene.animating(),
               "solve_animated advances Scene channels from absolute time")) {
        return 1;
    }
    clock_scene.advance_to(9.0);
    const double after_backward = clock_channel.value();
    clock_scene.advance_to(9.0);
    if (!check(near(clock_channel.value(), after_backward),
               "Scene animation clock does not advance on repeated time")) {
        return 1;
    }
    clock_scene.advance_to(20.0);
    if (!check(near(clock_channel.value(), 1.0) &&
                   !clock_scene.animating(),
               "Scene animation clock settles with a large elapsed step")) {
        return 1;
    }

    Scene scroll_channel_scene;
    scroll_channel_scene.root.id = "scroll-channel-root";
    scroll_channel_scene.root.kind = Kind::scroll;
    scroll_channel_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    scroll_channel_scene.root.layout.height =
        SizeSpec::fixed(Length::px(100.0f));
    scroll_channel_scene.root.layout.scroll_axis = ScrollAxis::vertical;
    scroll_channel_scene.root.layout.scroll_y_channel = "scroll.y";
    Node tall;
    tall.id = "scroll-tall";
    tall.layout.height = SizeSpec::fixed(Length::px(200.0f));
    scroll_channel_scene.root.children = {tall};
    scroll_channel_scene.animations["scroll.y"].snap(50.0);
    const auto scroll_channel_plan =
        engine->solve(*theme, scroll_channel_scene, Viewport{100.0f, 100.0f});
    if (!check(scroll_channel_plan.has_value() &&
                   scroll_channel_plan->diagnostics.empty() &&
                   near(scroll_channel_plan->root.scroll_y, 50.0f),
               "scroll channel resolves a Scene animation value")) {
        return 1;
    }
    Scene node_scale_scene;
    node_scale_scene.root.id = "node-scale-root";
    node_scale_scene.root.kind = Kind::text;
    node_scale_scene.root.role = Role::body;
    node_scale_scene.root.text = "A";
    node_scale_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    node_scale_scene.root.layout.height =
        SizeSpec::fixed(Length::px(40.0f));
    node_scale_scene.root.style.scale = 0.5f;
    node_scale_scene.root.style.scale_channel = "press.scale";
    node_scale_scene.animations["press.scale"].snap(0.75);
    const auto node_scale_plan =
        engine->solve(*theme, node_scale_scene, Viewport{100.0f, 100.0f});
    if (!check(node_scale_plan.has_value() &&
                   node_scale_plan->diagnostics.empty() &&
                   near(node_scale_plan->root.style.scale, 0.75f),
               "scale animation channel drives resolved scale")) {
        return 1;
    }
    node_scale_scene.animations["press.scale"].snap(0.0);
    const auto bad_node_scale_plan =
        engine->solve(*theme, node_scale_scene, Viewport{100.0f, 100.0f});
    if (!check(bad_node_scale_plan.has_value() &&
                   has_code(*bad_node_scale_plan,
                            DiagnosticCode::scale_invalid) &&
                   near(bad_node_scale_plan->root.style.scale, 1.0f),
               "invalid scale falls back to 1 and warns")) {
        return 1;
    }
    Scene aspect_scene;
    aspect_scene.root.id = "aspect-root";
    aspect_scene.root.kind = Kind::column;
    aspect_scene.root.layout.width =
        SizeSpec::fixed(Length::px(300.0f));
    aspect_scene.root.layout.height = SizeSpec::hug();
    Node aspect_grid;
    aspect_grid.id = "aspect-grid";
    aspect_grid.kind = Kind::grid;
    aspect_grid.layout.width = SizeSpec::fill();
    aspect_grid.layout.height = SizeSpec::hug();
    aspect_grid.layout.aspect = 1.0f;
    aspect_grid.layout.columns = 3;
    aspect_scene.root.children = {aspect_grid};
    const auto aspect_plan =
        engine->solve(*theme, aspect_scene, Viewport{300.0f, 400.0f});
    if (!check(aspect_plan.has_value() && aspect_plan->diagnostics.empty() &&
                   near(aspect_plan->root.box.height, 300.0f) &&
                   near(aspect_plan->root.children[0].box.width, 300.0f) &&
                   near(aspect_plan->root.children[0].box.height, 300.0f),
               "aspect derives the missing axis")) {
        return 1;
    }
    aspect_scene.root.children[0].layout.aspect = 0.0f;
    const auto bad_aspect_plan =
        engine->solve(*theme, aspect_scene, Viewport{300.0f, 400.0f});
    if (!check(bad_aspect_plan.has_value() &&
                   has_code(*bad_aspect_plan,
                            DiagnosticCode::aspect_invalid),
               "invalid aspect is diagnosed")) {
        return 1;
    }
    Scene scale_scene;
    scale_scene.root.id = "scale-root";
    scale_scene.root.kind = Kind::column;
    scale_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    scale_scene.root.layout.height = SizeSpec::hug();
    Node scale_base;
    scale_base.id = "scale-base";
    scale_base.kind = Kind::text;
    scale_base.role = Role::body;
    scale_base.text = "A";
    scale_base.layout.width = SizeSpec::fixed(Length::px(200.0f));
    scale_base.layout.height = SizeSpec::fixed(Length::px(40.0f));
    Node scale_half = scale_base;
    scale_half.id = "scale-half";
    scale_half.style.text_scale = 0.5f;
    scale_scene.root.children = {scale_base, scale_half};
    const auto scale_plan =
        engine->solve(*theme, scale_scene, Viewport{200.0f, 100.0f});
    if (!check(scale_plan.has_value() && scale_plan->diagnostics.empty() &&
                   scale_plan->root.children.size() == 2 &&
                   scale_plan->root.children[0].style.text.has_value() &&
                   scale_plan->root.children[1].style.text.has_value() &&
                   near(scale_plan->root.children[1].style.text->size,
                        scale_plan->root.children[0].style.text->size * 0.5f),
               "text_scale scales the resolved text style")) {
        return 1;
    }
    scale_scene.root.children[1].style.text_scale = 0.0f;
    const auto bad_scale_plan =
        engine->solve(*theme, scale_scene, Viewport{200.0f, 100.0f});
    if (!check(bad_scale_plan.has_value() &&
                   has_code(*bad_scale_plan,
                            DiagnosticCode::text_scale_invalid),
               "invalid text_scale is diagnosed")) {
        return 1;
    }
    Scene shrink_scene;
    shrink_scene.root.id = "shrink-root";
    shrink_scene.root.kind = Kind::text;
    shrink_scene.root.role = Role::body;
    shrink_scene.root.text = "A";
    shrink_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    shrink_scene.root.layout.height =
        SizeSpec::fixed(Length::px(20.0f));
    const auto shrink_base_plan =
        engine->solve(*theme, shrink_scene, Viewport{100.0f, 100.0f});
    shrink_scene.root.layout.height =
        SizeSpec::fixed(Length::px(1.0f));
    shrink_scene.root.layout.shrink_text = true;
    shrink_scene.root.layout.min_text_scale = 0.25f;
    const auto shrink_plan =
        engine->solve(*theme, shrink_scene, Viewport{100.0f, 100.0f});
    if (!check(shrink_base_plan.has_value() && shrink_plan.has_value() &&
                   shrink_base_plan->root.style.text.has_value() &&
                   shrink_plan->root.style.text.has_value() &&
                   shrink_plan->root.style.text->size <
                       shrink_base_plan->root.style.text->size &&
                   near(shrink_plan->root.style.text->size,
                        shrink_base_plan->root.style.text->size * 0.25f),
               "shrink_text scales text down when height is bounded")) {
        return 1;
    }
    const auto caret =
        engine->text_caret(plan, "title", 0, true);
    const auto selection = engine->text_selection(plan, "title", 0, 2);
    if (!check(caret.has_value() && caret->line == 0 &&
                   caret->rect.width > 0.0f &&
                   selection.has_value() && !selection->empty(),
               "text caret/selection geometry")) {
        return 1;
    }

    std::vector<PatchOp> patch_ops;
    patch_ops.emplace_back(SetText{"title", "Ship"});
    const auto patched =
        patch(scene, patch_ops, scene.revision);
    if (!check(patched.has_value(), "patch set_text") ||
        !check(patched->revision == scene.revision + 1,
               "patch increments revision") ||
        !check(scene.root.children[0].text == "Deploy",
               "patch keeps the input scene immutable") ||
        !check(patched->root.children[0].text == "Ship",
               "patch changes the targeted text")) {
        return 1;
    }
    const auto patched_plan =
        engine->solve(*theme, *patched, Viewport{360.0f, 480.0f});
    if (!check(patched_plan.has_value() &&
                   patched_plan->root.children[0].text_content == "Ship",
               "patched scene solves with the new text")) {
        return 1;
    }
    const PlanDiff changed = diff(plan, *patched_plan);
    const NodeDelta *title_delta = find_delta(changed, "title");
    if (!check(changed.before_revision == 7 &&
                   changed.after_revision == 8 &&
                   !changed.empty() && title_delta != nullptr &&
                   title_delta->text_changed && !title_delta->added &&
                   !title_delta->removed,
               "diff reports changed text and revisions") ||
        !check(diff(plan, plan).empty(), "diff of identical plans is empty")) {
        return 1;
    }

    std::vector<PatchOp> structural_ops;
    Node inserted;
    inserted.id = "inserted";
    inserted.kind = Kind::text;
    inserted.role = Role::caption;
    inserted.layout.width = SizeSpec::fill();
    inserted.text = "inserted";
    structural_ops.emplace_back(
        InsertChild{"root", 1, inserted});
    const auto inserted_scene = patch(scene, structural_ops, 7);
    if (!check(inserted_scene.has_value() &&
                   inserted_scene->root.children.size() == 3 &&
                   inserted_scene->root.children[1].id == "inserted",
               "patch inserts a child at an index")) {
        return 1;
    }
    const auto inserted_plan =
        engine->solve(*theme, *inserted_scene, Viewport{360.0f, 480.0f});
    if (!check(inserted_plan.has_value(), "solve inserted scene") ||
        !check(find_delta(diff(plan, *inserted_plan), "inserted") !=
                   nullptr,
               "diff reports an added node")) {
        return 1;
    }
    std::vector<PatchOp> remove_ops;
    remove_ops.emplace_back(RemoveNode{"inserted"});
    const auto removed_scene =
        patch(*inserted_scene, remove_ops, inserted_scene->revision);
    if (!check(removed_scene.has_value() &&
                   removed_scene->root.children.size() == 2 &&
                   removed_scene->root.children[0].id == "title" &&
                   removed_scene->root.children[1].id == "body",
               "patch removes a child")) {
        return 1;
    }

    const auto stale = patch(scene, patch_ops, 99);
    std::vector<PatchOp> invalid_ops;
    invalid_ops.emplace_back(SetText{"root", "not a text node"});
    const auto invalid = patch(scene, invalid_ops);
    if (!check(!stale.has_value() &&
                   stale.error().code == DiagnosticCode::revision_mismatch,
               "patch rejects a stale revision") ||
        !check(!invalid.has_value() &&
                   invalid.error().code ==
                       DiagnosticCode::patch_target_invalid,
               "patch rejects an invalid target")) {
        return 1;
    }
    std::vector<PatchOp> partial_ops;
    partial_ops.emplace_back(SetText{"title", "ok"});
    partial_ops.emplace_back(SetText{"missing", "no"});
    const auto partial = patch(scene, partial_ops);
    if (!check(!partial.has_value() &&
                   partial.error().operation_index.has_value() &&
                   *partial.error().operation_index == 1 &&
                   partial.error().code ==
                       DiagnosticCode::node_not_found,
               "patch reports the failing operation index")) {
        return 1;
    }
    Plan with_diagnostic = plan;
    with_diagnostic.diagnostics.push_back(Diagnostic{
        .severity = Severity::warning,
        .code = DiagnosticCode::content_overflow,
        .node = "title",
        .message = "synthetic diagnostic",
    });
    if (!check(diff(plan, with_diagnostic).added_diagnostics.size() == 1 &&
                   diff(plan, with_diagnostic).removed_diagnostics.empty(),
               "diff reports added diagnostics")) {
        return 1;
    }

    // Width Fill in a row is distributed across the bounded main axis.
    Scene row_scene;
    row_scene.root.id = "row";
    row_scene.root.kind = Kind::row;
    row_scene.root.layout.width = SizeSpec::fixed(Length::px(300.0f));
    row_scene.root.layout.height = SizeSpec::hug();
    Node row_child;
    row_child.id = "row-child";
    row_child.kind = Kind::text;
    row_child.role = Role::body;
    row_child.layout.width = SizeSpec::fill();
    row_child.text = "child";
    row_scene.root.children.push_back(row_child);
    const auto row_plan =
        engine->solve(*theme, row_scene, Viewport{300.0f, 200.0f});
    if (!check(row_plan.has_value(), "solve row") ||
        !check(row_plan->diagnostics.empty(),
               "main-axis Fill should not diagnose") ||
        !check(row_plan->root.children.size() == 1 &&
                   near(row_plan->root.children[0].box.width, 300.0f),
               "row main-axis Fill consumes available width")) {
        return 1;
    }

    // Weighted main-axis Fill is deterministic and preserves the remainder.
    Scene weighted_row_scene;
    weighted_row_scene.root.id = "weighted-row";
    weighted_row_scene.root.kind = Kind::row;
    weighted_row_scene.root.layout.width =
        SizeSpec::fixed(Length::px(300.0f));
    weighted_row_scene.root.layout.height = SizeSpec::hug();
    weighted_row_scene.root.layout.gap = Length::px(0.0f);
    Node first;
    first.id = "first";
    first.kind = Kind::text;
    first.role = Role::body;
    first.layout.width = SizeSpec::fill(1.0f);
    first.text = "one";
    Node second;
    second.id = "second";
    second.kind = Kind::text;
    second.role = Role::body;
    second.layout.width = SizeSpec::fill(2.0f);
    second.text = "two";
    weighted_row_scene.root.children.push_back(first);
    weighted_row_scene.root.children.push_back(second);
    const auto weighted_plan =
        engine->solve(*theme, weighted_row_scene, Viewport{300.0f, 200.0f});
    if (!check(weighted_plan.has_value(), "solve weighted row") ||
        !check(weighted_plan->root.children.size() == 2 &&
                   near(weighted_plan->root.children[0].box.width, 100.0f) &&
                   near(weighted_plan->root.children[1].box.width, 200.0f),
               "weighted main-axis Fill distributes by weight")) {
        return 1;
    }

    // Column main-axis (height) Fill uses the same distribution and forces
    // the child's final height before measuring its internals.
    Scene weighted_column_scene;
    weighted_column_scene.root.id = "weighted-column";
    weighted_column_scene.root.kind = Kind::column;
    weighted_column_scene.root.layout.width =
        SizeSpec::fixed(Length::px(300.0f));
    weighted_column_scene.root.layout.height =
        SizeSpec::fixed(Length::px(200.0f));
    weighted_column_scene.root.layout.gap = Length::px(0.0f);
    Node top;
    top.id = "top";
    top.kind = Kind::row;
    top.layout.width = SizeSpec::fill();
    top.layout.height = SizeSpec::fill(1.0f);
    Node bottom;
    bottom.id = "bottom";
    bottom.kind = Kind::row;
    bottom.layout.width = SizeSpec::fill();
    bottom.layout.height = SizeSpec::fill(2.0f);
    weighted_column_scene.root.children.push_back(top);
    weighted_column_scene.root.children.push_back(bottom);
    const auto weighted_column_plan =
        engine->solve(*theme, weighted_column_scene,
                      Viewport{300.0f, 200.0f});
    if (!check(weighted_column_plan.has_value(),
               "solve weighted column") ||
        !check(weighted_column_plan->diagnostics.empty(),
               "column main-axis Fill should not diagnose") ||
        !check(weighted_column_plan->root.children.size() == 2 &&
                   near(weighted_column_plan->root.children[0].box.height,
                        200.0f / 3.0f) &&
                   near(weighted_column_plan->root.children[1].box.height,
                        400.0f / 3.0f),
               "column main-axis Fill distributes height by weight")) {
        return 1;
    }

    // Width Fill under a Hug column has no bounded parent cross size.
    Scene hug_scene;
    hug_scene.root.id = "hug";
    hug_scene.root.kind = Kind::column;
    hug_scene.root.layout.width = SizeSpec::hug();
    hug_scene.root.layout.height = SizeSpec::hug();
    Node hug_child;
    hug_child.id = "hug-child";
    hug_child.kind = Kind::text;
    hug_child.role = Role::body;
    hug_child.layout.width = SizeSpec::fill();
    hug_child.text = "child";
    hug_scene.root.children.push_back(hug_child);
    const auto hug_plan =
        engine->solve(*theme, hug_scene, Viewport{300.0f, 200.0f});
    if (!check(hug_plan.has_value(), "solve hug") ||
        !check(has_code(*hug_plan, DiagnosticCode::unbounded_fill),
               "unbounded Fill is diagnosed")) {
        return 1;
    }
    bool fill_suggestion = false;
    for (const Diagnostic &diagnostic : hug_plan->diagnostics) {
        if (diagnostic.code == DiagnosticCode::unbounded_fill &&
            !diagnostic.suggestions.empty()) {
            fill_suggestion = true;
        }
    }
    if (!check(fill_suggestion,
               "unbounded Fill carries a repair suggestion")) {
        return 1;
    }
    Layout repaired_root = hug_scene.root.layout;
    repaired_root.width = SizeSpec::fixed(Length::px(300.0f));
    std::vector<PatchOp> repair_ops;
    repair_ops.emplace_back(
        SetLayout{"hug", repaired_root});
    const auto repaired_scene =
        patch(hug_scene, repair_ops, hug_scene.revision);
    if (!check(repaired_scene.has_value(),
               "suggested parent-axis repair applies")) {
        return 1;
    }
    const auto repaired_plan =
        engine->solve(*theme, *repaired_scene, Viewport{300.0f, 200.0f});
    if (!check(repaired_plan.has_value() &&
                   !has_code(*repaired_plan,
                             DiagnosticCode::unbounded_fill),
               "suggested parent-axis repair clears unbounded Fill")) {
        return 1;
    }

    // A fixed-height text node reports measured overflow instead of shrinking
    // or dropping the content.
    Scene overflow_scene;
    overflow_scene.root.id = "overflow-root";
    overflow_scene.root.kind = Kind::column;
    overflow_scene.root.layout.width = SizeSpec::fixed(Length::px(300.0f));
    overflow_scene.root.layout.height = SizeSpec::fixed(Length::px(60.0f));
    Node long_text;
    long_text.id = "long-text";
    long_text.kind = Kind::text;
    long_text.role = Role::body;
    long_text.layout.width = SizeSpec::fill();
    long_text.layout.height = SizeSpec::fixed(Length::px(10.0f));
    long_text.text =
        "The new build will be published to the stable channel and the "
        "release notes will be updated for every platform.";
    overflow_scene.root.children.push_back(long_text);
    const auto overflow_plan =
        engine->solve(*theme, overflow_scene, Viewport{300.0f, 200.0f});
    if (!check(overflow_plan.has_value(), "solve overflow") ||
        !check(has_code(*overflow_plan, DiagnosticCode::text_overflow),
               "text overflow is diagnosed")) {
        return 1;
    }

    Scene low_contrast_scene;
    low_contrast_scene.root.id = "contrast-root";
    low_contrast_scene.root.kind = Kind::column;
    low_contrast_scene.root.role = Role::panel;
    low_contrast_scene.root.layout.width =
        SizeSpec::fixed(Length::px(300.0f));
    low_contrast_scene.root.layout.height = SizeSpec::hug();
    Node low_contrast_text;
    low_contrast_text.id = "low-contrast";
    low_contrast_text.kind = Kind::text;
    low_contrast_text.role = Role::body;
    low_contrast_text.layout.width = SizeSpec::fill();
    low_contrast_text.layout.height = SizeSpec::hug();
    low_contrast_text.style.text_color = libliui::ui::ThemeColor::surface;
    low_contrast_text.text = "low contrast";
    low_contrast_scene.root.children.push_back(low_contrast_text);
    const auto low_contrast_plan =
        engine->solve(*theme, low_contrast_scene,
                      Viewport{300.0f, 200.0f});
    if (!check(low_contrast_plan.has_value(), "solve low contrast") ||
        !check(has_code(validate(*low_contrast_plan).diagnostics,
                        DiagnosticCode::contrast_low),
               "validate reports low text contrast")) {
        return 1;
    }

    Scene leaf_scene;
    leaf_scene.root.id = "leaf-root";
    leaf_scene.root.kind = Kind::column;
    leaf_scene.root.layout.width = SizeSpec::fixed(Length::px(200.0f));
    leaf_scene.root.layout.height = SizeSpec::hug();
    Node custom_leaf;
    custom_leaf.id = "leaf";
    custom_leaf.kind = Kind::custom;
    custom_leaf.leaf = "app.button";
    custom_leaf.layout.width = SizeSpec::fixed(Length::px(80.0f));
    custom_leaf.layout.height = SizeSpec::fixed(Length::px(40.0f));
    leaf_scene.root.children.push_back(custom_leaf);
    const auto leaf_plan =
        engine->solve(*theme, leaf_scene, Viewport{200.0f, 200.0f});
    if (!check(leaf_plan.has_value() && leaf_plan->diagnostics.empty(),
               "solve custom leaf") ||
        !check(leaf_plan->root.children.size() == 1 &&
                   leaf_plan->root.children[0].kind == Kind::custom &&
                   leaf_plan->root.children[0].leaf == "app.button" &&
                   near(leaf_plan->root.children[0].box.width, 80.0f) &&
                   near(leaf_plan->root.children[0].box.height, 40.0f),
               "custom leaf keeps its id, name and box")) {
        return 1;
    }
    Node height_only_leaf = custom_leaf;
    height_only_leaf.id = "height-only";
    height_only_leaf.layout.height = SizeSpec::hug();
    leaf_scene.root.children = {height_only_leaf};
    const auto height_only_plan =
        engine->solve(*theme, leaf_scene, Viewport{200.0f, 200.0f});
    if (!check(height_only_plan.has_value() &&
                   has_code(*height_only_plan,
                            DiagnosticCode::custom_leaf_needs_size) &&
                   height_only_plan->diagnostics[0].message.find("height") !=
                       std::string::npos,
               "custom leaf diagnostic names the unbounded height axis")) {
        return 1;
    }
    Scene ui_scene;
    ui_scene.root.id = "ui-root";
    ui_scene.root.kind = Kind::column;
    ui_scene.root.layout.width = SizeSpec::fixed(Length::px(200.0f));
    ui_scene.root.layout.height = SizeSpec::hug();
    Node ui_node;
    ui_node.id = "ui-button";
    ui_node.kind = Kind::ui;
    ui_node.ui = "button";
    ui_node.layout.width = SizeSpec::fixed(Length::px(80.0f));
    ui_node.layout.height = SizeSpec::fixed(Length::px(40.0f));
    ui_scene.root.children = {ui_node};
    const auto ui_plan =
        engine->solve(*theme, ui_scene, Viewport{200.0f, 200.0f});
    if (!check(ui_plan.has_value() && ui_plan->diagnostics.empty() &&
                   ui_plan->root.children.size() == 1 &&
                   ui_plan->root.children[0].kind == Kind::ui &&
                   ui_plan->root.children[0].ui == "button" &&
                   near(ui_plan->root.children[0].box.width, 80.0f),
               "ui node keeps its control name and box")) {
        return 1;
    }
    Node hug_ui = ui_node;
    hug_ui.id = "ui-hug-button";
    hug_ui.layout.width = SizeSpec::hug();
    hug_ui.layout.height = SizeSpec::fixed(Length::px(28.0f));
    ui_scene.root.children = {hug_ui};
    const auto hug_ui_plan =
        engine->solve(*theme, ui_scene, Viewport{200.0f, 200.0f});
    if (!check(hug_ui_plan.has_value() &&
                   hug_ui_plan->diagnostics.empty() &&
                   hug_ui_plan->root.children.size() == 1 &&
                   hug_ui_plan->root.children[0].box.width > 0.0f &&
                   near(hug_ui_plan->root.children[0].box.height, 28.0f),
               "ui button measures hug width from ui::measure_button")) {
        return 1;
    }
    Node hug_chip = ui_node;
    hug_chip.id = "ui-hug-chip";
    hug_chip.ui = "chip";
    hug_chip.text = "标签";
    hug_chip.layout.width = SizeSpec::hug();
    hug_chip.layout.height = SizeSpec::fixed(Length::px(28.0f));
    ui_scene.root.children = {hug_chip};
    const auto hug_chip_plan =
        engine->solve(*theme, ui_scene, Viewport{200.0f, 200.0f});
    if (!check(hug_chip_plan.has_value() &&
                   hug_chip_plan->diagnostics.empty() &&
                   hug_chip_plan->root.children.size() == 1 &&
                   hug_chip_plan->root.children[0].box.width > 0.0f &&
                   near(hug_chip_plan->root.children[0].box.height, 28.0f),
               "ui chip measures hug width from ui::measure_chip")) {
        return 1;
    }
    Node unnamed_ui = ui_node;
    unnamed_ui.id = "ui-unnamed";
    unnamed_ui.ui.clear();
    unnamed_ui.layout.height = SizeSpec::hug();
    ui_scene.root.children = {unnamed_ui};
    const auto unnamed_ui_plan =
        engine->solve(*theme, ui_scene, Viewport{200.0f, 200.0f});
    if (!check(unnamed_ui_plan.has_value() &&
                   has_code(*unnamed_ui_plan,
                            DiagnosticCode::ui_missing_name) &&
                   has_code(*unnamed_ui_plan,
                            DiagnosticCode::ui_needs_size),
               "ui node validates name and size")) {
        return 1;
    }
    Node unnamed_leaf = custom_leaf;
    unnamed_leaf.id = "unnamed";
    unnamed_leaf.leaf.clear();
    leaf_scene.root.children = {unnamed_leaf};
    const auto unnamed_plan =
        engine->solve(*theme, leaf_scene, Viewport{200.0f, 200.0f});
    if (!check(unnamed_plan.has_value() &&
                   has_code(*unnamed_plan,
                            DiagnosticCode::custom_leaf_missing_name),
               "custom leaf validates its name")) {
        return 1;
    }

    Scene image_scene;
    image_scene.root.id = "image-root";
    image_scene.root.kind = Kind::column;
    image_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    image_scene.root.layout.height = SizeSpec::hug();
    Node image_child;
    image_child.id = "image-child";
    image_child.kind = Kind::image;
    image_child.image = "hero";
    image_child.layout.width = SizeSpec::fixed(Length::px(80.0f));
    image_child.layout.height = SizeSpec::fixed(Length::px(40.0f));
    image_scene.root.children = {image_child};
    const auto image_plan =
        engine->solve(*theme, image_scene, Viewport{200.0f, 200.0f});
    if (!check(image_plan.has_value() && image_plan->diagnostics.empty() &&
                   image_plan->root.children.size() == 1 &&
                   image_plan->root.children[0].kind == Kind::image &&
                   image_plan->root.children[0].image == "hero" &&
                   near(image_plan->root.children[0].box.width, 80.0f) &&
                   near(image_plan->root.children[0].box.height, 40.0f),
               "image node keeps its resource name and box")) {
        return 1;
    }
    Node unnamed_image = image_child;
    unnamed_image.id = "unnamed-image";
    unnamed_image.image.clear();
    image_scene.root.children = {unnamed_image};
    const auto unnamed_image_plan =
        engine->solve(*theme, image_scene, Viewport{200.0f, 200.0f});
    if (!check(unnamed_image_plan.has_value() &&
                   has_code(*unnamed_image_plan,
                            DiagnosticCode::image_missing_name),
               "image validates its resource name")) {
        return 1;
    }

    Scene overlay_scene;
    overlay_scene.root.id = "overlay-root";
    overlay_scene.root.kind = Kind::column;
    overlay_scene.root.layout.width = SizeSpec::fixed(Length::px(200.0f));
    overlay_scene.root.layout.height = SizeSpec::hug();
    Node overlay;
    overlay.id = "stack";
    overlay.kind = Kind::overlay;
    overlay.layout.clip = true;
    overlay.style.radius = 6.0f;
    overlay.layout.width = SizeSpec::fill();
    overlay.layout.height = SizeSpec::hug();
    Node overlay_base;
    overlay_base.id = "base";
    overlay_base.kind = Kind::text;
    overlay_base.role = Role::body;
    overlay_base.layout.width = SizeSpec::fill();
    overlay_base.layout.height = SizeSpec::hug();
    overlay_base.text = "base";
    Node overlay_top;
    overlay_top.id = "top";
    overlay_top.kind = Kind::text;
    overlay_top.role = Role::caption;
    overlay_top.layout.width = SizeSpec::fill();
    overlay_top.layout.height = SizeSpec::hug();
    overlay_top.text = "top";
    overlay.children.push_back(overlay_base);
    overlay.children.push_back(overlay_top);
    overlay_scene.root.children.push_back(overlay);
    const auto overlay_plan =
        engine->solve(*theme, overlay_scene, Viewport{200.0f, 200.0f});
    if (!check(overlay_plan.has_value() &&
                   overlay_plan->root.children.size() == 1 &&
                   overlay_plan->root.children[0].children.size() == 2,
               "solve overlay") ||
        !check(near(overlay_plan->root.children[0].children[0].box.x, 0.0f) &&
                   near(overlay_plan->root.children[0].children[0].box.y, 0.0f) &&
                   near(overlay_plan->root.children[0].children[1].box.x, 0.0f) &&
                   near(overlay_plan->root.children[0].children[1].box.y, 0.0f) &&
                   near(overlay_plan->root.children[0].children[0].box.width,
                        200.0f),
               "overlay children share the content origin") ||
        !check(overlay_plan->root.children[0].clip &&
                   near(overlay_plan->root.children[0].style.radius, 6.0f),
               "overlay keeps clip and radius")) {
        return 1;
    }

    Scene alignment_scene;
    alignment_scene.root.id = "align-root";
    alignment_scene.root.kind = Kind::overlay;
    alignment_scene.root.layout.width = SizeSpec::fill();
    alignment_scene.root.layout.height = SizeSpec::fill();
    alignment_scene.root.layout.align_x = Align::center;
    alignment_scene.root.layout.align_y = Align::end;
    Node badge;
    badge.id = "badge";
    badge.kind = Kind::text;
    badge.role = Role::caption;
    badge.layout.width = SizeSpec::fixed(Length::px(80.0f));
    badge.layout.height = SizeSpec::fixed(Length::px(40.0f));
    badge.text = "badge";
    alignment_scene.root.children.push_back(badge);
    const auto alignment_plan = engine->solve(
        *theme, alignment_scene, Viewport{200.0f, 100.0f});
    if (!check(alignment_plan.has_value() &&
                   alignment_plan->root.children.size() == 1 &&
                   near(alignment_plan->root.children[0].box.x, 60.0f) &&
                   near(alignment_plan->root.children[0].box.y, 60.0f),
               "overlay alignment centers/sends children within content")) {
        return 1;
    }

    Scene grid_scene;
    grid_scene.root.id = "grid-root";
    grid_scene.root.kind = Kind::column;
    grid_scene.root.layout.width = SizeSpec::fixed(Length::px(300.0f));
    grid_scene.root.layout.height = SizeSpec::hug();
    Node grid;
    grid.id = "grid";
    grid.kind = Kind::grid;
    grid.layout.width = SizeSpec::fill();
    grid.layout.height = SizeSpec::hug();
    grid.layout.gap = Length::px(8.0f);
    grid.layout.columns = 2;
    const char *grid_text[] = {"one", "two", "three", "four"};
    for (int index = 0; index < 4; ++index) {
        Node cell;
        cell.id = std::string("cell-") + std::to_string(index);
        cell.kind = Kind::text;
        cell.role = Role::body;
        cell.layout.width = SizeSpec::fill();
        cell.layout.height = SizeSpec::hug();
        cell.text = grid_text[index];
        grid.children.push_back(cell);
    }
    grid_scene.root.children.push_back(grid);
    const auto grid_plan =
        engine->solve(*theme, grid_scene, Viewport{300.0f, 200.0f});
    if (!check(grid_plan.has_value() && grid_plan->diagnostics.empty(),
               "solve grid") ||
        !check(grid_plan->root.children.size() == 1 &&
                   grid_plan->root.children[0].children.size() == 4,
               "grid has four cells") ||
        !check(near(grid_plan->root.children[0].children[0].box.width,
                    146.0f) &&
                   near(grid_plan->root.children[0].children[1].box.x,
                        154.0f) &&
                   grid_plan->root.children[0].children[2].box.y >
                       grid_plan->root.children[0].children[0].box.y,
               "grid places cells by column and row")) {
        return 1;
    }

    Scene state_scene;
    state_scene.root.id = "state-root";
    state_scene.root.kind = Kind::column;
    state_scene.root.layout.width = SizeSpec::fixed(Length::px(300.0f));
    state_scene.root.layout.height = SizeSpec::hug();
    Node state_text;
    state_text.id = "state-text";
    state_text.kind = Kind::text;
    state_text.role = Role::action_primary;
    state_text.state = State::hover;
    state_text.state_style.hover = Style{
        .text_color = libliui::ui::ThemeColor::danger,
    };
    state_text.layout.width = SizeSpec::fill();
    state_text.layout.height = SizeSpec::hug();
    state_text.text = "Hover";
    state_scene.root.children.push_back(state_text);
    const auto state_plan =
        engine->solve(*theme, state_scene, Viewport{300.0f, 200.0f});
    if (!check(state_plan.has_value() &&
                   state_plan->root.children.size() == 1 &&
                   state_plan->root.children[0].style.text_color ==
                       libliui::ui::ThemeColor::danger &&
                   state_plan->root.children[0].style.fill.has_value(),
               "state style overrides the base role style")) {
        return 1;
    }
    std::vector<PatchOp> state_ops;
    state_ops.emplace_back(SetState{"state-text", State::disabled});
    const auto state_patched =
        patch(state_scene, state_ops, state_scene.revision);
    if (!check(state_patched.has_value() &&
                   state_patched->root.children[0].state ==
                       State::disabled,
               "patch sets explicit state")) {
        return 1;
    }

    Scene role_scene;
    role_scene.root.id = "role-root";
    role_scene.root.kind = Kind::column;
    role_scene.root.layout.width = SizeSpec::fixed(Length::px(300.0f));
    role_scene.root.layout.height = SizeSpec::hug();
    role_scene.roles.push_back(RoleRecipe{
        .name = "app.accent",
        .style = Style{
            .text_role = libliui::ui::TextRole::body,
            .text_color = libliui::ui::ThemeColor::on_accent,
            .fill = libliui::ui::ThemeColor::danger,
        },
    });
    Node role_text;
    role_text.id = "role-text";
    role_text.kind = Kind::text;
    role_text.role_name = "app.accent";
    role_text.layout.width = SizeSpec::fill();
    role_text.layout.height = SizeSpec::hug();
    role_text.text = "role";
    role_scene.root.children.push_back(role_text);
    const auto role_plan =
        engine->solve(*theme, role_scene, Viewport{300.0f, 200.0f});
    if (!check(role_plan.has_value() && role_plan->diagnostics.empty() &&
                   role_plan->root.children.size() == 1 &&
                   role_plan->root.children[0].style.fill.has_value() &&
                   role_plan->root.children[0].style.text_color ==
                       libliui::ui::ThemeColor::on_accent,
               "scene role recipe resolves custom node role")) {
        return 1;
    }
    Node bad_role = role_text;
    bad_role.id = "bad-role";
    bad_role.role_name = "app.missing";
    role_scene.root.children = {bad_role};
    const auto bad_role_plan =
        engine->solve(*theme, role_scene, Viewport{300.0f, 200.0f});
    if (!check(bad_role_plan.has_value() &&
                   has_code(*bad_role_plan, DiagnosticCode::unknown_role),
               "unknown custom role is diagnosed")) {
        return 1;
    }
    std::vector<PatchOp> role_ops;
    role_ops.emplace_back(SetRoles{std::vector<RoleRecipe>{
        RoleRecipe{
            .name = "app.missing",
            .style = Style{
                .text_color = libliui::ui::ThemeColor::danger,
            },
        },
    }});
    const auto patched_role_scene =
        patch(role_scene, role_ops, role_scene.revision);
    if (!check(patched_role_scene.has_value() &&
                   patched_role_scene->roles.size() == 1 &&
                   patched_role_scene->roles[0].name == "app.missing",
               "patch replaces scene role recipes")) {
        return 1;
    }
    const auto patched_role_plan = engine->solve(
        *theme, *patched_role_scene, Viewport{300.0f, 200.0f});
    if (!check(patched_role_plan.has_value() &&
                   patched_role_plan->root.children.size() == 1 &&
                   patched_role_plan->root.children[0].style.text_color ==
                       libliui::ui::ThemeColor::danger,
               "patched role recipe resolves")) {
        return 1;
    }
    Scene role_validation_scene;
    role_validation_scene.root.id = "role-validation-root";
    role_validation_scene.root.kind = Kind::column;
    role_validation_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    role_validation_scene.root.layout.height = SizeSpec::hug();
    role_validation_scene.roles.push_back(
        RoleRecipe{.name = "duplicate"});
    role_validation_scene.roles.push_back(
        RoleRecipe{.name = "duplicate"});
    role_validation_scene.roles.push_back(RoleRecipe{});
    const auto role_validation_plan = engine->solve(
        *theme, role_validation_scene, Viewport{100.0f, 100.0f});
    if (!check(role_validation_plan.has_value() &&
                   has_code(*role_validation_plan,
                            DiagnosticCode::duplicate_role_recipe) &&
                   has_code(*role_validation_plan,
                            DiagnosticCode::empty_role_recipe_name),
               "role recipe names are validated")) {
        return 1;
    }

    Scene cache_scene;
    cache_scene.root.id = "cache-root";
    cache_scene.root.kind = Kind::column;
    cache_scene.root.layout.width = SizeSpec::fixed(Length::px(300.0f));
    cache_scene.root.layout.height = SizeSpec::hug();
    cache_scene.root.layout.gap = Length::px(8.0f);
    Node cache_a;
    cache_a.id = "cache-a";
    cache_a.kind = Kind::text;
    cache_a.role = Role::body;
    cache_a.layout.width = SizeSpec::fill();
    cache_a.text = "one";
    Node cache_b = cache_a;
    cache_b.id = "cache-b";
    cache_b.text = "two";
    cache_scene.root.children = {cache_a, cache_b};
    LayoutCache cache;
    const auto cache_first = engine->solve(
        *theme, cache_scene, Viewport{300.0f, 200.0f}, &cache);
    const std::size_t hits_after_first = cache.hits;
    const auto cache_second = engine->solve(
        *theme, cache_scene, Viewport{300.0f, 200.0f}, &cache);
    if (!check(cache_first.has_value() && cache_second.has_value() &&
                   cache.misses >= 3 && cache.hits > hits_after_first,
               "LayoutCache reuses unchanged root")) {
        return 1;
    }
    const std::size_t hits_before_change = cache.hits;
    const std::size_t misses_before_change = cache.misses;
    cache_scene.root.children[1].text = "changed";
    const auto cache_third = engine->solve(
        *theme, cache_scene, Viewport{300.0f, 200.0f}, &cache);
    if (!check(cache_third.has_value() &&
                   cache.hits > hits_before_change &&
                   cache.misses > misses_before_change,
               "LayoutCache reuses unchanged sibling")) {
        return 1;
    }
    cache_scene.root.children[0].style.text_align = Align::center;
    const auto cache_aligned = engine->solve(
        *theme, cache_scene, Viewport{300.0f, 200.0f}, &cache);
    if (!check(cache_aligned.has_value() &&
                   cache_aligned->root.children[0].style.text_align ==
                       Align::center &&
                   cache_aligned->root.children[0].content.x >
                       cache_first->root.children[0].content.x,
               "LayoutCache keys include text_align")) {
        return 1;
    }

    Scene cache_animation_scene;
    cache_animation_scene.root.id = "cache-animation-root";
    cache_animation_scene.root.kind = Kind::text;
    cache_animation_scene.root.role = Role::body;
    cache_animation_scene.root.text = "A";
    cache_animation_scene.root.layout.width =
        SizeSpec::fixed(Length::px(100.0f));
    cache_animation_scene.root.layout.height =
        SizeSpec::fixed(Length::px(40.0f));
    cache_animation_scene.root.style.opacity_channel = "cache.fade";
    cache_animation_scene.animations["cache.fade"].snap(0.25);
    LayoutCache animation_cache;
    const auto animation_first = engine->solve(
        *theme, cache_animation_scene, Viewport{100.0f, 100.0f},
        &animation_cache);
    cache_animation_scene.animations["cache.fade"].snap(0.75);
    const auto animation_second = engine->solve(
        *theme, cache_animation_scene, Viewport{100.0f, 100.0f},
        &animation_cache);
    if (!check(animation_first.has_value() && animation_second.has_value() &&
                   near(animation_first->root.style.opacity, 0.25f) &&
                   near(animation_second->root.style.opacity, 0.75f),
               "LayoutCache keys include animation channel values")) {
        return 1;
    }

    Scene warning_scene;
    warning_scene.root.id = "warning-root";
    warning_scene.root.kind = Kind::column;
    warning_scene.root.layout.width =
        SizeSpec::fixed(Length::px(300.0f));
    warning_scene.root.layout.height = SizeSpec::hug();
    Node warning_child;
    warning_child.id = "warning-child";
    warning_child.kind = Kind::text;
    warning_child.role = Role::body;
    warning_child.layout.width = SizeSpec::fill();
    warning_child.layout.height = SizeSpec::fill();
    warning_child.text = "warning";
    warning_scene.root.children = {warning_child};
    LayoutCache warning_cache;
    const auto warning_first = engine->solve(
        *theme, warning_scene, Viewport{300.0f, 200.0f}, &warning_cache);
    const auto warning_second = engine->solve(
        *theme, warning_scene, Viewport{300.0f, 200.0f}, &warning_cache);
    if (!check(warning_first.has_value() && warning_second.has_value() &&
                   has_code(*warning_first,
                            DiagnosticCode::unbounded_fill) &&
                   warning_first->diagnostics.size() ==
                       warning_second->diagnostics.size(),
               "LayoutCache preserves cached diagnostics")) {
        return 1;
    }

    Scene limit_scene;
    limit_scene.root.id = "limit-root";
    limit_scene.root.kind = Kind::column;
    limit_scene.root.layout.width = SizeSpec::fixed(Length::px(120.0f));
    limit_scene.root.layout.height = SizeSpec::hug();
    Node limit_text;
    limit_text.id = "limit-text";
    limit_text.kind = Kind::text;
    limit_text.role = Role::body;
    limit_text.layout.width = SizeSpec::fill();
    limit_text.layout.height = SizeSpec::hug();
    limit_text.layout.max_lines = 1;
    limit_text.layout.overflow = TextOverflow::ellipsis;
    limit_text.text =
        "A very long line that should wrap into several lines for the "
        "ellipsis test";
    limit_scene.root.children.push_back(limit_text);
    const auto ellipsis_plan =
        engine->solve(*theme, limit_scene, Viewport{120.0f, 200.0f});
    if (!check(ellipsis_plan.has_value() &&
                   ellipsis_plan->root.children.size() == 1 &&
                   ellipsis_plan->root.children[0].text.has_value() &&
                   ellipsis_plan->root.children[0].text->lines.size() == 1 &&
                   ellipsis_plan->root.children[0].text->truncated &&
                   ellipsis_plan->root.children[0].text_display.size() >= 3 &&
                   ellipsis_plan->root.children[0]
                           .text_display.substr(
                               ellipsis_plan->root.children[0]
                                       .text_display.size() -
                                   3) == "\xE2\x80\xA6" &&
                   ellipsis_plan->root.children[0].text_content ==
                       limit_text.text,
               "max_lines/ellipsis fit display within one line")) {
        return 1;
    }
    Node clipped_text = limit_text;
    clipped_text.layout.overflow = TextOverflow::clip;
    limit_scene.root.children = {clipped_text};
    const auto clipped_plan =
        engine->solve(*theme, limit_scene, Viewport{120.0f, 200.0f});
    if (!check(clipped_plan.has_value() &&
                   clipped_plan->root.children.size() == 1 &&
                   clipped_plan->root.children[0].clip &&
                   clipped_plan->root.children[0].text &&
                   clipped_plan->root.children[0].text->lines.size() == 1 &&
                   clipped_plan->root.children[0].text->truncated &&
                   clipped_plan->root.children[0].text_display.empty(),
               "max_lines without ellipsis clips content")) {
        return 1;
    }

    Scene scroll_scene;
    scroll_scene.root.id = "scroll-root";
    scroll_scene.root.kind = Kind::scroll;
    scroll_scene.root.layout.width = SizeSpec::fixed(Length::px(120.0f));
    scroll_scene.root.layout.height = SizeSpec::fixed(Length::px(80.0f));
    scroll_scene.root.layout.scroll_axis = ScrollAxis::vertical;
    scroll_scene.root.layout.scroll_y = 20.0f;
    scroll_scene.root.layout.gap = Length::px(10.0f);
    Node scroll_a;
    scroll_a.id = "scroll-a";
    scroll_a.kind = Kind::text;
    scroll_a.role = Role::body;
    scroll_a.layout.width = SizeSpec::fill();
    scroll_a.layout.height = SizeSpec::fixed(Length::px(50.0f));
    scroll_a.text = "top";
    Node scroll_b = scroll_a;
    scroll_b.id = "scroll-b";
    scroll_b.text = "bottom";
    scroll_scene.root.children = {scroll_a, scroll_b};
    const auto scroll_plan =
        engine->solve(*theme, scroll_scene, Viewport{120.0f, 80.0f});
    if (!check(scroll_plan.has_value() &&
                   scroll_plan->root.clip &&
                   near(scroll_plan->root.scroll_y, 20.0f) &&
                   near(scroll_plan->root.scroll_extent_height, 110.0f) &&
                   scroll_plan->root.children.size() == 2 &&
                   near(scroll_plan->root.children[0].box.y, -20.0f) &&
                   near(scroll_plan->root.children[1].box.y, 40.0f),
               "vertical scroll offsets children and reports extent")) {
        return 1;
    }
    scroll_scene.root.layout.scroll_y = 100.0f;
    const auto clamped_scroll =
        engine->solve(*theme, scroll_scene, Viewport{120.0f, 80.0f});
    if (!check(clamped_scroll.has_value() &&
                   near(clamped_scroll->root.scroll_y, 30.0f) &&
                   has_code(*clamped_scroll,
                            DiagnosticCode::scroll_clamped),
               "scroll offset is clamped and diagnosed")) {
        return 1;
    }

    Scene horizontal_scene;
    horizontal_scene.root.id = "horizontal-root";
    horizontal_scene.root.kind = Kind::scroll;
    horizontal_scene.root.layout.width = SizeSpec::fixed(Length::px(100.0f));
    horizontal_scene.root.layout.height = SizeSpec::fixed(Length::px(50.0f));
    horizontal_scene.root.layout.scroll_axis = ScrollAxis::horizontal;
    horizontal_scene.root.layout.scroll_x = 20.0f;
    horizontal_scene.root.layout.gap = Length::px(10.0f);
    Node horizontal_a;
    horizontal_a.id = "horizontal-a";
    horizontal_a.kind = Kind::text;
    horizontal_a.role = Role::body;
    horizontal_a.layout.width = SizeSpec::fixed(Length::px(60.0f));
    horizontal_a.layout.height = SizeSpec::fill();
    horizontal_a.text = "one";
    Node horizontal_b = horizontal_a;
    horizontal_b.id = "horizontal-b";
    horizontal_b.text = "two";
    horizontal_scene.root.children = {horizontal_a, horizontal_b};
    const auto horizontal_plan =
        engine->solve(*theme, horizontal_scene, Viewport{100.0f, 50.0f});
    if (!check(horizontal_plan.has_value() &&
                   horizontal_plan->root.children.size() == 2 &&
                   near(horizontal_plan->root.scroll_extent_width, 130.0f) &&
                   near(horizontal_plan->root.children[0].box.x, -20.0f) &&
                   near(horizontal_plan->root.children[1].box.x, 50.0f),
               "horizontal scroll offsets children and reports extent")) {
        return 1;
    }

    Scene clipped_scroll_scene = scroll_scene;
    clipped_scroll_scene.root.layout.scroll_y = 20.0f;
    clipped_scroll_scene.root.layout.padding =
        Insets::all(Length::px(10.0f));
    const auto clipped_scroll = engine->solve(
        *theme, clipped_scroll_scene, Viewport{120.0f, 80.0f});
    if (!check(clipped_scroll.has_value() &&
                   hit_test(*clipped_scroll, 20.0f, 5.0f).node ==
                       "scroll-root" &&
                   hit_test(*clipped_scroll, 20.0f, 75.0f).node ==
                       "scroll-root",
               "scroll hit testing respects the scrollport")) {
        return 1;
    }

    Scene grid_fill_scene;
    grid_fill_scene.root.id = "grid-fill-root";
    grid_fill_scene.root.kind = Kind::grid;
    grid_fill_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    grid_fill_scene.root.layout.height =
        SizeSpec::fixed(Length::px(120.0f));
    grid_fill_scene.root.layout.columns = 2;
    grid_fill_scene.root.layout.gap = Length::px(10.0f);
    Node grid_base_left;
    grid_base_left.id = "grid-base-left";
    grid_base_left.kind = Kind::text;
    grid_base_left.role = Role::body;
    grid_base_left.layout.width = SizeSpec::fill();
    grid_base_left.layout.height =
        SizeSpec::fixed(Length::px(20.0f));
    grid_base_left.text = "a";
    Node grid_fill_left = grid_base_left;
    grid_fill_left.id = "grid-fill-left";
    grid_fill_left.layout.height = SizeSpec::fill(1.0f);
    grid_fill_left.text = "b";
    Node grid_base_right = grid_base_left;
    grid_base_right.id = "grid-base-right";
    grid_base_right.layout.height =
        SizeSpec::fixed(Length::px(30.0f));
    grid_base_right.text = "c";
    Node grid_fill_right = grid_fill_left;
    grid_fill_right.id = "grid-fill-right";
    grid_fill_right.layout.height = SizeSpec::fill(3.0f);
    grid_fill_right.text = "d";
    grid_fill_scene.root.children = {
        grid_base_left, grid_fill_left, grid_base_right, grid_fill_right};
    const auto grid_fill_plan =
        engine->solve(*theme, grid_fill_scene, Viewport{200.0f, 120.0f});
    if (!check(grid_fill_plan.has_value() &&
                   grid_fill_plan->root.children.size() == 4 &&
                   near(grid_fill_plan->root.children[0].box.height,
                        20.0f) &&
                   near(grid_fill_plan->root.children[1].box.height,
                        35.0f) &&
                   near(grid_fill_plan->root.children[2].box.height,
                        30.0f) &&
                   near(grid_fill_plan->root.children[3].box.height,
                        75.0f) &&
                   !has_code(*grid_fill_plan,
                             DiagnosticCode::fill_not_supported),
               "grid height Fill distributes row space")) {
        return 1;
    }

    Scene grid_hug_fill_scene;
    grid_hug_fill_scene.root.id = "grid-hug-fill-root";
    grid_hug_fill_scene.root.kind = Kind::grid;
    grid_hug_fill_scene.root.layout.width = SizeSpec::hug();
    grid_hug_fill_scene.root.layout.height =
        SizeSpec::fixed(Length::px(120.0f));
    grid_hug_fill_scene.root.layout.columns = 2;
    grid_hug_fill_scene.root.layout.gap = Length::px(10.0f);
    Node grid_hug_a;
    grid_hug_a.id = "grid-hug-a";
    grid_hug_a.kind = Kind::text;
    grid_hug_a.role = Role::body;
    grid_hug_a.layout.width = SizeSpec::fixed(Length::px(50.0f));
    grid_hug_a.layout.height = SizeSpec::fixed(Length::px(20.0f));
    grid_hug_a.text = "a";
    Node grid_hug_b = grid_hug_a;
    grid_hug_b.id = "grid-hug-b";
    grid_hug_b.layout.width = SizeSpec::fixed(Length::px(60.0f));
    grid_hug_b.layout.height = SizeSpec::fill(1.0f);
    grid_hug_b.text = "b";
    Node grid_hug_c = grid_hug_a;
    grid_hug_c.id = "grid-hug-c";
    grid_hug_c.layout.height = SizeSpec::fixed(Length::px(30.0f));
    grid_hug_c.text = "c";
    Node grid_hug_d = grid_hug_b;
    grid_hug_d.id = "grid-hug-d";
    grid_hug_d.layout.height = SizeSpec::fill(3.0f);
    grid_hug_d.text = "d";
    grid_hug_fill_scene.root.children = {
        grid_hug_a, grid_hug_b, grid_hug_c, grid_hug_d};
    const auto grid_hug_plan = engine->solve(
        *theme, grid_hug_fill_scene, Viewport{200.0f, 200.0f});
    if (!check(grid_hug_plan.has_value() &&
                   near(grid_hug_plan->root.box.width, 120.0f) &&
                   grid_hug_plan->root.children.size() == 4 &&
                   near(grid_hug_plan->root.children[1].box.height,
                        35.0f) &&
                   near(grid_hug_plan->root.children[3].box.height,
                        75.0f),
               "grid width Hug still distributes Fill rows")) {
        return 1;
    }

    Scene aligned_row_scene;
    aligned_row_scene.root.id = "aligned-row";
    aligned_row_scene.root.kind = Kind::row;
    aligned_row_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    aligned_row_scene.root.layout.height =
        SizeSpec::fixed(Length::px(100.0f));
    aligned_row_scene.root.layout.gap = Length::px(10.0f);
    aligned_row_scene.root.layout.align_x = Align::end;
    aligned_row_scene.root.layout.align_y = Align::end;
    Node aligned_row_first;
    aligned_row_first.id = "aligned-row-first";
    aligned_row_first.kind = Kind::custom;
    aligned_row_first.leaf = "test";
    aligned_row_first.layout.width =
        SizeSpec::fixed(Length::px(40.0f));
    aligned_row_first.layout.height =
        SizeSpec::fixed(Length::px(20.0f));
    Node aligned_row_second = aligned_row_first;
    aligned_row_second.id = "aligned-row-second";
    aligned_row_second.layout.width =
        SizeSpec::fixed(Length::px(50.0f));
    aligned_row_second.layout.height =
        SizeSpec::fixed(Length::px(30.0f));
    aligned_row_scene.root.children = {aligned_row_first,
                                       aligned_row_second};
    const auto aligned_row_plan = engine->solve(
        *theme, aligned_row_scene, Viewport{200.0f, 100.0f});
    if (!check(aligned_row_plan.has_value() &&
                   aligned_row_plan->root.children.size() == 2 &&
                   near(aligned_row_plan->root.children[0].box.x, 100.0f) &&
                   near(aligned_row_plan->root.children[0].box.y, 80.0f) &&
                   near(aligned_row_plan->root.children[1].box.x, 150.0f) &&
                   near(aligned_row_plan->root.children[1].box.y, 70.0f),
               "row main/cross alignment")) {
        return 1;
    }

    Scene aligned_column_scene;
    aligned_column_scene.root.id = "aligned-column";
    aligned_column_scene.root.kind = Kind::column;
    aligned_column_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    aligned_column_scene.root.layout.height =
        SizeSpec::fixed(Length::px(100.0f));
    aligned_column_scene.root.layout.gap = Length::px(10.0f);
    aligned_column_scene.root.layout.align_x = Align::center;
    aligned_column_scene.root.layout.align_y = Align::center;
    Node aligned_column_first;
    aligned_column_first.id = "aligned-column-first";
    aligned_column_first.kind = Kind::custom;
    aligned_column_first.leaf = "test";
    aligned_column_first.layout.width =
        SizeSpec::fixed(Length::px(40.0f));
    aligned_column_first.layout.height =
        SizeSpec::fixed(Length::px(20.0f));
    Node aligned_column_second = aligned_column_first;
    aligned_column_second.id = "aligned-column-second";
    aligned_column_second.layout.width =
        SizeSpec::fixed(Length::px(50.0f));
    aligned_column_second.layout.height =
        SizeSpec::fixed(Length::px(30.0f));
    aligned_column_scene.root.children = {aligned_column_first,
                                          aligned_column_second};
    const auto aligned_column_plan = engine->solve(
        *theme, aligned_column_scene, Viewport{200.0f, 100.0f});
    if (!check(aligned_column_plan.has_value() &&
                   aligned_column_plan->root.children.size() == 2 &&
                   near(aligned_column_plan->root.children[0].box.x,
                        80.0f) &&
                   near(aligned_column_plan->root.children[0].box.y,
                        20.0f) &&
                   near(aligned_column_plan->root.children[1].box.x,
                        75.0f) &&
                   near(aligned_column_plan->root.children[1].box.y,
                        50.0f),
               "column main/cross alignment")) {
        return 1;
    }

    Scene text_override_scene;
    text_override_scene.root.id = "text-override-root";
    text_override_scene.root.kind = Kind::column;
    text_override_scene.root.layout.width =
        SizeSpec::fixed(Length::px(240.0f));
    text_override_scene.root.layout.height =
        SizeSpec::fixed(Length::px(100.0f));
    Node plain_override;
    plain_override.id = "plain-override";
    plain_override.kind = Kind::text;
    plain_override.role = Role::body;
    plain_override.text = "Plain";
    plain_override.style.text_style.weight = 700;
    plain_override.style.text_style.italic = true;
    plain_override.style.text_style.line_height = 32.0f;
    plain_override.style.text_style.letter_spacing = 1.5f;
    plain_override.style.text_style.decoration_color =
        libliui::ui::ThemeColor::accent;
    plain_override.style.text_style.decoration_thickness = 2.0f;
    plain_override.style.text_style.underline = true;
    plain_override.style.text_style.strikethrough = true;
    Node rich_override = plain_override;
    rich_override.id = "rich-override";
    rich_override.text.clear();
    TextSpan rich_span;
    rich_span.text = "Rich";
    rich_span.text_style.weight = 500;
    rich_span.text_style.underline = false;
    rich_override.spans.push_back(rich_span);
    text_override_scene.root.children = {plain_override, rich_override};
    const auto text_override_plan = engine->solve(
        *theme, text_override_scene, Viewport{240.0f, 100.0f});
    if (!check(text_override_plan.has_value() &&
                   text_override_plan->root.children.size() == 2 &&
                   text_override_plan->root.children[0].style.text &&
                   text_override_plan->root.children[0].style.text->weight ==
                       700 &&
                   text_override_plan->root.children[0].style.text->italic &&
                   text_override_plan->root.children[0].style.text->line_height ==
                       32.0f &&
                   text_override_plan->root.children[0].style.text->letter_spacing ==
                       1.5f &&
                   text_override_plan->root.children[0].style.text->underline &&
                   text_override_plan->root.children[0]
                       .style.text->strikethrough &&
                   text_override_plan->root.children[0]
                           .style.text->decoration_thickness == 2.0f &&
                   text_override_plan->root.children[1].text_spans.size() == 1 &&
                   text_override_plan->root.children[1].text_spans[0].style.weight ==
                       500 &&
                   text_override_plan->root.children[1].text_spans[0].style.italic &&
                   !text_override_plan->root.children[1]
                       .text_spans[0].style.underline,
               "author text overrides reach core style and rich spans")) {
        return 1;
    }
    text_override_scene.root.children[0].style.text_style.weight = 600;
    const auto recached_override_plan = engine->solve(
        *theme, text_override_scene, Viewport{240.0f, 100.0f});
    if (!check(recached_override_plan.has_value() &&
                   recached_override_plan->root.children[0].style.text &&
                   recached_override_plan->root.children[0].style.text->weight ==
                       600,
               "text override participates in solve cache keys")) {
        return 1;
    }

    Scene constrained_scene;
    constrained_scene.root.id = "constrained-root";
    constrained_scene.root.kind = Kind::column;
    constrained_scene.root.layout.width =
        SizeSpec::fixed(Length::px(300.0f));
    constrained_scene.root.layout.height =
        SizeSpec::fixed(Length::px(200.0f));
    Node constrained_child;
    constrained_child.id = "constrained-child";
    constrained_child.kind = Kind::custom;
    constrained_child.leaf = "test";
    constrained_child.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    constrained_child.layout.height =
        SizeSpec::fixed(Length::px(100.0f));
    constrained_child.layout.min_width = Length::px(220.0f);
    constrained_child.layout.max_height = Length::px(80.0f);
    constrained_scene.root.children.push_back(constrained_child);
    const auto constrained_plan = engine->solve(
        *theme, constrained_scene, Viewport{300.0f, 200.0f});
    if (!check(constrained_plan.has_value() &&
                   constrained_plan->root.children.size() == 1 &&
                   near(constrained_plan->root.children[0].box.width, 220.0f) &&
                   near(constrained_plan->root.children[0].box.height, 80.0f),
               "layout min/max constraints clamp measured size")) {
        return 1;
    }
    constrained_scene.root.children[0].layout.max_width = Length::px(150.0f);
    const auto min_wins_plan = engine->solve(
        *theme, constrained_scene, Viewport{300.0f, 200.0f});
    if (!check(min_wins_plan.has_value() &&
                   near(min_wins_plan->root.children[0].box.width, 220.0f),
               "min wins over a conflicting smaller max and refreshes cache")) {
        return 1;
    }
    Scene max_text_scene;
    max_text_scene.root.id = "max-text";
    max_text_scene.root.kind = Kind::text;
    max_text_scene.root.role = Role::body;
    max_text_scene.root.text =
        "A long text line that must wrap because max width constrains measurement";
    max_text_scene.root.layout.max_width = Length::px(80.0f);
    const auto max_text_plan = engine->solve(
        *theme, max_text_scene, Viewport{300.0f, 100.0f});
    if (!check(max_text_plan.has_value() &&
                   max_text_plan->root.box.width <= 80.0f &&
                   max_text_plan->root.text &&
                   max_text_plan->root.text->wrap_width <= 80.0f,
               "max width constrains text measurement and wrapping")) {
        return 1;
    }

    Scene wrap_scene;
    wrap_scene.root.id = "wrap-row";
    wrap_scene.root.kind = Kind::row;
    wrap_scene.root.layout.width = SizeSpec::fixed(Length::px(150.0f));
    wrap_scene.root.layout.wrap = true;
    wrap_scene.root.layout.gap = Length::px(10.0f);
    for (std::size_t index = 0; index < 3; ++index) {
        Node child;
        child.id = "wrap-child-" + std::to_string(index);
        child.kind = Kind::custom;
        child.leaf = "test";
        child.layout.width = SizeSpec::fixed(Length::px(60.0f));
        child.layout.height = SizeSpec::fixed(
            Length::px(index == 1 ? 30.0f : 20.0f));
        wrap_scene.root.children.push_back(child);
    }
    const auto wrap_plan = engine->solve(
        *theme, wrap_scene, Viewport{200.0f, 100.0f});
    if (!check(wrap_plan.has_value() &&
                   wrap_plan->root.children.size() == 3 &&
                   near(wrap_plan->root.box.height, 60.0f) &&
                   near(wrap_plan->root.children[0].box.x, 0.0f) &&
                   near(wrap_plan->root.children[0].box.y, 0.0f) &&
                   near(wrap_plan->root.children[1].box.x, 70.0f) &&
                   near(wrap_plan->root.children[1].box.y, 0.0f) &&
                   near(wrap_plan->root.children[2].box.x, 0.0f) &&
                   near(wrap_plan->root.children[2].box.y, 40.0f),
               "row wrap shares deterministic grouping for measure and place")) {
        return 1;
    }

    {
    Scene span_scene;
    span_scene.root.id = "span-grid";
    span_scene.root.kind = Kind::grid;
    span_scene.root.layout.width = SizeSpec::fixed(Length::px(220.0f));
    span_scene.root.layout.columns = 2;
    span_scene.root.layout.gap = Length::px(10.0f);
    Node spanning;
    spanning.id = "spanning";
    spanning.kind = Kind::custom;
    spanning.leaf = "test";
    spanning.layout.width = SizeSpec::fill();
    spanning.layout.height = SizeSpec::fixed(Length::px(20.0f));
    spanning.layout.grid_row = 0;
    spanning.layout.grid_column = 0;
    spanning.layout.column_span = 2;
    Node after_span;
    after_span.id = "after-span";
    after_span.kind = Kind::custom;
    after_span.leaf = "test";
    after_span.layout.width = SizeSpec::fixed(Length::px(20.0f));
    after_span.layout.height = SizeSpec::fixed(Length::px(20.0f));
    span_scene.root.children = {spanning, after_span};
    const auto span_plan = engine->solve(
        *theme, span_scene, Viewport{240.0f, 100.0f});
    if (!check(span_plan.has_value() && span_plan->root.children.size() == 2 &&
                   near(span_plan->root.children[0].box.width, 220.0f) &&
                   near(span_plan->root.children[1].box.y, 30.0f) &&
                   near(span_plan->root.box.height, 50.0f),
               "grid column span occupies cells and allocates spanned width")) {
        return 1;
    }
    Scene conflict_scene;
    conflict_scene.root.id = "conflict-grid";
    conflict_scene.root.kind = Kind::grid;
    conflict_scene.root.layout.width = SizeSpec::fixed(Length::px(220.0f));
    conflict_scene.root.layout.columns = 2;
    conflict_scene.root.layout.gap = Length::px(10.0f);
    for (std::size_t index = 0; index < 2; ++index) {
        Node child;
        child.id = "conflict-" + std::to_string(index);
        child.kind = Kind::custom;
        child.leaf = "test";
        child.layout.width = SizeSpec::fixed(Length::px(20.0f));
        child.layout.height = SizeSpec::fixed(Length::px(20.0f));
        child.layout.grid_row = 0;
        child.layout.grid_column = 0;
        conflict_scene.root.children.push_back(child);
    }
    const auto conflict_plan = engine->solve(
        *theme, conflict_scene, Viewport{240.0f, 100.0f});
    const bool has_conflict = conflict_plan && std::any_of(
        conflict_plan->diagnostics.begin(), conflict_plan->diagnostics.end(),
        [](const Diagnostic &diagnostic) {
            return diagnostic.code == DiagnosticCode::grid_span_conflict;
        });
    if (!check(conflict_plan.has_value() && has_conflict &&
                   near(conflict_plan->root.children[1].box.x, 115.0f),
               "occupied explicit grid cells diagnose and fall back deterministically")) {
        return 1;
    }
    }

    Scene hug_fill_scene;
    hug_fill_scene.root.id = "hug-fill-grid";
    hug_fill_scene.root.kind = Kind::grid;
    hug_fill_scene.root.layout.width = SizeSpec::fixed(Length::px(200.0f));
    hug_fill_scene.root.layout.columns = 2;
    hug_fill_scene.root.layout.gap = Length::px(0.0f);
    Node hug_fill_text;
    hug_fill_text.id = "hug-fill-text";
    hug_fill_text.kind = Kind::text;
    hug_fill_text.role = Role::body;
    hug_fill_text.text = "Fill";
    hug_fill_text.layout.width = SizeSpec::fixed(Length::px(50.0f));
    hug_fill_text.layout.height = SizeSpec::fill();
    Node hug_fixed_sibling;
    hug_fixed_sibling.id = "hug-fixed-sibling";
    hug_fixed_sibling.kind = Kind::custom;
    hug_fixed_sibling.leaf = "test";
    hug_fixed_sibling.layout.width = SizeSpec::fixed(Length::px(50.0f));
    hug_fixed_sibling.layout.height = SizeSpec::fixed(Length::px(40.0f));
    hug_fill_scene.root.children = {hug_fill_text, hug_fixed_sibling};
    const auto hug_fill_plan = engine->solve(
        *theme, hug_fill_scene, Viewport{200.0f, 100.0f});
    const auto no_fill_diagnostic = [](const Plan &plan) {
        return std::none_of(
            plan.diagnostics.begin(), plan.diagnostics.end(),
            [](const Diagnostic &diagnostic) {
                return diagnostic.code == DiagnosticCode::fill_not_supported ||
                       diagnostic.code == DiagnosticCode::unbounded_fill;
            });
    };
    if (!check(hug_fill_plan.has_value() &&
                   near(hug_fill_plan->root.box.height, 40.0f) &&
                   near(hug_fill_plan->root.children[0].box.height, 40.0f) &&
                   no_fill_diagnostic(*hug_fill_plan),
               "Hug grid Fill measures content then adopts the row height")) {
        return 1;
    }
    hug_fill_scene.root.children[0].layout.grid_row = 0;
    hug_fill_scene.root.children[0].layout.grid_column = 0;
    const auto hug_spanned_plan = engine->solve(
        *theme, hug_fill_scene, Viewport{200.0f, 100.0f});
    if (!check(hug_spanned_plan.has_value() &&
                   near(hug_spanned_plan->root.children[0].box.height, 40.0f) &&
                   no_fill_diagnostic(*hug_spanned_plan),
               "spanned grid also supports Hug row-height Fill")) {
        return 1;
    }

    Scene virtual_scene;
    virtual_scene.root.id = "virtual-scroll";
    virtual_scene.root.kind = Kind::scroll;
    virtual_scene.root.layout.width = SizeSpec::fixed(Length::px(100.0f));
    virtual_scene.root.layout.height = SizeSpec::fixed(Length::px(100.0f));
    virtual_scene.root.layout.scroll_y = 250.0f;
    virtual_scene.root.layout.gap = Length::px(10.0f);
    virtual_scene.root.layout.virtual_item_extent = Length::px(20.0f);
    virtual_scene.root.layout.virtual_overscan = 0;
    for (std::size_t index = 0; index < 100; ++index) {
        Node child;
        child.id = "item-" + std::to_string(index);
        child.kind = Kind::custom;
        child.leaf = "test";
        child.layout.width = SizeSpec::fixed(Length::px(50.0f));
        child.layout.height = SizeSpec::fixed(Length::px(20.0f));
        virtual_scene.root.children.push_back(child);
    }
    const auto virtual_plan = engine->solve(
        *theme, virtual_scene, Viewport{100.0f, 100.0f});
    if (!check(virtual_plan.has_value() &&
                   near(virtual_plan->root.scroll_extent_height, 2990.0f) &&
                   near(virtual_plan->root.scroll_y, 250.0f) &&
                   virtual_plan->root.children.size() <= 8 &&
                   !virtual_plan->root.children.empty() &&
                   virtual_plan->root.children.front().id == "item-8" &&
                   virtual_plan->root.source_child_count == 100 &&
                   virtual_plan->root.children.front().source_index == 8 &&
                   near(virtual_plan->root.children.front().box.y, -10.0f),
               "virtual scroll keeps full extent but only solves visible items")) {
        return 1;
    }

    Plan interaction_before;
    Plan interaction_after;
    interaction_before.root.id = "root";
    interaction_after.root.id = "root";
    interaction_before.root.interaction = InteractionBinding{};
    interaction_after.root.interaction = interaction_before.root.interaction;
    interaction_after.root.interaction->event = "changed";
    const auto interaction_diff = diff(interaction_before, interaction_after);
    if (!check(interaction_diff.nodes.size() == 1 &&
                   interaction_diff.nodes[0].interaction_changed,
               "Plan diff reports native interaction binding changes")) {
        return 1;
    }

    Plan audit_plan;
    audit_plan.root.id = "audit-root";
    audit_plan.root.kind = Kind::column;
    audit_plan.root.box = Box{0.0f, 0.0f, 200.0f, 100.0f};
    audit_plan.root.content = audit_plan.root.box;
    audit_plan.root.clip = true;
    const auto audit_control = [](std::string id, Box box) {
        SolvedNode node;
        node.id = std::move(id);
        node.kind = Kind::custom;
        node.box = box;
        node.interaction = InteractionBinding{};
        return node;
    };
    audit_plan.root.children = {
        audit_control("small", Box{0.0f, 0.0f, 20.0f, 20.0f}),
        audit_control("overlap", Box{10.0f, 10.0f, 40.0f, 40.0f}),
        audit_control("outside", Box{250.0f, 0.0f, 30.0f, 30.0f}),
    };
    const auto audit_validation = validate(audit_plan, 0.0f);
    if (!check(has_code(audit_validation.diagnostics,
                        DiagnosticCode::interactive_hit_target_small) &&
                   has_code(audit_validation.diagnostics,
                            DiagnosticCode::interactive_clipped) &&
                   has_code(audit_validation.diagnostics,
                            DiagnosticCode::interactive_overlap),
               "validate reports hit target, clipping and overlap rules")) {
        return 1;
    }
    const auto overlap_why = why(audit_plan, "overlap");
    if (!check(overlap_why.has_value() &&
                   std::find(overlap_why->overlaps.begin(),
                             overlap_why->overlaps.end(), "small") !=
                       overlap_why->overlaps.end(),
               "why explains overlapping interactive nodes")) {
        return 1;
    }
    const auto audit_where = where(
        audit_plan, Box{0.0f, 0.0f, 15.0f, 15.0f});
    const bool where_excludes_clipped = std::none_of(
        audit_where.matches.begin(), audit_where.matches.end(),
        [](const WhereMatch &match) { return match.id == "outside"; });
    if (!check(!audit_where.matches.empty() && where_excludes_clipped,
               "where returns visible intersections and excludes clipped nodes")) {
        return 1;
    }

    Scene interaction_patch_scene;
    interaction_patch_scene.revision = 4;
    interaction_patch_scene.root.id = "patch-root";
    interaction_patch_scene.root.kind = Kind::custom;
    interaction_patch_scene.root.leaf = "test";
    InteractionBinding repaired_binding;
    repaired_binding.kind = libliui::ui::BehaviorKind::toggle;
    repaired_binding.event = "repaired";
    const PatchOp set_interaction_ops[] = {
        SetInteraction{"patch-root", repaired_binding}};
    const auto interaction_patched = patch(
        interaction_patch_scene, set_interaction_ops);
    if (!check(interaction_patched.has_value() &&
                   interaction_patched->revision == 5 &&
                   interaction_patched->root.interaction == repaired_binding,
               "SetInteraction repairs a binding without replacing the node")) {
        return 1;
    }
    const PatchOp clear_interaction_ops[] = {
        SetInteraction{"patch-root", std::nullopt}};
    const auto interaction_cleared = patch(
        *interaction_patched, clear_interaction_ops);
    if (!check(interaction_cleared.has_value() &&
                   interaction_cleared->revision == 6 &&
                   !interaction_cleared->root.interaction,
               "SetInteraction can clear a binding while preserving identity")) {
        return 1;
    }
    const PatchOp missing_interaction_ops[] = {
        SetInteraction{"missing", repaired_binding}};
    const auto interaction_missing = patch(
        interaction_patch_scene, missing_interaction_ops);
    if (!check(!interaction_missing.has_value() &&
                   interaction_missing.error().code ==
                       DiagnosticCode::node_not_found &&
                   !interaction_missing.error().suggestions.empty(),
               "SetInteraction failure includes actionable diagnostics")) {
        return 1;
    }

    Scene binding_validation_scene;
    binding_validation_scene.root.id = "binding-tabs";
    binding_validation_scene.root.kind = Kind::row;
    binding_validation_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    binding_validation_scene.root.layout.height =
        SizeSpec::fixed(Length::px(40.0f));
    binding_validation_scene.root.interaction = InteractionBinding{};
    binding_validation_scene.root.interaction->kind =
        libliui::ui::BehaviorKind::tabs;
    binding_validation_scene.root.interaction->event = "tabs";
    binding_validation_scene.root.interaction->item_count = 3;
    for (int index = 0; index < 2; ++index) {
        Node child;
        child.id = "binding-tab-" + std::to_string(index);
        child.kind = Kind::text;
        child.role = Role::body;
        child.text = "Tab";
        binding_validation_scene.root.children.push_back(child);
    }
    const auto invalid_binding_plan = engine->solve(
        *theme, binding_validation_scene, Viewport{200.0f, 100.0f});
    if (!check(invalid_binding_plan.has_value(),
               "solve returns invalid binding diagnostics")) {
        return 1;
    }
    const auto invalid_binding = std::find_if(
        invalid_binding_plan->diagnostics.begin(),
        invalid_binding_plan->diagnostics.end(),
        [](const Diagnostic &diagnostic) {
            return diagnostic.code == DiagnosticCode::interaction_invalid;
        });
    if (!check(invalid_binding != invalid_binding_plan->diagnostics.end() &&
                   !invalid_binding->suggestions.empty(),
               "solve diagnoses item_count mismatch with repair suggestions")) {
        return 1;
    }
    binding_validation_scene.root.interaction->item_count = 0;
    const auto auto_binding_plan = engine->solve(
        *theme, binding_validation_scene, Viewport{200.0f, 100.0f});
    if (!check(auto_binding_plan.has_value() &&
                   !has_code(*auto_binding_plan,
                             DiagnosticCode::interaction_invalid),
               "item_count zero derives the valid direct child count")) {
        return 1;
    }

    Scene huge_span_scene;
    huge_span_scene.root.id = "huge-span-grid";
    huge_span_scene.root.kind = Kind::grid;
    huge_span_scene.root.layout.width = SizeSpec::fixed(Length::px(20.0f));
    huge_span_scene.root.layout.height = SizeSpec::fixed(Length::px(20.0f));
    huge_span_scene.root.layout.columns = 1;
    huge_span_scene.root.layout.gap = Length::px(0.0f);
    Node huge_span_child;
    huge_span_child.id = "huge-span-child";
    huge_span_child.kind = Kind::custom;
    huge_span_child.leaf = "test";
    huge_span_child.layout.width = SizeSpec::fixed(Length::px(20.0f));
    huge_span_child.layout.height = SizeSpec::fixed(Length::px(20.0f));
    huge_span_child.layout.grid_row = 0;
    huge_span_child.layout.grid_column = 0;
    huge_span_child.layout.row_span =
        std::numeric_limits<std::size_t>::max();
    huge_span_scene.root.children.push_back(huge_span_child);
    const auto huge_span_plan = engine->solve(
        *theme, huge_span_scene, Viewport{20.0f, 20.0f});
    if (!check(huge_span_plan.has_value() &&
                   has_code(*huge_span_plan,
                            DiagnosticCode::grid_span_invalid),
               "C++ row_span is clamped before occupancy allocation")) {
        return 1;
    }

    Scene exempt_tabs_scene = binding_validation_scene;
    Node exempt_indicator;
    exempt_indicator.id = "exempt-indicator";
    exempt_indicator.kind = Kind::custom;
    exempt_indicator.leaf = "indicator";
    exempt_indicator.layout_exempt = true;
    exempt_indicator.layout.width = SizeSpec::fixed(Length::px(1.0f));
    exempt_indicator.layout.height = SizeSpec::fixed(Length::px(1.0f));
    exempt_tabs_scene.root.children.push_back(exempt_indicator);
    const auto exempt_tabs_plan = engine->solve(
        *theme, exempt_tabs_scene, Viewport{200.0f, 100.0f});
    if (!check(exempt_tabs_plan.has_value() &&
                   has_code(*exempt_tabs_plan,
                            DiagnosticCode::interaction_invalid),
               "itemized controls reject layout_exempt decorative children")) {
        return 1;
    }

    std::printf("xun headless layout test passed\n");
    return 0;
}
