#include <cstdio>

#include "internal.hpp"
#include "libliui/xun.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"

namespace {

bool check(bool value, const char *message) {
    if (!value) {
        std::fprintf(stderr, "xun draw test: %s\n", message);
    }
    return value;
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
    libliui_core_canvas raw_canvas{};
    libliui::core::Canvas bridged =
        libliui::core::Canvas::from_native(&raw_canvas);
    if (!check(bridged.native_handle() == &raw_canvas,
               "raw canvas bridge")) {
        return 1;
    }

    Scene scene;
    scene.root.id = "root";
    scene.root.kind = Kind::column;
    scene.root.role = Role::panel;
    scene.root.layout.clip = true;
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
    body.layout.max_lines = 1;
    body.layout.overflow = TextOverflow::ellipsis;
    body.text =
        "The new build will be published to the stable channel and the "
        "release notes will be updated for every platform.";

    scene.root.children.push_back(title);
    scene.root.children.push_back(body);

    const auto solved =
        engine->solve(*theme, scene, Viewport{360.0f, 480.0f});
    if (!check(solved.has_value(), "solve card")) {
        return 1;
    }
    const Plan &plan = *solved;
    if (!check(plan.root.text_content.empty(),
               "container has no text source") ||
        !check(plan.root.children.size() == 2 &&
                   plan.root.children[0].text_content == "Deploy" &&
                   plan.root.children[0].text.has_value() &&
                   plan.root.children[0].text->wrap_width > 0.0f &&
                   plan.root.children[1].text.has_value() &&
                   plan.root.children[1].text->truncated &&
                   !plan.root.children[1].text_display.empty(),
               "text source and wrap width are preserved")) {
        return 1;
    }

    libliui::text::Fonts fonts;
    libliui::text::Shaper shaper(fonts);
    libliui::ui::Painter painter{shaper, fonts};
    libliui_core_canvas canvas{};
    canvas.painter = &painter;
    canvas.width = 360.0f;
    canvas.height = 480.0f;
    canvas.scale = 1.0f;
    canvas.active = true;

    if (!check(draw_plan(&canvas, plan).has_value(),
               "draw_plan accepts an active Canvas") ||
        !check(!painter.prims().empty(),
               "draw_plan emits Canvas primitives") ||
        !check(!draw_plan(nullptr, plan).has_value(),
               "draw_plan rejects a null Canvas")) {
        return 1;
    }
    Scene grid_scene;
    grid_scene.root.id = "grid-fill";
    grid_scene.root.kind = Kind::grid;
    grid_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    grid_scene.root.layout.height =
        SizeSpec::fixed(Length::px(120.0f));
    grid_scene.root.layout.columns = 1;
    grid_scene.root.layout.padding =
        Insets::all(Length::px(10.0f));
    grid_scene.root.style.fill = libliui::ui::ThemeColor::line;
    const auto grid_plan =
        engine->solve(*theme, grid_scene, Viewport{200.0f, 200.0f});
    libliui::ui::Painter grid_painter{shaper, fonts};
    libliui_core_canvas grid_canvas{};
    grid_canvas.painter = &grid_painter;
    grid_canvas.width = 200.0f;
    grid_canvas.height = 200.0f;
    grid_canvas.scale = 1.0f;
    grid_canvas.active = true;
    grid_painter.begin(1.0f, 0.0f, 0.0f);
    const std::size_t grid_prim_start = grid_painter.prims().size();
    if (!check(grid_plan.has_value() &&
                   draw_plan(&grid_canvas, *grid_plan).has_value() &&
                   grid_painter.prims().size() > grid_prim_start,
               "grid style fill emits one primitive")) {
        return 1;
    }
    const auto &grid_fill = grid_painter.prims()[grid_prim_start].rect;
    if (!check(grid_fill[0] == 10.0f && grid_fill[1] == 10.0f &&
                   grid_fill[2] == 180.0f && grid_fill[3] == 100.0f,
               "grid fill covers the content box, not its padding")) {
        return 1;
    }
    Scene ui_scene;
    ui_scene.root.id = "ui-root";
    ui_scene.root.kind = Kind::ui;
    ui_scene.root.ui = "button";
    ui_scene.root.layout.width =
        SizeSpec::fixed(Length::px(80.0f));
    ui_scene.root.layout.height =
        SizeSpec::fixed(Length::px(40.0f));
    const auto ui_plan =
        engine->solve(*theme, ui_scene, Viewport{200.0f, 200.0f});
    DrawResources ui_resources;
    ui_resources.ui.set_theme(&*theme);
    bool ui_called = false;
    (void)ui_resources.ui.add(
        "button",
        [&ui_called](libliui::ui::Canvas &, const SolvedNode &node) {
            ui_called = node.ui == "button";
            return LIBLIUI_RESULT_OK;
        });
    if (!check(ui_plan.has_value() &&
                   draw_plan(&grid_canvas, *ui_plan, ui_resources)
                       .has_value() &&
                   ui_called,
               "ui nodes draw through UiRegistry")) {
        return 1;
    }

    Scene leaf_scene;
    leaf_scene.root.id = "leaf-root";
    leaf_scene.root.kind = Kind::column;
    leaf_scene.root.layout.width = SizeSpec::fixed(Length::px(200.0f));
    leaf_scene.root.layout.height = SizeSpec::hug();
    Node leaf;
    leaf.id = "leaf";
    leaf.kind = Kind::custom;
    leaf.leaf = "app.button";
    leaf.layout.width = SizeSpec::fixed(Length::px(80.0f));
    leaf.layout.height = SizeSpec::fixed(Length::px(40.0f));
    leaf_scene.root.children.push_back(leaf);
    const auto leaf_plan =
        engine->solve(*theme, leaf_scene, Viewport{200.0f, 200.0f});
    if (!check(leaf_plan.has_value(), "solve custom leaf")) {
        return 1;
    }
    bool leaf_called = false;
    const auto leaf_draw = draw_plan(
        &canvas, *leaf_plan,
        [&](libliui_core_canvas *, const SolvedNode &node) {
            leaf_called = node.leaf == "app.button";
            return LIBLIUI_RESULT_OK;
        });
    const auto missing_draw = draw_plan(&canvas, *leaf_plan);
    if (!check(leaf_draw.has_value() && leaf_called,
               "draw_plan delegates custom leaves") ||
        !check(!missing_draw.has_value() &&
                   missing_draw.error().code ==
                       LIBLIUI_RESULT_UNSUPPORTED,
               "draw_plan refuses an unhandled custom leaf")) {
        return 1;
    }
    Scene scale_scene;
    scale_scene.root.id = "scale-root";
    scale_scene.root.kind = Kind::custom;
    scale_scene.root.leaf = "app.scale";
    scale_scene.root.layout.width = SizeSpec::fixed(Length::px(80.0f));
    scale_scene.root.layout.height = SizeSpec::fixed(Length::px(40.0f));
    scale_scene.root.style.scale = 0.5f;
    const auto scale_plan =
        engine->solve(*theme, scale_scene, Viewport{200.0f, 200.0f});
    bool scaled_draw = false;
    const auto scale_draw = draw_plan(
        &canvas, *scale_plan,
        [&](libliui_core_canvas *target, const SolvedNode &) {
            libliui_core_matrix matrix{};
            if (libliui_core_canvas_get_transform(target, &matrix) ==
                LIBLIUI_RESULT_OK) {
                scaled_draw = std::abs(matrix.xx - 0.5f) < 0.001f &&
                              std::abs(matrix.yy - 0.5f) < 0.001f;
            }
            return LIBLIUI_RESULT_OK;
        });
    if (!check(scale_plan.has_value() && scale_draw.has_value() && scaled_draw,
               "scaled node draws through a scaled canvas")) {
        return 1;
    }

    LeafRegistry registry;
    bool registry_called = false;
    if (!check(registry.add(
                   "app.button",
                   [&](libliui_core_canvas *, const SolvedNode &node) {
                       registry_called = node.leaf == "app.button";
                       return LIBLIUI_RESULT_OK;
                   }) &&
                   registry.contains("app.button") &&
                   registry.find("app.button") != nullptr &&
                   registry.size() == 1,
               "LeafRegistry stores named callbacks")) {
        return 1;
    }
    const auto registry_draw = draw_plan(&canvas, *leaf_plan, registry);
    LeafRegistry empty_registry;
    const auto missing_registry_draw =
        draw_plan(&canvas, *leaf_plan, empty_registry);
    if (!check(registry_draw.has_value() && registry_called,
               "draw_plan accepts a LeafRegistry") ||
        !check(!missing_registry_draw.has_value() &&
                   missing_registry_draw.error().code ==
                       LIBLIUI_RESULT_UNSUPPORTED,
               "LeafRegistry rejects an unregistered leaf") ||
        !check(registry.remove("app.button") && registry.size() == 0,
               "LeafRegistry removes named callbacks")) {
        return 1;
    }

    Scene isolation_scene;
    isolation_scene.root.id = "isolation-root";
    isolation_scene.root.kind = Kind::column;
    isolation_scene.root.layout.width =
        SizeSpec::fixed(Length::px(200.0f));
    isolation_scene.root.layout.height = SizeSpec::hug();
    Node bad_leaf;
    bad_leaf.id = "bad-leaf";
    bad_leaf.kind = Kind::custom;
    bad_leaf.leaf = "app.missing";
    bad_leaf.layout.width = SizeSpec::fixed(Length::px(80.0f));
    bad_leaf.layout.height = SizeSpec::fixed(Length::px(20.0f));
    Node good_leaf;
    good_leaf.id = "good-leaf";
    good_leaf.kind = Kind::custom;
    good_leaf.leaf = "app.ok";
    good_leaf.layout.width = SizeSpec::fixed(Length::px(80.0f));
    good_leaf.layout.height = SizeSpec::fixed(Length::px(20.0f));
    isolation_scene.root.children = {bad_leaf, good_leaf};
    const auto isolation_plan = engine->solve(
        *theme, isolation_scene, Viewport{200.0f, 200.0f});
    if (!check(isolation_plan.has_value(), "solve isolation scene")) {
        return 1;
    }
    LeafRegistry isolation_registry;
    bool isolation_good_called = false;
    (void)isolation_registry.add(
        "app.ok", [&](libliui_core_canvas *, const libliui::xun::SolvedNode &) {
            isolation_good_called = true;
            return LIBLIUI_RESULT_OK;
        });
    DrawReport draw_report;
    const auto isolated_draw =
        draw_plan(&canvas, *isolation_plan, isolation_registry,
                  &draw_report);
    if (!check(isolated_draw.has_value() &&
                   isolation_good_called &&
                   draw_report.issues.size() == 1 &&
                   draw_report.issues[0].node == "bad-leaf" &&
                   draw_report.issues[0].result ==
                       LIBLIUI_RESULT_UNSUPPORTED,
               "leaf draw failure is isolated and reported")) {
        return 1;
    }

    Scene image_scene;
    image_scene.root.id = "image-draw";
    image_scene.root.kind = Kind::image;
    image_scene.root.image = "hero";
    image_scene.root.layout.width = SizeSpec::fixed(Length::px(80.0f));
    image_scene.root.layout.height = SizeSpec::fixed(Length::px(40.0f));
    const auto image_plan =
        engine->solve(*theme, image_scene, Viewport{80.0f, 40.0f});
    if (!check(image_plan.has_value(), "solve image node")) {
        return 1;
    }
    DrawResources resources;
    const auto missing_image_draw =
        draw_plan(&canvas, *image_plan, resources);
    if (!check(!missing_image_draw.has_value() &&
                   missing_image_draw.error().code ==
                       LIBLIUI_RESULT_UNSUPPORTED,
               "image node without texture is unsupported") ||
        !check(!resources.images.add("hero", nullptr),
               "ImageRegistry rejects a null texture")) {
        return 1;
    }

    Scene scroll_scene;
    scroll_scene.root.id = "scroll-draw";
    scroll_scene.root.kind = Kind::scroll;
    scroll_scene.root.layout.width = SizeSpec::fixed(Length::px(100.0f));
    scroll_scene.root.layout.height = SizeSpec::fixed(Length::px(50.0f));
    scroll_scene.root.layout.scroll_y = 10.0f;
    Node scroll_item;
    scroll_item.id = "scroll-item";
    scroll_item.kind = Kind::text;
    scroll_item.role = Role::body;
    scroll_item.layout.width = SizeSpec::fill();
    scroll_item.layout.height = SizeSpec::fixed(Length::px(40.0f));
    scroll_item.text = "scroll";
    scroll_scene.root.children = {scroll_item, scroll_item};
    scroll_scene.root.children[1].id = "scroll-item-2";
    const auto scroll_plan =
        engine->solve(*theme, scroll_scene, Viewport{100.0f, 50.0f});
    if (!check(scroll_plan.has_value() &&
                   draw_plan(&canvas, *scroll_plan).has_value(),
               "draw_plan clips a scroll viewport")) {
        return 1;
    }

    std::printf("xun draw adapter test passed\n");
    return 0;
}
