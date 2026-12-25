#include "libliui/xun_accessibility.hpp"

#ifdef LIBLIUI_XUN_TEST_WORLD
#include "libliui/ui_agency/xun_projection.hpp"
#endif

#include <cmath>
#include <cstdio>
#include <string>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL xun accessibility: %s\n", message);
    }
}

libliui::xun::SolvedNode make_node(std::string id,
                                   libliui::xun::Kind kind) {
    libliui::xun::SolvedNode node;
    node.id = std::move(id);
    node.kind = kind;
    node.box = libliui::xun::Box{0.0f, 0.0f, 100.0f, 30.0f};
    return node;
}

} // namespace

int main() {
    using namespace libliui::xun;
    Plan plan;
    plan.root = make_node("root", Kind::column);
    plan.root.box = Box{0.0f, 0.0f, 200.0f, 100.0f};

    auto save = make_node("save", Kind::custom);
    save.text_content = "Save";
    save.interaction = InteractionBinding{};
    save.interaction->kind = libliui::ui::BehaviorKind::button;
    save.interaction->event = "save";
    plan.root.children.push_back(save);

    auto volume = make_node("volume", Kind::custom);
    volume.text_content = "Volume";
    volume.interaction = InteractionBinding{};
    volume.interaction->kind = libliui::ui::BehaviorKind::slider;
    volume.interaction->step = 0.1f;
    plan.root.children.push_back(volume);

    auto tabs = make_node("tabs", Kind::row);
    tabs.interaction = InteractionBinding{};
    tabs.interaction->kind = libliui::ui::BehaviorKind::tabs;
    tabs.interaction->item_count = 0;
    tabs.source_child_count = 3;
    auto first = make_node("first", Kind::text);
    first.text_content = "First";
    first.source_index = 0;
    auto second = make_node("second", Kind::text);
    second.text_content = "Second";
    second.source_index = 2;
    tabs.children = {first, second};
    plan.root.children.push_back(tabs);

    XunAccessibilityStates states;
    states["save"].focused = true;
    states["volume"].value = 0.6f;
    states["tabs"].selected_index = 2;
    XunAccessibilityOptions options;
    options.application_name = "Xun test";
    options.states = &states;
    auto snapshot = make_xun_accessibility(plan, options);
    check(snapshot.has_value(), "Plan accessibility snapshot succeeds");
    if (!snapshot) return 1;
    check(snapshot->nodes.size() == 7 && snapshot->ids.size() == 6,
          "snapshot contains window, containers and visible controls");
    check(snapshot->id_for("save").has_value() &&
              snapshot->id_for("save") == snapshot->id_for("save"),
          "stable numeric ids map back to Xun node ids");
    bool save_ok = false;
    bool slider_ok = false;
    bool selected_tab_ok = false;
    for (const auto &node : snapshot->nodes) {
        if (node.id == snapshot->id_for("save")) {
            save_ok = node.role == LIBLIUI_UI_A11Y_ROLE_BUTTON &&
                      (node.flags & LIBLIUI_UI_A11Y_FLAG_FOCUSED) != 0 &&
                      node.action_count == 1 &&
                      std::string(node.actions[0]) == "click";
        }
        if (node.id == snapshot->id_for("volume")) {
            slider_ok = node.role == LIBLIUI_UI_A11Y_ROLE_SLIDER &&
                        (node.flags & LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC) != 0 &&
                        std::fabs(node.numeric_value - 0.6) < 0.000001 &&
                        node.numeric_increment == 0.1f;
        }
        if (node.id == snapshot->id_for("second")) {
            selected_tab_ok = node.role == LIBLIUI_UI_A11Y_ROLE_PAGE_TAB &&
                              (node.flags & LIBLIUI_UI_A11Y_FLAG_SELECTED) != 0;
        }
    }
    check(save_ok && slider_ok && selected_tab_ok,
          "host state, roles, actions and selected tab are projected");

    libliui_ui_a11y_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.application_name = "xun-test";
    desc.application_name_length = 8;
    libliui_ui_a11y *bridge = nullptr;
    check(libliui_ui_a11y_create(&desc, &bridge) == LIBLIUI_RESULT_OK &&
              bridge != nullptr,
          "public AT-SPI bridge creation succeeds");
    if (bridge != nullptr) {
        check(sync_xun_accessibility(bridge, *snapshot) == LIBLIUI_RESULT_OK,
              "same Xun snapshot enters the AT-SPI bridge");
        libliui_ui_a11y_destroy(bridge);
    }
#ifdef LIBLIUI_XUN_TEST_WORLD
    check(sync_xun_world(nullptr, *snapshot) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "World entry validates projection without a separate node model");
#endif

    if (failures != 0) {
        std::fprintf(stderr, "%d xun accessibility checks failed\n", failures);
        return 1;
    }
    std::printf("xun accessibility tests passed\n");
    return 0;
}
