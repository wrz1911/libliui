#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "libliui/agency/agency.h"

static libliui_agency_world *g_world;
static int g_action_calls;
static int g_command_calls;
static int g_input_calls;
static int g_render_calls;
static int g_render_ex_calls;

static int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
            failures += 1;                                                                         \
        }                                                                                          \
    } while (0)

static void free_notifications(char **notifications) {
    if (notifications != NULL && *notifications != NULL) {
        libliui_agency_string_free(*notifications);
        *notifications = NULL;
    }
}

static libliui_result on_action(void *userdata, const char *node,
                                 const char *action, const char *args_json) {
    (void)userdata;
    (void)node;
    (void)action;
    (void)args_json;
    ++g_action_calls;
    return LIBLIUI_RESULT_OK;
}

static libliui_result on_command(void *userdata, const char *name,
                                  const char *args_json) {
    (void)userdata;
    (void)args_json;
    if (strcmp(name, "save") == 0) {
        ++g_command_calls;
        libliui_agency_world_emit_event(g_world, "command.finished", "save",
                                        "{\"path\":\"notes.txt\"}");
        return LIBLIUI_RESULT_OK;
    }
    return LIBLIUI_RESULT_UNSUPPORTED;
}

static libliui_result on_input(void *userdata, const char *event_json) {
    (void)userdata;
    (void)event_json;
    ++g_input_calls;
    return LIBLIUI_RESULT_OK;
}

static int g_route_action_decline;
static int g_route_action_accept;
static int g_route_command_decline;
static int g_route_command_accept;
static int g_route_input_decline;
static int g_route_input_accept;

static libliui_result on_action_decline(void *userdata, const char *node,
                                        const char *action,
                                        const char *args_json) {
    (void)userdata;
    (void)node;
    (void)action;
    (void)args_json;
    ++g_route_action_decline;
    return LIBLIUI_RESULT_UNSUPPORTED;
}

static libliui_result on_action_accept(void *userdata, const char *node,
                                       const char *action,
                                       const char *args_json) {
    (void)userdata;
    (void)node;
    (void)action;
    (void)args_json;
    ++g_route_action_accept;
    return LIBLIUI_RESULT_OK;
}

static libliui_result on_command_decline(void *userdata, const char *name,
                                         const char *args_json) {
    (void)userdata;
    (void)name;
    (void)args_json;
    ++g_route_command_decline;
    return LIBLIUI_RESULT_UNSUPPORTED;
}

static libliui_result on_command_accept(void *userdata, const char *name,
                                        const char *args_json) {
    (void)userdata;
    (void)args_json;
    ++g_route_command_accept;
    return strcmp(name, "save") == 0 ? LIBLIUI_RESULT_OK
                                      : LIBLIUI_RESULT_UNSUPPORTED;
}

static libliui_result on_input_decline(void *userdata,
                                       const char *event_json) {
    (void)userdata;
    (void)event_json;
    ++g_route_input_decline;
    return LIBLIUI_RESULT_UNSUPPORTED;
}

static libliui_result on_input_accept(void *userdata,
                                      const char *event_json) {
    (void)userdata;
    (void)event_json;
    ++g_route_input_accept;
    return LIBLIUI_RESULT_OK;
}

static int g_action_result_calls;
static int g_command_result_calls;

static char *copy_json(const char *json) {
    const size_t length = strlen(json);
    char *copy = malloc(length + 1);
    if (copy != NULL) {
        memcpy(copy, json, length + 1);
    }
    return copy;
}

static libliui_result on_action_result(void *userdata, const char *node,
                                       const char *action,
                                       const char *args_json,
                                       char **out_result_json,
                                       char **out_error_message) {
    (void)out_error_message;
    (void)userdata;
    (void)node;
    (void)action;
    (void)args_json;
    ++g_action_result_calls;
    *out_result_json = copy_json("{\"routed\":\"action\"}");
    return *out_result_json != NULL ? LIBLIUI_RESULT_OK
                                    : LIBLIUI_RESULT_OUT_OF_MEMORY;
}

static libliui_result on_command_result(void *userdata, const char *name,
                                        const char *args_json,
                                        char **out_result_json,
                                        char **out_error_message) {
    (void)out_error_message;
    (void)userdata;
    (void)args_json;
    ++g_command_result_calls;
    if (strcmp(name, "save") != 0) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    *out_result_json = copy_json("{\"saved\":true}");
    return *out_result_json != NULL ? LIBLIUI_RESULT_OK
                                    : LIBLIUI_RESULT_OUT_OF_MEMORY;
}

static libliui_result on_render(void *userdata, char **out_json) {
    (void)userdata;
    ++g_render_calls;
    const char *json =
        "{\"width\":320,\"height\":200,\"encoding\":\"bgra8\","
        "\"image_base64\":\"AAAA\"}";
    const size_t length = strlen(json);
    char *copy = malloc(length + 1);
    if (copy == NULL) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    memcpy(copy, json, length + 1);
    *out_json = copy;
    return LIBLIUI_RESULT_OK;
}

static libliui_result on_render_ex(void *userdata, const char *params_json,
                                    char **out_json) {
    (void)userdata;
    (void)params_json;
    ++g_render_ex_calls;
    const char *json =
        "{\"width\":320,\"height\":200,\"encoding\":\"bgra8\","
        "\"image_base64\":\"BBBB\",\"ex\":true}";
    const size_t length = strlen(json);
    char *copy = malloc(length + 1);
    if (copy == NULL) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    memcpy(copy, json, length + 1);
    *out_json = copy;
    return LIBLIUI_RESULT_OK;
}

int main(void) {
    libliui_agency_world_desc world_desc = {0};
    libliui_agency_world *world = NULL;
    world_desc.struct_size = (uint32_t)sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "agency-c-demo";
    world_desc.app_version = "0.1";
    CHECK(libliui_agency_world_create(&world_desc, &world) == LIBLIUI_RESULT_OK);
    CHECK(world != NULL);
    if (world == NULL) {
        return 1;
    }
    g_world = world;

    libliui_agency_node_desc root = {0};
    root.struct_size = (uint32_t)sizeof(root);
    root.id = "root";
    root.role = "window";
    root.name = "Agency C Demo";
    root.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
    CHECK(libliui_agency_world_set_node(world, &root) == LIBLIUI_RESULT_OK);

    const char *editor_actions[] = {"focus", "set_text"};
    libliui_agency_action_desc editor_action_details[] = {
        {0, "focus", "Focus the editor", "{\"type\":\"object\"}", "{}"}};
    editor_action_details[0].struct_size =
        (uint32_t)sizeof(libliui_agency_action_desc);
    libliui_agency_node_desc editor = {0};
    editor.struct_size = (uint32_t)sizeof(editor);
    editor.id = "editor";
    editor.parent = "root";
    editor.role = "text_area";
    editor.name = "Editor";
    editor.description = "Document text";
    editor.value = "hello";
    editor.bounds[2] = 840.0;
    editor.bounds[3] = 620.0;
    editor.flags = LIBLIUI_AGENCY_NODE_FOCUSED | LIBLIUI_AGENCY_NODE_FOCUSABLE |
                   LIBLIUI_AGENCY_NODE_HAS_TEXT | LIBLIUI_AGENCY_NODE_EDITABLE;
    editor.actions = editor_actions;
    editor.action_count = 2;
    editor.action_details = editor_action_details;
    editor.action_detail_count = 1;
    editor.caret = 5;
    editor.anchor = 5;
    CHECK(libliui_agency_world_set_node(world, &editor) == LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_seq(world) >= 2);

    libliui_agency_node_desc slider = {0};
    slider.struct_size = (uint32_t)sizeof(slider);
    slider.id = "amount";
    slider.parent = "root";
    slider.role = "slider";
    slider.name = "Amount";
    slider.description = "Adjust the amount";
    slider.bounds[2] = 200.0;
    slider.bounds[3] = 24.0;
    slider.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                   LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE |
                   LIBLIUI_AGENCY_NODE_ACTIVE |
                   LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
    slider.numeric_value = 25.0;
    slider.numeric_min = 0.0;
    slider.numeric_max = 100.0;
    slider.numeric_increment = 5.0;
    slider.help_text = "Use arrow keys";
    CHECK(libliui_agency_world_set_node(world, &slider) == LIBLIUI_RESULT_OK);

    libliui_agency_node_desc legacy = {0};
    legacy.struct_size =
        (uint32_t)offsetof(libliui_agency_node_desc, help_text);
    legacy.id = "legacy";
    legacy.parent = "root";
    legacy.role = "label";
    legacy.name = "Legacy descriptor";
    CHECK(libliui_agency_world_set_node(world, &legacy) == LIBLIUI_RESULT_OK);

    libliui_agency_node_desc bad_numeric = slider;
    bad_numeric.id = "bad-numeric";
    bad_numeric.numeric_min = 20.0;
    bad_numeric.numeric_max = 10.0;
    CHECK(libliui_agency_world_set_node(world, &bad_numeric) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    libliui_agency_action_desc unknown_detail = editor_action_details[0];
    unknown_detail.name = "explode";
    libliui_agency_node_desc bad_action_detail = editor;
    bad_action_detail.id = "bad-action-detail";
    bad_action_detail.action_details = &unknown_detail;
    bad_action_detail.action_detail_count = 1;
    CHECK(libliui_agency_world_set_node(world, &bad_action_detail) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    libliui_agency_action_desc bad_detail_args = editor_action_details[0];
    bad_detail_args.arguments_json = "{not json}";
    libliui_agency_node_desc bad_action_args = editor;
    bad_action_args.id = "bad-action-args";
    bad_action_args.action_details = &bad_detail_args;
    bad_action_args.action_detail_count = 1;
    CHECK(libliui_agency_world_set_node(world, &bad_action_args) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    /* Descriptors ending before action_details keep working and ignore the
       appended fields even when a caller fills them. */
    libliui_agency_world *legacy_world = NULL;
    CHECK(libliui_agency_world_create(&world_desc, &legacy_world) ==
          LIBLIUI_RESULT_OK);
    if (legacy_world != NULL) {
        libliui_agency_node_desc legacy_only = editor;
        legacy_only.id = "legacy-only";
        legacy_only.struct_size =
            (uint32_t)offsetof(libliui_agency_node_desc, action_details);
        CHECK(libliui_agency_world_set_node(legacy_world, &legacy_only) ==
              LIBLIUI_RESULT_OK);
        char *legacy_snapshot = NULL;
        CHECK(libliui_agency_world_snapshot_json(
                  legacy_world, &legacy_snapshot) == LIBLIUI_RESULT_OK);
        CHECK(legacy_snapshot != NULL &&
              strstr(legacy_snapshot, "action_details") == NULL);
        libliui_agency_string_free(legacy_snapshot);
        libliui_agency_world_destroy(legacy_world);
    }

    libliui_agency_command_desc save = {0};
    save.struct_size = (uint32_t)sizeof(save);
    save.name = "save";
    save.description = "Save the document";
    save.arguments_json = "{\"type\":\"object\"}";
    save.example_json = "{\"path\":\"notes.txt\"}";
    CHECK(libliui_agency_world_add_command(world, &save) == LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_add_command(
              world, &save) == LIBLIUI_RESULT_OK);

    CHECK(libliui_agency_world_set_action_handler(world, on_action, NULL) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_set_command_handler(world, on_command, NULL) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_set_input_handler(world, on_input, NULL) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_set_render_handler(world, on_render, NULL) ==
          LIBLIUI_RESULT_OK);

    char *snapshot = NULL;
    CHECK(libliui_agency_world_snapshot_json(world, &snapshot) ==
          LIBLIUI_RESULT_OK);
    CHECK(snapshot != NULL);
    if (snapshot != NULL) {
        CHECK(strstr(snapshot, "\"editor\"") != NULL);
        CHECK(strstr(snapshot, "\"children\"") != NULL);
        CHECK(strstr(snapshot, "\"help_text\":\"Use arrow keys\"") != NULL);
        CHECK(strstr(snapshot, "\"numeric\":") != NULL);
        CHECK(strstr(snapshot, "\"focus_visible\":true") != NULL);
        CHECK(strstr(snapshot, "\"active\":true") != NULL);
        CHECK(strstr(snapshot,
                     "\"actions\":[\"focus\",\"set_text\"]") != NULL);
        CHECK(strstr(snapshot,
                     "\"action_details\":[{\"name\":\"focus\","
                     "\"description\":\"Focus the editor\","
                     "\"arguments\":{\"type\":\"object\"},"
                     "\"example\":{}}]") != NULL);
        libliui_agency_string_free(snapshot);
    }
    char *describe = NULL;
    CHECK(libliui_agency_world_describe_json(world, &describe) ==
          LIBLIUI_RESULT_OK);
    CHECK(describe != NULL);
    if (describe != NULL) {
        CHECK(strstr(describe, "\"save\"") != NULL);
        libliui_agency_string_free(describe);
    }

    libliui_agency_session *session = NULL;
    CHECK(libliui_agency_session_create(world, NULL, &session) ==
          LIBLIUI_RESULT_OK);
    CHECK(session != NULL);
    if (session == NULL) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    char *response = NULL;
    char *notifications = NULL;
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"session.hello\","
              "\"params\":{\"protocol\":\"libliui-agency/0.3\",\"profile\":\"agent\"}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"profile\":\"agent\"") != NULL);
    CHECK(notifications == NULL);
    libliui_agency_string_free(response);
    response = NULL;

    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"observe.snapshot\"}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"editor\"") != NULL);
    libliui_agency_string_free(response);
    response = NULL;

    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"act\","
              "\"params\":{\"node\":\"editor\",\"action\":\"focus\"}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"result\"") != NULL);
    CHECK(g_action_calls == 1);
    libliui_agency_string_free(response);
    response = NULL;

    uint64_t action_decline_token = 0;
    uint64_t action_accept_token = 0;
    CHECK(libliui_agency_world_add_action_handler(
              world, on_action_decline, NULL, &action_decline_token) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_add_action_handler(
              world, on_action_accept, NULL, &action_accept_token) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":31,\"method\":\"act\","
              "\"params\":{\"node\":\"editor\",\"action\":\"focus\"}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"result\"") != NULL);
    CHECK(g_route_action_decline == 1 && g_route_action_accept == 1 &&
          g_action_calls == 1);
    libliui_agency_string_free(response);
    response = NULL;
    CHECK(libliui_agency_world_remove_action_handler(
              world, action_accept_token) == LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":32,\"method\":\"act\","
              "\"params\":{\"node\":\"editor\",\"action\":\"focus\"}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"result\"") != NULL);
    CHECK(g_route_action_decline == 2 && g_route_action_accept == 1 &&
          g_action_calls == 2);
    libliui_agency_string_free(response);
    response = NULL;
    CHECK(libliui_agency_world_remove_action_handler(
              world, action_decline_token) == LIBLIUI_RESULT_OK);
    uint64_t action_result_token = 0;
    CHECK(libliui_agency_world_add_action_result_handler(
              world, on_action_result, NULL, &action_result_token) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":33,\"method\":\"act\","
              "\"params\":{\"node\":\"editor\",\"action\":\"focus\"}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL &&
          strstr(response, "\"result\":{\"routed\":\"action\"}") != NULL);
    CHECK(g_action_result_calls == 1 && g_action_calls == 2);
    libliui_agency_string_free(response);
    response = NULL;
    CHECK(libliui_agency_world_remove_action_handler(
              world, action_result_token) == LIBLIUI_RESULT_OK);

    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"observe.subscribe\"}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    libliui_agency_string_free(response);
    response = NULL;

    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"command\","
              "\"params\":{\"name\":\"save\",\"args\":{\"path\":\"notes.txt\"}}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"result\"") != NULL);
    CHECK(g_command_calls == 1);
    libliui_agency_string_free(response);
    response = NULL;
    CHECK(notifications != NULL && strstr(notifications, "observe.event") != NULL);
    libliui_agency_string_free(notifications);
    notifications = NULL;

    uint64_t command_decline_token = 0;
    uint64_t command_accept_token = 0;
    CHECK(libliui_agency_world_add_command_handler(
              world, on_command_decline, NULL, &command_decline_token) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_add_command_handler(
              world, on_command_accept, NULL, &command_accept_token) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":51,\"method\":\"command\","
              "\"params\":{\"name\":\"save\",\"args\":{}}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"result\"") != NULL);
    CHECK(g_route_command_decline == 1 && g_route_command_accept == 1 &&
          g_command_calls == 1);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);
    CHECK(libliui_agency_world_remove_command_handler(
              world, command_accept_token) == LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":52,\"method\":\"command\","
              "\"params\":{\"name\":\"save\",\"args\":{}}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"result\"") != NULL);
    CHECK(g_route_command_decline == 2 && g_route_command_accept == 1 &&
          g_command_calls == 2);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);
    CHECK(libliui_agency_world_remove_command_handler(
              world, command_decline_token) == LIBLIUI_RESULT_OK);
    uint64_t command_result_token = 0;
    CHECK(libliui_agency_world_add_command_result_handler(
              world, on_command_result, NULL, &command_result_token) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":53,\"method\":\"command\","
              "\"params\":{\"name\":\"save\",\"args\":{}}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL &&
          strstr(response, "\"result\":{\"saved\":true}") != NULL);
    CHECK(g_command_result_calls == 1 && g_command_calls == 2);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);
    CHECK(libliui_agency_world_remove_command_handler(
              world, command_result_token) == LIBLIUI_RESULT_OK);

    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"input.inject\","
              "\"params\":{\"event\":{\"type\":\"key\"}}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"accepted\":true") != NULL);
    CHECK(g_input_calls == 1);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);

    uint64_t input_decline_token = 0;
    uint64_t input_accept_token = 0;
    CHECK(libliui_agency_world_add_input_handler(
              world, on_input_decline, NULL, &input_decline_token) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_add_input_handler(
              world, on_input_accept, NULL, &input_accept_token) ==
          LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":61,\"method\":\"input.inject\","
              "\"params\":{\"event\":{\"type\":\"key\"}}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"accepted\":true") != NULL);
    CHECK(g_route_input_decline == 1 && g_route_input_accept == 1 &&
          g_input_calls == 1);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);
    CHECK(libliui_agency_world_remove_input_handler(
              world, input_accept_token) == LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":62,\"method\":\"input.inject\","
              "\"params\":{\"event\":{\"type\":\"key\"}}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"accepted\":true") != NULL);
    CHECK(g_route_input_decline == 2 && g_route_input_accept == 1 &&
          g_input_calls == 2);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);
    CHECK(libliui_agency_world_remove_input_handler(
              world, input_decline_token) == LIBLIUI_RESULT_OK);

    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"render.snapshot\"}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"image_base64\":\"AAAA\"") != NULL);
    CHECK(g_render_calls == 1);
    libliui_agency_string_free(response);
    response = NULL;
    if (notifications != NULL) {
        libliui_agency_string_free(notifications);
        notifications = NULL;
    }

    CHECK(libliui_agency_world_set_render_handler_ex(
              world, on_render_ex, NULL) == LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":91,\"method\":\"render.snapshot\","
              "\"params\":{\"target\":\"window\",\"format\":\"png\"}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"ex\":true") != NULL);
    CHECK(g_render_ex_calls == 1 && g_render_calls == 1);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);

    char *blob_id = NULL;
    CHECK(libliui_agency_world_put_blob(
              world, "hello", 5, "image/bgra8", &blob_id) ==
          LIBLIUI_RESULT_OK);
    CHECK(blob_id != NULL);
    if (blob_id != NULL) {
        char request[256];
        snprintf(request, sizeof(request),
                 "{\"jsonrpc\":\"2.0\",\"id\":92,\"method\":\"blob.read\","
                 "\"params\":{\"id\":\"%s\",\"offset\":0,"
                 "\"max_bytes\":5}}",
                 blob_id);
        CHECK(libliui_agency_session_handle_json(
                  session, request, &response, &notifications) ==
              LIBLIUI_RESULT_OK);
        CHECK(response != NULL &&
              strstr(response, "\"data_base64\":\"aGVsbG8=\"") != NULL);
        libliui_agency_string_free(response);
        response = NULL;
        free_notifications(&notifications);
        libliui_agency_string_free(blob_id);
    }

    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"time.control\","
              "\"params\":{\"action\":\"step\",\"ms\":16.0}}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "\"paused\":true") != NULL);
    CHECK(libliui_agency_world_time(world) > 15.99 &&
          libliui_agency_world_time(world) < 16.01);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);

    CHECK(libliui_agency_session_handle_json(
              session,
              "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"nope\"}",
              &response, &notifications) == LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "-32601") != NULL);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);

    CHECK(libliui_agency_session_handle_json(session, "{", &response,
                                             &notifications) ==
          LIBLIUI_RESULT_OK);
    CHECK(response != NULL && strstr(response, "-32700") != NULL);
    libliui_agency_string_free(response);
    response = NULL;
    free_notifications(&notifications);

    libliui_agency_grant at_grant = {0};
    at_grant.struct_size = (uint32_t)sizeof(at_grant);
    at_grant.profiles = LIBLIUI_AGENCY_PROFILE_AT;
    at_grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                            LIBLIUI_AGENCY_CAPABILITY_ACT;
    libliui_agency_session *at_session = NULL;
    CHECK(libliui_agency_session_create_with_grant(
              world, "at-grant", &at_grant, &at_session) == LIBLIUI_RESULT_OK);
    CHECK(at_session != NULL);
    if (at_session != NULL) {
        CHECK(libliui_agency_session_handle_json(
                  at_session,
                  "{\"jsonrpc\":\"2.0\",\"id\":20,\"method\":\"session.hello\","
                  "\"params\":{\"protocol\":\"libliui-agency/0.3\","
                  "\"profile\":\"agent\"}}",
                  &response, &notifications) == LIBLIUI_RESULT_OK);
        CHECK(response != NULL && strstr(response, "-32010") != NULL);
        libliui_agency_string_free(response);
        response = NULL;
        free_notifications(&notifications);

        CHECK(libliui_agency_session_handle_json(
                  at_session,
                  "{\"jsonrpc\":\"2.0\",\"id\":21,\"method\":\"session.hello\","
                  "\"params\":{\"protocol\":\"libliui-agency/0.3\","
                  "\"profile\":\"at\"}}",
                  &response, &notifications) == LIBLIUI_RESULT_OK);
        CHECK(response != NULL && strstr(response, "\"profile\":\"at\"") != NULL);
        CHECK(response != NULL && strstr(response, "\"observe\"") != NULL);
        CHECK(response != NULL && strstr(response, "\"input\"") == NULL);
        libliui_agency_string_free(response);
        response = NULL;
        free_notifications(&notifications);

        CHECK(libliui_agency_session_handle_json(
                  at_session,
                  "{\"jsonrpc\":\"2.0\",\"id\":22,\"method\":\"input.inject\","
                  "\"params\":{\"event\":{\"type\":\"key\"}}}",
                  &response, &notifications) == LIBLIUI_RESULT_OK);
        CHECK(response != NULL && strstr(response, "-32010") != NULL);
        libliui_agency_string_free(response);
        response = NULL;
        if (notifications != NULL) {
            libliui_agency_string_free(notifications);
            notifications = NULL;
        }
        libliui_agency_session_destroy(at_session);
    }

    libliui_agency_session_destroy(session);
    libliui_agency_world_destroy(world);
    if (failures != 0) {
        return 1;
    }
    printf("Agency C ABI test passed\n");
    return 0;
}
