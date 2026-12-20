#include <cstdio>
#include <optional>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/xun.hpp"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Window;

libliui::xun::Scene make_scene() {
    using namespace libliui::xun;
    Scene scene;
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
    title.text = "巽为风";

    Node body;
    body.id = "body";
    body.kind = Kind::text;
    body.role = Role::body;
    body.layout.width = SizeSpec::fill();
    body.text = "Headless solve → layout snapshot → public Canvas.";

    Node row;
    row.id = "row";
    row.kind = Kind::row;
    row.layout.width = SizeSpec::fill();
    row.layout.height = SizeSpec::hug();
    row.layout.gap = Length::space(SpaceToken::sm);

    Node left;
    left.id = "left";
    left.kind = Kind::text;
    left.role = Role::caption;
    left.layout.width = SizeSpec::fill(1.0f);
    left.text = "LIGHT";

    Node right;
    right.id = "right";
    right.kind = Kind::text;
    right.role = Role::caption;
    right.layout.width = SizeSpec::fill(2.0f);
    right.text = "INVISIBLE / EVERYWHERE";
    row.children.push_back(left);
    row.children.push_back(right);

    scene.root.children.push_back(title);
    scene.root.children.push_back(body);
    scene.root.children.push_back(row);
    return scene;
}

} // namespace

int main() {
    auto application = Application::create(Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "application creation failed\n");
        return 1;
    }
    auto theme =
        libliui::ui::Theme::create(libliui::ui::ThemeKind::dark);
    if (!theme) {
        std::fprintf(stderr, "theme creation failed\n");
        return 1;
    }
    auto engine = libliui::xun::Engine::create();
    if (!engine) {
        std::fprintf(stderr, "xun engine creation failed\n");
        return 1;
    }

    const libliui::xun::Scene scene = make_scene();
    Window::Callbacks callbacks;
    callbacks.frame = [&](Canvas &canvas) {
        const auto size = canvas.size();
        if (!size) {
            return;
        }
        if (const auto background =
                theme->color(libliui::ui::ThemeColor::bg);
            background) {
            (void)canvas.fill_rect(
                {0.0f, 0.0f, size->width, size->height}, *background);
        }
        const auto plan = engine->solve(*theme, scene,
                                        {size->width, size->height});
        if (plan) {
            (void)libliui::xun::draw_plan(canvas.native_handle(), *plan);
        }
    };
    const auto window = Window::create(
        *application,
        Window::Options{.width = 720, .height = 240,
                        .title = "libliui 巽为风 card"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    const auto result = application->run();
    if (!result) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }
    return 0;
}
