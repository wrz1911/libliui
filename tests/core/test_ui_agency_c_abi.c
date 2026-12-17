#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "libliui/agency/agency.h"
#include "libliui/ui/accessibility.h"
#include "libliui/ui_agency/projection.h"

static int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
            failures += 1;                                                                         \
        }                                                                                          \
    } while (0)

static libliui_ui_a11y_node make_node(uint64_t id, uint64_t parent,
                                       uint32_t role, const char *name) {
    libliui_ui_a11y_node node = {0};
    node.struct_size = (uint32_t)sizeof(node);
    node.id = id;
    node.parent = parent;
    node.role = role;
    node.name = name;
    node.name_length = (uint32_t)strlen(name);
    node.rect.width = 100.0f;
    node.rect.height = 24.0f;
    return node;
}

static int count_occurrences(const char *text, const char *needle) {
    int count = 0;
    const char *cursor = text;
    while (cursor != NULL && (cursor = strstr(cursor, needle)) != NULL) {
        ++count;
        cursor += strlen(needle);
    }
    return count;
}

typedef struct ActionRoute {
    libliui_ui_agency *bridge;
    int calls;
    uint64_t ui_id;
    char action[16];
} ActionRoute;

static libliui_result LIBLIUI_CALL on_ui_action(void *userdata,
                                                uint64_t ui_id,
                                                const char *action) {
    ActionRoute *route = (ActionRoute *)userdata;
    route->calls += 1;
    route->ui_id = ui_id;
    snprintf(route->action, sizeof(route->action), "%s", action);
    return LIBLIUI_RESULT_OK;
}

typedef struct ActionArgsRoute {
    int calls;
    uint64_t ui_id;
    char action[32];
    char args[96];
} ActionArgsRoute;

static libliui_result LIBLIUI_CALL on_ui_action_args(
    void *userdata, uint64_t ui_id, const char *action,
    const char *args_json) {
    ActionArgsRoute *route = (ActionArgsRoute *)userdata;
    route->calls += 1;
    route->ui_id = ui_id;
    snprintf(route->action, sizeof(route->action), "%s", action);
    snprintf(route->args, sizeof(route->args), "%s", args_json);
    return LIBLIUI_RESULT_OK;
}

static libliui_result LIBLIUI_CALL on_world_action(
    void *userdata, const char *node, const char *action,
    const char *args_json) {
    (void)args_json;
    ActionRoute *route = (ActionRoute *)userdata;
    return libliui_ui_agency_dispatch_action(route->bridge, node, action,
                                              on_ui_action, route);
}

static char *world_snapshot(libliui_agency_world *world) {
    char *snapshot = NULL;
    CHECK(world != NULL &&
          libliui_agency_world_snapshot_json(world, &snapshot) ==
              LIBLIUI_RESULT_OK);
    return snapshot;
}

int main(void) {
    libliui_agency_world_desc world_desc = {0};
    world_desc.struct_size = (uint32_t)sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "ui-agency-test";
    world_desc.app_version = "0.1";
    libliui_agency_world *world = NULL;
    CHECK(libliui_agency_world_create(&world_desc, &world) ==
              LIBLIUI_RESULT_OK &&
          world != NULL);
    if (world == NULL) {
        return 1;
    }

    libliui_ui_agency_desc bridge_desc = {0};
    bridge_desc.struct_size = (uint32_t)sizeof(bridge_desc);
    bridge_desc.id_prefix = "testui";
    libliui_ui_agency *bridge = NULL;
    CHECK(libliui_ui_agency_create(world, &bridge_desc, &bridge) ==
              LIBLIUI_RESULT_OK &&
          bridge != NULL);
    if (bridge == NULL) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    libliui_ui_a11y_node nodes[7] = {0};
    nodes[0] = make_node(1, 0, LIBLIUI_UI_A11Y_ROLE_WINDOW, "Demo Window");
    nodes[0].flags = LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                     LIBLIUI_UI_A11Y_FLAG_ACTIVE;
    nodes[1] = make_node(2, 1, LIBLIUI_UI_A11Y_ROLE_BUTTON, "Save");
    nodes[1].description = "Save document";
    nodes[1].description_length = (uint32_t)strlen(nodes[1].description);
    nodes[1].help_text = "Ctrl S";
    nodes[1].help_text_length = (uint32_t)strlen(nodes[1].help_text);
    nodes[1].flags = LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                     LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE |
                     LIBLIUI_UI_A11Y_FLAG_FOCUSED;
    nodes[2] = make_node(0, 1, LIBLIUI_UI_A11Y_ROLE_LABEL, "Static label");
    nodes[2].flags = LIBLIUI_UI_A11Y_FLAG_HAS_TEXT;
    nodes[3] = make_node(0, 1, LIBLIUI_UI_A11Y_ROLE_LABEL, "Static label");
    nodes[3].flags = LIBLIUI_UI_A11Y_FLAG_HAS_TEXT;
    nodes[4] = make_node(3, 1, LIBLIUI_UI_A11Y_ROLE_SLIDER, "Amount");
    nodes[4].flags = LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                     LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC;
    nodes[4].numeric_value = 25.0;
    nodes[4].numeric_min = 0.0;
    nodes[4].numeric_max = 100.0;
    nodes[4].numeric_increment = 5.0;
    nodes[4].help_text = "Use arrow keys";
    nodes[4].help_text_length = (uint32_t)strlen(nodes[4].help_text);
    nodes[5] = make_node(4, 1, LIBLIUI_UI_A11Y_ROLE_CHECK_BOX, "Enable");
    nodes[5].flags = LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                     LIBLIUI_UI_A11Y_FLAG_CHECKED;
    nodes[6] = make_node(5, 1, LIBLIUI_UI_A11Y_ROLE_TEXT_AREA, "Editor");
    nodes[6].value = "text";
    nodes[6].value_length = (uint32_t)strlen(nodes[6].value);
    nodes[6].flags = LIBLIUI_UI_A11Y_FLAG_HAS_TEXT |
                     LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE;
    nodes[6].text_caret = 1;
    nodes[6].text_anchor = 0;

    CHECK(libliui_ui_agency_sync(bridge, nodes, 7) == LIBLIUI_RESULT_OK);
    char *snapshot = world_snapshot(world);
    CHECK(snapshot != NULL);
    if (snapshot != NULL) {
        CHECK(strstr(snapshot, "\"id\":\"testui:p:1\"") != NULL);
        CHECK(strstr(snapshot, "\"id\":\"testui:p:2\"") != NULL);
        CHECK(strstr(snapshot, "\"parent\":\"testui:p:1\"") != NULL);
        CHECK(strstr(snapshot, "\"role\":\"button\"") != NULL);
        CHECK(strstr(snapshot, "\"name\":\"Save\"") != NULL);
        CHECK(strstr(snapshot, "\"description\":\"Save document\"") != NULL);
        CHECK(strstr(snapshot, "\"help_text\":\"Ctrl S\"") != NULL);
        CHECK(strstr(snapshot, "\"focus_visible\":true") != NULL);
        CHECK(strstr(snapshot, "\"active\":true") != NULL);
        CHECK(strstr(snapshot, "\"numeric\":{\"value\":25.0") != NULL);
        CHECK(strstr(snapshot, "\"id\":\"testui:p:3\"") != NULL);
        CHECK(count_occurrences(snapshot, "\"id\":\"testui:a:") == 2);
        CHECK(strstr(snapshot, "\"actions\":[\"click\"]") != NULL);
        CHECK(strstr(snapshot, "\"actions\":[\"toggle\"]") != NULL);
        CHECK(strstr(snapshot, "\"actions\":[\"set_value\"]") != NULL);
        CHECK(strstr(snapshot, "\"actions\":[\"set_text_selection\",\"scroll\",\"set_text\"]") != NULL);
        libliui_agency_string_free(snapshot);
        snapshot = NULL;
    }

    ActionRoute route = {0};
    route.bridge = bridge;
    CHECK(libliui_agency_world_set_action_handler(world, on_world_action,
                                                   &route) ==
          LIBLIUI_RESULT_OK);
    libliui_agency_session *session = NULL;
    CHECK(libliui_agency_session_create(world, "ui-agency", &session) ==
              LIBLIUI_RESULT_OK &&
          session != NULL);
    char *response = NULL;
    char *notifications = NULL;
    if (session != NULL) {
        CHECK(libliui_agency_session_handle_json(
                  session,
                  "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"session.hello\","
                  "\"params\":{\"protocol\":\"libliui-agency/0.1\","
                  "\"profile\":\"agent\"}}",
                  &response, &notifications) == LIBLIUI_RESULT_OK);
        CHECK(response != NULL && strstr(response, "\"result\"") != NULL);
        libliui_agency_string_free(response);
        response = NULL;
        if (notifications != NULL) {
            libliui_agency_string_free(notifications);
            notifications = NULL;
        }
        CHECK(libliui_agency_session_handle_json(
                  session,
                  "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"act\","
                  "\"params\":{\"node\":\"testui:p:2\","
                  "\"action\":\"click\"}}",
                  &response, &notifications) == LIBLIUI_RESULT_OK);
        CHECK(response != NULL && strstr(response, "\"result\"") != NULL &&
              strstr(response, "\"error\"") == NULL);
        CHECK(route.calls == 1 && route.ui_id == 2 &&
              strcmp(route.action, "click") == 0);
        libliui_agency_string_free(response);
        response = NULL;
        if (notifications != NULL) {
            libliui_agency_string_free(notifications);
            notifications = NULL;
        }
    }
    CHECK(libliui_ui_agency_dispatch_action(
              bridge, "testui:p:2", "click", on_ui_action, &route) ==
          LIBLIUI_RESULT_OK);
    CHECK(route.calls == 2);
    CHECK(libliui_ui_agency_dispatch_action(
              bridge, "testui:p:4", "toggle", on_ui_action, &route) ==
          LIBLIUI_RESULT_OK);
    CHECK(route.calls == 3 && route.ui_id == 4 &&
          strcmp(route.action, "toggle") == 0);
    CHECK(libliui_ui_agency_dispatch_action(
              bridge, "testui:p:2", "toggle", on_ui_action, &route) ==
          LIBLIUI_RESULT_UNSUPPORTED);
    ActionArgsRoute args_route = {0};
    CHECK(libliui_ui_agency_dispatch_action_args(
              bridge, "testui:p:3", "set_value", "{\"value\":25}",
              on_ui_action_args, &args_route) == LIBLIUI_RESULT_OK);
    CHECK(args_route.calls == 1 && args_route.ui_id == 3 &&
          strcmp(args_route.action, "set_value") == 0 &&
          strcmp(args_route.args, "{\"value\":25}") == 0);
    CHECK(libliui_ui_agency_dispatch_action_args(
              bridge, "testui:p:5", "set_text_selection",
              "{\"caret\":2,\"anchor\":0}", on_ui_action_args,
              &args_route) == LIBLIUI_RESULT_OK);
    CHECK(args_route.calls == 2 && args_route.ui_id == 5 &&
          strcmp(args_route.action, "set_text_selection") == 0);
    CHECK(libliui_ui_agency_dispatch_action_args(
              bridge, "testui:p:5", "set_text", "{\"text\":\"Agent\"}",
              on_ui_action_args, &args_route) == LIBLIUI_RESULT_OK &&
          args_route.calls == 3 && args_route.ui_id == 5 &&
          strcmp(args_route.action, "set_text") == 0 &&
          strcmp(args_route.args, "{\"text\":\"Agent\"}") == 0);
    CHECK(libliui_ui_agency_dispatch_action_args(
              bridge, "testui:p:3", "set_text_selection", NULL,
              on_ui_action_args, &args_route) ==
          LIBLIUI_RESULT_UNSUPPORTED);
    CHECK(libliui_ui_agency_dispatch_action_args(
              bridge, "testui:p:2", "click", NULL, on_ui_action_args,
              &args_route) == LIBLIUI_RESULT_OK);
    CHECK(args_route.calls == 4 && args_route.ui_id == 2 &&
          strcmp(args_route.action, "click") == 0 &&
          strcmp(args_route.args, "{}") == 0);
    CHECK(libliui_ui_agency_dispatch_action(
              bridge, "testui:p:3", "click", on_ui_action, &route) ==
          LIBLIUI_RESULT_UNSUPPORTED);
    CHECK(libliui_ui_agency_dispatch_action(
              NULL, "testui:p:2", "click", on_ui_action, &route) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    if (session != NULL) {
        libliui_agency_session_destroy(session);
    }

    const uint64_t stable_seq = libliui_agency_world_seq(world);
    CHECK(libliui_ui_agency_sync(bridge, nodes, 7) == LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_seq(world) == stable_seq);

    CHECK(libliui_ui_agency_sync(bridge, nodes, 0) == LIBLIUI_RESULT_OK);
    CHECK(libliui_ui_agency_dispatch_action(
              bridge, "testui:p:2", "click", on_ui_action, &route) ==
          LIBLIUI_RESULT_UNSUPPORTED);
    snapshot = world_snapshot(world);
    CHECK(snapshot != NULL && strstr(snapshot, "testui:") == NULL);
    if (snapshot != NULL) {
        libliui_agency_string_free(snapshot);
    }

    CHECK(libliui_ui_agency_sync(bridge, NULL, 1) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(libliui_ui_agency_sync(NULL, nodes, 0) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    libliui_ui_a11y_node invalid = nodes[4];
    invalid.numeric_min = 20.0;
    invalid.numeric_max = 10.0;
    CHECK(libliui_ui_agency_sync(bridge, &invalid, 1) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    libliui_ui_agency *missing = NULL;
    CHECK(libliui_ui_agency_create(NULL, NULL, &missing) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(libliui_ui_agency_create(world, NULL, &missing) ==
          LIBLIUI_RESULT_OK);
    libliui_ui_agency_destroy(missing);
    CHECK(libliui_ui_agency_create(world, NULL, NULL) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    libliui_ui_agency_destroy(bridge);
    libliui_agency_world_destroy(world);
    if (failures != 0) {
        return 1;
    }
    printf("UI accessibility -> Agency World bridge C ABI test passed\n");
    return 0;
}
