#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "libliui/agency/agency.h"
#include "libliui/ui/accessibility.h"
#include "libliui/ui_agency/auto_projection.hpp"
#include "libliui/ui_agency/projection.h"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/accessibility.hpp"
#include "ui/ui.hpp"

namespace {

    int failures = 0;

    void check(bool condition, const char *message) {
        if (!condition) {
            ++failures;
            std::fprintf(stderr, "FAIL: %s\n", message);
        }
    }

    const libliui_ui_a11y_node *
    find_public_node(const std::vector<libliui_ui_a11y_node> &nodes,
                     std::uint64_t id) {
        for (const auto &node : nodes) {
            if (node.id == id) {
                return &node;
            }
        }
        return nullptr;
    }

    struct ActionState {
        int calls = 0;
        std::uint64_t ui_id = 0;
        std::string action;
    };

    libliui_result LIBLIUI_CALL on_action(void *userdata, std::uint64_t ui_id,
                                          const char *action) {
        auto *state = static_cast<ActionState *>(userdata);
        ++state->calls;
        state->ui_id = ui_id;
        state->action = action == nullptr ? "" : action;
        return LIBLIUI_RESULT_OK;
    }

    struct WorldActionState {
        libliui_ui_agency *bridge = nullptr;
        libliui::ui::Ui *ui = nullptr;
        int calls = 0;
        std::uint64_t ui_id = 0;
    };

    libliui_result LIBLIUI_CALL on_ui_action(void *userdata,
                                             std::uint64_t ui_id,
                                             const char *) {
        auto *state = static_cast<WorldActionState *>(userdata);
        ++state->calls;
        state->ui_id = ui_id;
        state->ui->request_activate(static_cast<libliui::ui::Id>(ui_id));
        return LIBLIUI_RESULT_OK;
    }

    libliui_result LIBLIUI_CALL on_world_action(void *userdata,
                                                const char *node,
                                                const char *action,
                                                const char *args_json) {
        (void)args_json;
        auto *state = static_cast<WorldActionState *>(userdata);
        return libliui_ui_agency_dispatch_action(
            state->bridge, node, action, on_ui_action, state);
    }

    bool contains(const std::string &text, const std::string &needle) {
        return text.find(needle) != std::string::npos;
    }

} // namespace

int main() {
    using namespace libliui::ui;

    libliui::text::Fonts fonts{};
    libliui::text::Shaper shaper{fonts};
    Painter painter{shaper, fonts};
    const Theme theme = Theme::light();

    Ui ui;
    FrameInput input;
    ui.set_accessibility_enabled(true);
    painter.begin(1.0f, 0.0f, 0.0f);
    ui.begin(painter, theme, 400.0f, 300.0f, 0.0, input);
    const Id window_id = ui.id("agency-window");
    ui.accessibility_window(window_id, {0.0f, 0.0f, 400.0f, 300.0f},
                            "Agency UI Window");
    const Id button_id = ui.id("agency-button");
    (void)ui.button(button_id, Rect{16.0f, 16.0f, 140.0f, 36.0f},
                    "Agency Button");
    (void)ui.label({16.0f, 64.0f, 200.0f, 24.0f}, "Agency label",
                   theme.style(type::label, theme.text));
    float amount = 0.5f;
    const Id slider_id = ui.id("agency-slider");
    (void)ui.slider(slider_id, Rect{16.0f, 104.0f, 200.0f, 24.0f}, amount);
    bool checked = true;
    const Id toggle_id = ui.id("agency-toggle");
    (void)ui.toggle(toggle_id, Rect{16.0f, 144.0f, 49.0f, 28.0f}, checked);
    ui.end();

    PublicAccessibility public_nodes =
        export_public_accessibility(ui.accessibility());
    const auto *public_button =
        find_public_node(public_nodes.nodes, button_id);
    check(public_button != nullptr &&
              public_button->role == LIBLIUI_UI_A11Y_ROLE_BUTTON &&
              public_button->name_length == std::strlen("Agency Button"),
          "internal Ui nodes convert to the public accessibility snapshot");
    bool label_has_geometry = false;
    for (const auto &node : public_nodes.nodes) {
        if (node.role == LIBLIUI_UI_A11Y_ROLE_LABEL &&
            std::string_view(node.name, node.name_length) == "Agency label") {
            label_has_geometry =
                node.text_rect_count != 0 && node.text_rects != nullptr;
        }
    }
    check(label_has_geometry,
          "conversion preserves borrowed text geometry pointers");

    libliui_agency_world_desc world_desc{};
    world_desc.struct_size = static_cast<std::uint32_t>(sizeof(world_desc));
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "ui-agency-bridge-test";
    world_desc.app_version = "0.1";
    libliui_agency_world *world = nullptr;
    check(libliui_agency_world_create(&world_desc, &world) ==
              LIBLIUI_RESULT_OK &&
          world != nullptr,
          "Agency World creation succeeds");
    if (world == nullptr) {
        return 1;
    }

    libliui_ui_agency_desc bridge_desc{};
    bridge_desc.struct_size = static_cast<std::uint32_t>(sizeof(bridge_desc));
    bridge_desc.id_prefix = "ui-test";
    libliui_ui_agency *bridge = nullptr;
    check(libliui_ui_agency_create(world, &bridge_desc, &bridge) ==
              LIBLIUI_RESULT_OK &&
          bridge != nullptr,
          "UI->Agency bridge creation succeeds");
    if (bridge == nullptr) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    check(libliui_ui_agency_sync(
              bridge, public_nodes.nodes.data(),
              static_cast<std::uint32_t>(public_nodes.nodes.size())) ==
              LIBLIUI_RESULT_OK,
          "real Ui accessibility snapshot syncs into World");

    char *snapshot = nullptr;
    check(libliui_agency_world_snapshot_json(world, &snapshot) ==
              LIBLIUI_RESULT_OK &&
          snapshot != nullptr,
          "World snapshot can be read");
    if (snapshot != nullptr) {
        const std::string text(snapshot);
        const std::string button_key =
            "ui-test:p:" + std::to_string(button_id);
        const std::string slider_key =
            "ui-test:p:" + std::to_string(slider_id);
        const std::string toggle_key =
            "ui-test:p:" + std::to_string(toggle_id);
        check(contains(text, "\"id\":\"" + button_key + "\"") &&
                  contains(text, "\"name\":\"Agency Button\"") &&
                  contains(text, "\"actions\":[\"click\"]"),
              "button id, name and click action reach World");
        check(contains(text, "\"id\":\"" + slider_key + "\"") &&
                  contains(text, "\"role\":\"slider\"") &&
                  contains(text, "\"numeric\":"),
              "slider numeric semantics reach World");
        check(contains(text, "\"id\":\"" + toggle_key + "\"") &&
                  contains(text, "\"actions\":[\"toggle\"]"),
              "switch toggle action reaches World");
        check(contains(text, "\"role\":\"label\"") &&
                  contains(text, "\"name\":\"Agency label\""),
              "anonymous label reaches World with a derived key");
        libliui_agency_string_free(snapshot);
    }

    const std::string button_key =
        "ui-test:p:" + std::to_string(button_id);
    const std::string toggle_key =
        "ui-test:p:" + std::to_string(toggle_id);

    WorldActionState world_action;
    world_action.bridge = bridge;
    world_action.ui = &ui;
    check(libliui_agency_world_set_action_handler(
              world, on_world_action, &world_action) == LIBLIUI_RESULT_OK,
          "host World action handler can route UI actions");

    libliui_agency_session *session = nullptr;
    check(libliui_agency_session_create(world, "ui-agency-session",
                                         &session) == LIBLIUI_RESULT_OK &&
              session != nullptr,
          "Agent session can be created for the UI World");
    if (session != nullptr) {
        char *response = nullptr;
        char *notifications = nullptr;
        check(libliui_agency_session_handle_json(
                  session,
                  "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"session.hello\","
                  "\"params\":{\"protocol\":\"libliui-agency/0.1\","
                  "\"profile\":\"agent\"}}",
                  &response, &notifications) == LIBLIUI_RESULT_OK &&
                  response != nullptr,
              "Agent session hello succeeds");
        if (response != nullptr) {
            libliui_agency_string_free(response);
            response = nullptr;
        }
        if (notifications != nullptr) {
            libliui_agency_string_free(notifications);
            notifications = nullptr;
        }

        check(libliui_agency_session_handle_json(
                  session,
                  "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"observe.snapshot\"}",
                  &response, &notifications) == LIBLIUI_RESULT_OK &&
                  response != nullptr,
              "Agent can observe the UI World");
        if (response != nullptr) {
            const std::string text(response);
            check(contains(text, "\"id\":\"" + button_key + "\"") &&
                      contains(text, "\"name\":\"Agency Button\""),
                  "Agent snapshot includes the real Ui button");
            libliui_agency_string_free(response);
            response = nullptr;
        }
        if (notifications != nullptr) {
            libliui_agency_string_free(notifications);
            notifications = nullptr;
        }

        const std::string act_request =
            "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"act\","
            "\"params\":{\"node\":\"" + button_key +
            "\",\"action\":\"click\"}}";
        check(libliui_agency_session_handle_json(
                  session, act_request.c_str(), &response,
                  &notifications) == LIBLIUI_RESULT_OK &&
                  response != nullptr &&
                  contains(response, "\"result\"") &&
                  !contains(response, "\"error\""),
              "Agent act reaches the real Ui button through World");
        if (response != nullptr) {
            libliui_agency_string_free(response);
            response = nullptr;
        }
        if (notifications != nullptr) {
            libliui_agency_string_free(notifications);
            notifications = nullptr;
        }

        // The action callback queued Ui::request_activate(); render the next
        // real Ui frame and verify the button consumes that activation.
        FrameInput next_input;
        painter.begin(1.0f, 0.0f, 0.0f);
        ui.begin(painter, theme, 400.0f, 300.0f, 0.0, next_input);
        const bool button_clicked =
            ui.button(button_id, Rect{16.0f, 16.0f, 140.0f, 36.0f},
                      "Agency Button");
        ui.end();
        check(world_action.calls == 1 && world_action.ui_id == button_id &&
                  button_clicked,
              "Agent act activates the real Ui control on the next frame");
        libliui_agency_session_destroy(session);
    }

    ActionState action_state;
    check(libliui_ui_agency_dispatch_action(
              bridge, toggle_key.c_str(), "toggle", on_action,
              &action_state) == LIBLIUI_RESULT_OK &&
              action_state.calls == 1 &&
              action_state.ui_id == toggle_id &&
              action_state.action == "toggle",
          "switch action routes back with the toggle name");

    {
        libliui::ui_agency::AutoProjection<Ui> automatic(ui, bridge);
        FrameInput automatic_input;
        painter.begin(1.0f, 0.0f, 0.0f);
        ui.begin(painter, theme, 400.0f, 300.0f, 0.0,
                 automatic_input);
        ui.button(button_id, Rect{16.0f, 16.0f, 140.0f, 36.0f},
                  "Agency Button Automatic");
        ui.end();
        char *automatic_snapshot = nullptr;
        check(libliui_agency_world_snapshot_json(
                  world, &automatic_snapshot) == LIBLIUI_RESULT_OK &&
                  automatic_snapshot != nullptr,
              "World snapshot can be read after automatic projection");
        if (automatic_snapshot != nullptr) {
            const std::string text(automatic_snapshot);
            check(contains(text, "\"name\":\"Agency Button Automatic\""),
                  "Ui::end automatically syncs the accessibility snapshot");
            libliui_agency_string_free(automatic_snapshot);
        }
    }

    libliui_ui_agency_destroy(bridge);
    libliui_agency_world_destroy(world);
    if (failures != 0) {
        return 1;
    }
    std::printf("Internal Ui accessibility -> Agency World bridge test passed\n");
    return 0;
}
